# *******************************************************************************
# Copyright (c) 2026 Contributors to the Eclipse Foundation
#
# See the NOTICE file(s) distributed with this work for additional
# information regarding copyright ownership.
#
# This program and the accompanying materials are made available under the
# terms of the Apache License Version 2.0 which is available at
# https://www.apache.org/licenses/LICENSE-2.0
#
# SPDX-License-Identifier: Apache-2.0
# *******************************************************************************
import json
import shlex
from collections.abc import Generator
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import pytest
from common import (
    CommonScenario,
    ResultCode,
    create_defaults_file,
    execute_checked,
    run_named_scenario,
    scenario_command,
    stored_values,
    temp_dir_common,
    write_file_and_hash_on_target,
)
from score.itf.plugins.core import Target
from test_properties import add_test_properties
from testing_utils import LogContainer, ScenarioResult

INSTANCE_ID = 1

# User and group ID of the test user: "ubuntu" in the Linux image, "qnxuser" in the QNX image.
TEST_USER_ID = 1000

# Command prefix that runs a program as the test user, by operating system of the target.
AS_TEST_USER = {
    "Linux": ["setpriv", f"--reuid={TEST_USER_ID}", f"--regid={TEST_USER_ID}", "--clear-groups", "--"],
    "QNX": ["on", "-u", f"{TEST_USER_ID}:{TEST_USER_ID}"],
}

# Data file with the key "stored" = 1, in the KVS file format.
STORED_DATA = json.dumps({"t": "obj", "v": {"stored": {"t": "i32", "v": 1}}}).encode()

# Snapshot 1 with the key "stored" = 10.
SNAPSHOT_DATA = json.dumps({"t": "obj", "v": {"stored": {"t": "i32", "v": 10}}}).encode()

# Probe of the granted cases: check the user and group IDs, then read and write each file and the folder.
GRANTED_PROBE = (
    f'test "$(id -u) $(id -G)" = "{TEST_USER_ID} {TEST_USER_ID}" && cat * '
    '&& for f in *; do : >> "$f" || exit 1; done && touch probe && rm probe'
)


@dataclass(frozen=True)
class AccessCase:
    """
    Rights that root sets in the folder, probe that the test user runs there, and how the scenario uses the KVS.
    Denied cases also name the step that must fail and the expected error by implementation.
    """

    rights: str
    probe: str
    load_mode: str
    scenario: str = "set_and_flush"
    failing_step: str | None = None
    # Expected error by implementation: C++ prints the ErrorCode message, Rust the ErrorCode name.
    errors: dict[str, str] = field(default_factory=dict)


# Read and write granted by the other bits or the group bits, to a user who owns no file.
GRANTED_CASES = {
    "other_access": AccessCase(
        rights="chmod 666 *",
        probe=GRANTED_PROBE,
        load_mode="required",
    ),
    "group_access": AccessCase(
        rights=f"chgrp {TEST_USER_ID} . * && chmod 770 . && chmod 660 *",
        probe=GRANTED_PROBE,
        load_mode="required",
    ),
}

# Access denied on open or flush: the scenario fails with the error of the step.
DENIED_ON_OPEN_OR_FLUSH_CASES = {
    # Read denied on open, in load mode Optional: an unreadable file is not a missing file.
    "data_unreadable": AccessCase(
        rights="chmod 600 kvs_1_0.json",
        probe="cat kvs_1_0.json",
        load_mode="optional",
        failing_step="create KVS instance",
        errors={"cpp": "KVS file read error", "rust": "KvsFileReadError"},
    ),
    "hash_unreadable": AccessCase(
        rights="chmod 600 kvs_1_0.hash",
        probe="cat kvs_1_0.hash",
        load_mode="optional",
        failing_step="create KVS instance",
        errors={"cpp": "KVS hash file read error", "rust": "KvsHashFileReadError"},
    ),
    "defaults_unreadable": AccessCase(
        rights="chmod 600 kvs_1_default.json",
        probe="cat kvs_1_default.json",
        load_mode="optional",
        failing_step="create KVS instance",
        errors={"cpp": "KVS file read error", "rust": "KvsFileReadError"},
    ),
    "defaults_hash_unreadable": AccessCase(
        rights="chmod 600 kvs_1_default.hash",
        probe="cat kvs_1_default.hash",
        load_mode="optional",
        failing_step="create KVS instance",
        errors={"cpp": "KVS hash file read error", "rust": "KvsHashFileReadError"},
    ),
    # Write denied on flush.
    "folder_read_only": AccessCase(
        rights="chmod 555 .",
        probe="touch probe",
        load_mode="required",
        failing_step="flush",
        errors={"cpp": "Physical storage failure", "rust": "PhysicalStorageFailure"},
    ),
}

