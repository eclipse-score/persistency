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


# Access cases by name.
ACCESS_CASES = {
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
    # Read denied after the open: snapshot restore, and discard after an open that reads no storage.
    "snapshot_unreadable": AccessCase(
        rights="chmod 600 kvs_1_1.json",
        probe="cat kvs_1_1.json",
        load_mode="required",
        scenario="values_after_restore",
        failing_step="restore snapshot",
        errors={"cpp": "KVS file read error", "rust": "KvsFileReadError"},
    ),
    "data_unreadable_on_discard": AccessCase(
        rights="chmod 600 kvs_1_0.json",
        probe="cat kvs_1_0.json",
        load_mode="ignored",
        scenario="values_after_discard",
        failing_step="discard",
        # Rust has no discard API.
        errors={"cpp": "KVS file read error"},
    ),
    # Read and write granted by the other bits or the group bits, to a user who owns no file.
    "other_access": AccessCase(rights="chmod 666 *", probe=GRANTED_PROBE, load_mode="required"),
    "group_access": AccessCase(
        rights=f"chgrp {TEST_USER_ID} . * && chmod 770 . && chmod 660 *",
        probe=GRANTED_PROBE,
        load_mode="required",
    ),
}

# Steps whose scenario logs the error under "load_error" and ends without an error.
LOGGED_STEPS = ("restore snapshot", "discard")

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


@add_test_properties(
    partially_verifies=["comp_req__kvs__permission_err_hndl", "comp_req__kvs__permission_control"],
    test_type="fault-injection",
    derivation_technique="equivalence-classes",
)
@pytest.mark.parametrize("version", ["cpp", "rust"], scope="class")
@pytest.mark.parametrize("access", list(ACCESS_CASES), scope="class")
class TestAccessDecidedByFilesystem(CommonScenario):
    """
    Verifies that only the filesystem decides if the KVS may read and write its files.
    The KVS runs as a user without root rights, and root owns the files and the folder.
    When the filesystem denies a read or a write, the open, flush, restore or discard reports an error.
    When the group or other bits grant the access, the KVS does not refuse it.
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
        case = ACCESS_CASES[access]
        # The probe output is dropped, because the scenario logs go to stdout.
        probe = f"{as_user} /bin/sh -c {shlex.quote(case.probe)} > /dev/null"
        expected_probe = probe if case.failing_step is None else f"! {probe}"
        scenario = shlex.join(scenario_command(target_path, scenario_name, test_config))
        # The QNX image has "sh" only as "/bin/sh", not in the PATH.
        return [
            "/bin/sh",
            "-c",
            f"cd {shlex.quote(str(temp_dir))} && {{ {expected_probe} || exit {PROBE_MISMATCH}; }} "
            f"&& exec {as_user} {scenario}",
        ]

    def test_result_follows_filesystem(
        self,
        request: pytest.FixtureRequest,
        target: Target,
        target_path: Path,
        temp_dir: Path,
        execution_timeout: float,
        version: str,
        access: str,
        results: ScenarioResult,
        logs_info_level: LogContainer,
    ):
        """
        Checks that the KVS reports each access that the filesystem denies and does each access that it grants.

        Steps:
        1. As root, write "kvs_1_0.json" with "stored" = 1, snapshot 1 and a defaults file, and set the rights.
        2. As the test user (ID 1000), run the probe of the case in the folder.
        3. As the test user, open the KVS, then restore snapshot 1, discard, or set "written" = 2 and flush.
        4. Only for granted cases, open the KVS in a new process and log the stored values.

        Expected result:
        - Precondition: the filesystem denies or grants the probe as the case expects.
        - Denied cases: the open, flush, restore or discard reports the expected error code of the case.
        - Granted cases: the open loads "stored" = 1, and the new process loads "stored" = 1 and "written" = 2.

        Known defect, strict xfail: C++ reads an unreadable optional file as missing (eclipse-score/persistency#800).
        Known defect, strict xfail: Rust reports every denied access as UnmappedError (eclipse-score/persistency#801).
        """
        assert results.return_code != PROBE_MISMATCH, f"precondition: probe result does not match: {results.stderr}"
        logged = {log.key: log.value for log in logs_info_level.get_logs("key")}
        case = ACCESS_CASES[access]
        if case.failing_step is None:
            assert results.return_code == ResultCode.SUCCESS, results.stderr
            assert logged == {"stored": 1}
            config = {"kvs_parameters": {"instance_id": INSTANCE_ID, "dir": str(temp_dir), "kvs_load": "required"}}
            restart = run_named_scenario(
                target, target_path, "cit.persistency.stored_values", config, execution_timeout
            )
            assert restart.return_code == ResultCode.SUCCESS, restart.stderr
            assert stored_values(restart, target_path) == {"stored": 1, "written": 2}
            return

        if version == "cpp" and access in ("data_unreadable", "defaults_unreadable", "data_unreadable_on_discard"):
            request.applymarker(pytest.mark.xfail(strict=True, reason=CPP_UNREADABLE_AS_MISSING))
        step = case.failing_step
        if step in LOGGED_STEPS:
            assert results.return_code == ResultCode.SUCCESS, results.stderr
            load_error = logs_info_level.find_log("load_error")
            assert load_error is not None, f"expected '{step}' to fail with an error, logged values: {logged}"
            reported = load_error.load_error
        else:
            assert results.return_code == ResultCode.PANIC, (
                f"expected '{step}' to fail with an error, got return code {results.return_code}, "
                f"logged values: {logged}, stderr: {results.stderr}"
            )
            prefix = f"Failed to {step}: "
            assert prefix in results.stderr, f"another step failed: {results.stderr}"
            reported = results.stderr.split(prefix, 1)[1].splitlines()[0]
        if version == "rust":
            request.applymarker(pytest.mark.xfail(strict=True, reason=RUST_UNMAPPED_PERMISSION_ERROR))
        assert reported == case.errors[version]