# Read denied after the open: the scenario logs the error under "load_error" and ends without an error.
DENIED_ON_RESTORE_OR_DISCARD_CASES = {
    "snapshot_unreadable": AccessCase(
        rights="chmod 600 kvs_1_1.json",
        probe="cat kvs_1_1.json",
        load_mode="required",
        scenario="values_after_restore",
        failing_step="restore snapshot",
        errors={"cpp": "KVS file read error", "rust": "KvsFileReadError"},
    ),
    # Discard after an open that reads no storage.
    "data_unreadable_on_discard": AccessCase(
        rights="chmod 600 kvs_1_0.json",
        probe="cat kvs_1_0.json",
        load_mode="ignored",
        scenario="values_after_discard",
        failing_step="discard",
        # Rust has no discard API.
        errors={"cpp": "KVS file read error"},
    ),
}

# Exit code of the shell when the probe result does not match the case.
PROBE_MISMATCH = 3

# Known C++ defect, eclipse-score/persistency#800.
CPP_UNREADABLE_AS_MISSING = (
    "C++ reads an unreadable optional data or defaults file like a missing file (eclipse-score/persistency#800)"
)

# Known Rust defect, eclipse-score/persistency#801.
RUST_UNMAPPED_PERMISSION_ERROR = "Rust reports a permission error as UnmappedError (eclipse-score/persistency#801)"

# Rust has no API to discard pending changes.
RUST_NO_DISCARD = "Rust KVS has no API to reload from storage (https://github.com/eclipse-score/persistency/issues/713)"


# All access cases, by name, for the shared fixtures.
ACCESS_CASES = GRANTED_CASES | DENIED_ON_OPEN_OR_FLUSH_CASES | DENIED_ON_RESTORE_OR_DISCARD_CASES


class AccessScenario(CommonScenario):
    """
    Common fixtures of the access tests.
    The KVS runs as a user without root rights, and root owns the files and the folder.
    Each case runs once, in its own folder, with the access rights of the case.
    """

    @pytest.fixture(scope="class")
    def temp_dir(self, target: Target, version: str, access: str) -> Generator[Path, None, None]:
        # Own working directory per case, because each case sets its own access rights.
        yield from temp_dir_common(target, self.__class__.__name__, version, access)

    @pytest.fixture(scope="class")
    def scenario_name(self, access: str) -> str:
        return f"cit.persistency.{ACCESS_CASES[access].scenario}"

    @pytest.fixture(scope="class")
    def test_config(self, target: Target, temp_dir: Path, version: str, access: str) -> dict[str, Any]:
        """
        Write the storage, snapshot 1 and defaults files as root, with folder mode 777 and file mode 644.
        Then set the access rights of the case.
        Return the input that opens the KVS with the load mode of the case.
        """
        case = ACCESS_CASES[access]
        if version == "rust" and case.scenario == "values_after_discard":
            pytest.skip(RUST_NO_DISCARD)
        write_file_and_hash_on_target(target, temp_dir / f"kvs_{INSTANCE_ID}_0.json", STORED_DATA)
        write_file_and_hash_on_target(target, temp_dir / f"kvs_{INSTANCE_ID}_1.json", SNAPSHOT_DATA)
        create_defaults_file(target, temp_dir, INSTANCE_ID, {"default": ("i32", 3)})
        folder = shlex.quote(str(temp_dir))
        execute_checked(target, f"cd {folder} && chown 0:0 . * && chmod 777 . && chmod 644 * && {case.rights}")
        return {
            "kvs_parameters": {
                "instance_id": INSTANCE_ID,
                "dir": str(temp_dir),
                "kvs_load": case.load_mode,
                "defaults": case.load_mode,
            }
        }

    @pytest.fixture(scope="class")
    def command(
        self,
        target: Target,
        target_path: Path,
        scenario_name: str,
        test_config: dict[str, Any],
        temp_dir: Path,
        access: str,
    ) -> list[str]:
        """
        Shell that runs the probe as the test user and then replaces itself with the scenario as the test user.
        It exits with PROBE_MISMATCH if the filesystem does not deny or grant the probe as the case expects.
        """
        as_user = shlex.join(AS_TEST_USER[execute_checked(target, "uname -s").strip()])
        # The probe output is dropped, because the scenario logs go to stdout.
        probe = f"{as_user} /bin/sh -c {shlex.quote(ACCESS_CASES[access].probe)} > /dev/null"
        expected_probe = probe if access in GRANTED_CASES else f"! {probe}"
        scenario = shlex.join(scenario_command(target_path, scenario_name, test_config))
        # The QNX image has "sh" only as "/bin/sh", not in the PATH.
        return [
            "/bin/sh",
            "-c",
            f"cd {shlex.quote(str(temp_dir))} && {{ {expected_probe} || exit {PROBE_MISMATCH}; }} "
            f"&& exec {as_user} {scenario}",
        ]


@add_test_properties(
    partially_verifies=["comp_req__kvs__permission_control"],
    test_type="requirements-based",
    derivation_technique="equivalence-classes",
)
@pytest.mark.parametrize("version", ["cpp", "rust"], scope="class")
@pytest.mark.parametrize("access", list(GRANTED_CASES), scope="class")
class TestAccessGrantedByFilesystem(AccessScenario):
    """
    Verifies that the KVS reads and writes its files when the filesystem grants the access.
    The group or other bits grant the access to a user who owns no file.
    """

    def test_granted_access_loads_and_stores(
        self,
        target: Target,
        target_path: Path,
        temp_dir: Path,
        execution_timeout: float,
        results: ScenarioResult,
        logs_info_level: LogContainer,
    ):
        """
        Checks that the KVS loads and flushes its data when the group or other bits grant the access.

        Steps:
        1. As root, write "kvs_1_0.json" with "stored" = 1, snapshot 1 and a defaults file, and set the rights.
        2. As the test user (ID 1000), read and write each file and the folder.
        3. As the test user, open the KVS, set "written" = 2 and flush.
        4. Open the KVS in a new process and log the stored values.

        Expected result:
        - Precondition: the filesystem grants the probe.
        - The open loads "stored" = 1.
        - The new process loads "stored" = 1 and "written" = 2.
        """
        assert results.return_code != PROBE_MISMATCH, f"precondition: probe result does not match: {results.stderr}"
        assert results.return_code == ResultCode.SUCCESS, results.stderr
        assert {log.key: log.value for log in logs_info_level.get_logs("key")} == {"stored": 1}
        config = {"kvs_parameters": {"instance_id": INSTANCE_ID, "dir": str(temp_dir), "kvs_load": "required"}}
        restart = run_named_scenario(target, target_path, "cit.persistency.stored_values", config, execution_timeout)
        assert restart.return_code == ResultCode.SUCCESS, restart.stderr
        assert stored_values(restart, target_path) == {"stored": 1, "written": 2}


@add_test_properties(
    partially_verifies=["comp_req__kvs__permission_err_hndl", "comp_req__kvs__permission_control"],
    test_type="fault-injection",
    derivation_technique="equivalence-classes",
)
@pytest.mark.parametrize("version", ["cpp", "rust"], scope="class")
class TestAccessDeniedByFilesystem(AccessScenario):
    """
    Verifies that the KVS reports an error when the filesystem denies the access.
    The open, the flush, the snapshot restore or the discard meets an unreadable file or a read-only folder.
    """

    @pytest.mark.parametrize("access", list(DENIED_ON_OPEN_OR_FLUSH_CASES), scope="class")
    def test_denied_open_or_flush_reports_error(
        self,
        request: pytest.FixtureRequest,
        version: str,
        access: str,
        results: ScenarioResult,
    ):
        """
        Checks that the open or the flush fails with the error code of the denied access.

        Steps:
        1. As root, write "kvs_1_0.json" with "stored" = 1, snapshot 1 and a defaults file, and set the rights.
        2. As the test user (ID 1000), read the file or write to the folder of the case.
        3. As the test user, open the KVS, set "written" = 2 and flush.

        Expected result:
        - Precondition: the filesystem denies the probe, and no other step fails.
        - The step of the case fails with one error, which has the C++ error code of the case.

        Known defect, strict xfail: C++ reads an unreadable optional file as missing (eclipse-score/persistency#800).
        Known defect, strict xfail: Rust reports a denied open as UnmappedError (eclipse-score/persistency#801).
        """
        assert results.return_code != PROBE_MISMATCH, f"precondition: probe result does not match: {results.stderr}"
        case = ACCESS_CASES[access]
        prefix = f"Failed to {case.failing_step}: "
        reported = [line.removeprefix(prefix) for line in results.stderr.splitlines() if line.startswith(prefix)]
        # The process fails if and only if the step of the case fails.
        expected_code = ResultCode.PANIC if reported else ResultCode.SUCCESS
        assert results.return_code == expected_code, f"another step failed: {results.stderr}"
        if version == "cpp" and access in ("data_unreadable", "defaults_unreadable"):
            request.applymarker(pytest.mark.xfail(strict=True, reason=CPP_UNREADABLE_AS_MISSING))
        assert len(reported) == 1, f"expected '{case.failing_step}' to report one error: {results.stderr}"
        if version == "rust" and case.failing_step != "flush":
            request.applymarker(pytest.mark.xfail(strict=True, reason=RUST_UNMAPPED_PERMISSION_ERROR))
        assert reported == [case.errors[version]]

    @pytest.mark.parametrize("access", list(DENIED_ON_RESTORE_OR_DISCARD_CASES), scope="class")
    def test_denied_restore_or_discard_reports_error(
        self,
        request: pytest.FixtureRequest,
        version: str,
        access: str,
        results: ScenarioResult,
        logs_info_level: LogContainer,
    ):
        """
        Checks that the restore or the discard returns the error code of the denied read.

        Steps:
        1. As root, write "kvs_1_0.json" with "stored" = 1, snapshot 1 and a defaults file, and set the rights.
        2. As the test user (ID 1000), read the file of the case.
        3. As the test user, open the KVS, restore snapshot 1 or discard, and log the error.

        Expected result:
        - Precondition: the filesystem denies the probe, and the open succeeds.
        - The step of the case returns one error, which has the C++ error code of the case.

        Known defect, strict xfail: C++ reads an unreadable optional file as missing (eclipse-score/persistency#800).
        Known defect, strict xfail: Rust reports every denied access as UnmappedError (eclipse-score/persistency#801).
        """
        assert results.return_code != PROBE_MISMATCH, f"precondition: probe result does not match: {results.stderr}"
        # The scenario logs the error of the step and ends without an error, so a failure is from another step.
        assert results.return_code == ResultCode.SUCCESS, f"another step failed: {results.stderr}"
        case = ACCESS_CASES[access]
        reported = [log.load_error for log in logs_info_level.get_logs("load_error")]
        if version == "cpp" and access == "data_unreadable_on_discard":
            request.applymarker(pytest.mark.xfail(strict=True, reason=CPP_UNREADABLE_AS_MISSING))
        assert len(reported) == 1, f"expected '{case.failing_step}' to report one error, logged errors: {reported}"
        if version == "rust":
            request.applymarker(pytest.mark.xfail(strict=True, reason=RUST_UNMAPPED_PERMISSION_ERROR))
        assert reported == [case.errors[version]]
