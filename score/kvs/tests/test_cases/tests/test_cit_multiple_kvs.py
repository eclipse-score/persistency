# *******************************************************************************
# Copyright (c) 2025 Contributors to the Eclipse Foundation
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
import shlex
from collections.abc import Generator
from pathlib import Path
from typing import Any

import pytest
from common import (
    CommonScenario,
    ResultCode,
    logs_from_stdout,
    run_named_scenario,
    run_scenario_on_target,
    scenario_command,
    temp_dir_common,
    write_file_and_hash_on_target,
)
from score.itf.plugins.core import Target
from test_properties import add_test_properties
from testing_utils import LogContainer, ScenarioResult

pytestmark = pytest.mark.parametrize("version", ["rust", "cpp"], scope="class")

# Instance that process A holds open, and another instance in the same folder.
INSTANCE_ID = 1
OTHER_INSTANCE_ID = 2

# Scenario that opens an instance and logs the result.
OPEN_SCENARIO = "cit.multiple_kvs.open_instance"

# Load mode of every open in a case, and whether storage files exist before the first open.
STORAGE_EXISTS = {"ignored": True, "optional": False, "required": True}

# Known defect in both implementations, eclipse-score/persistency#794.
NO_PROCESS_LOCK = (
    "No implementation prevents a second process from opening an open instance (eclipse-score/persistency#794)"
)


@add_test_properties(
    partially_verifies=[
        "comp_req__kvs__multi_instance",
        "comp_req__kvs__concurrency",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
class TestMultipleInstanceIds(CommonScenario):
    """Verifies that multiple KVS instances with different IDs store and retrieve independent values.

    The instances must not interfere with each other.
    """

    @pytest.fixture(scope="class")
    def scenario_name(self) -> str:
        return "cit.multiple_kvs.multiple_instance_ids"

    @pytest.fixture(scope="class")
    def test_config(self, temp_dir: Path) -> dict[str, Any]:
        return {
            "kvs_parameters_1": {"kvs_parameters": {"instance_id": 1, "dir": str(temp_dir)}},
            "kvs_parameters_2": {"kvs_parameters": {"instance_id": 2, "dir": str(temp_dir)}},
        }

    def test_ok(self, results: ScenarioResult, logs_info_level: LogContainer):
        assert results.return_code == ResultCode.SUCCESS

        key = "number"
        log1 = logs_info_level.find_log("instance", value="kvs1")
        assert log1 is not None
        assert log1.key == key
        assert round(log1.value, 1) == 111.1

        log2 = logs_info_level.find_log("instance", value="kvs2")
        assert log2 is not None
        assert log2.key == key
        assert round(log2.value, 1) == 222.2


@add_test_properties(
    partially_verifies=[
        "comp_req__kvs__multi_instance",
        "comp_req__kvs__concurrency",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
class TestSameInstanceIdSameValue(CommonScenario):
    """Checks that multiple KVS instances with the same ID and key maintain consistent values across instances."""

    @pytest.fixture(scope="class")
    def scenario_name(self) -> str:
        return "cit.multiple_kvs.same_instance_id_same_value"

    @pytest.fixture(scope="class")
    def test_config(self, temp_dir: Path) -> dict[str, Any]:
        return {"kvs_parameters": {"instance_id": 1, "dir": str(temp_dir)}}

    def test_ok(self, results: ScenarioResult, logs_info_level: LogContainer):
        assert results.return_code == ResultCode.SUCCESS

        key = "number"
        log1 = logs_info_level.find_log("instance", value="kvs1")
        assert log1 is not None
        assert log1.key == key
        assert round(log1.value, 1) == 111.1

        log2 = logs_info_level.find_log("instance", value="kvs2")
        assert log2 is not None
        assert log2.key == key
        assert round(log2.value, 1) == 111.1

        assert log1.value == log2.value


@add_test_properties(
    partially_verifies=[
        "comp_req__kvs__multi_instance",
        "comp_req__kvs__concurrency",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
class TestSameInstanceIdDifferentValue(CommonScenario):
    """Verifies that two handles opened with the same instance ID share one in-memory state.

    A value set through the second handle is visible through the first before any flush.
    After a restart, both handles read the last written value.
    """

    @pytest.fixture(scope="class")
    def scenario_name(self) -> str:
        return "cit.multiple_kvs.same_instance_id_diff_value"

    @pytest.fixture(scope="class")
    def test_config(self, temp_dir: Path) -> dict[str, Any]:
        return {"kvs_parameters": {"instance_id": 1, "dir": str(temp_dir)}}

    def test_ok(self, results: ScenarioResult, logs_info_level: LogContainer):
        assert results.return_code == ResultCode.SUCCESS

        key = "number"
        # Read through the first handle right after the second handle's write, before any flush.
        shared_log = logs_info_level.find_log("instance", value="kvs1_before_flush")
        assert shared_log is not None
        assert shared_log.key == key
        assert round(shared_log.value, 1) == 222.2

        # Values read after the restart.
        log1 = logs_info_level.find_log("instance", value="kvs1")
        assert log1 is not None
        assert log1.key == key
        assert round(log1.value, 1) == 222.2

        log2 = logs_info_level.find_log("instance", value="kvs2")
        assert log2 is not None
        assert log2.key == key
        assert round(log2.value, 1) == 222.2

        assert log1.value == log2.value


@add_test_properties(
    fully_verifies=["comp_req__kvs__single_process_access"],
    partially_verifies=["comp_req__kvs__multi_instance"],
    test_type="fault-injection",
    derivation_technique="requirements-analysis",
)
@pytest.mark.parametrize("kvs_load", list(STORAGE_EXISTS), scope="class")
class TestSingleProcessAccess(CommonScenario):
    """
    Verifies that a second process cannot open a KVS instance that another process holds open.
    Controls: another instance opens at the same time, and the instance opens after the holder ends or is killed.
    Each case opens in one load mode, so the protection must not depend on reading storage files.
    For "optional", the folder has no storage files.
    Out of scope: a holder and an opener of different implementations.
    """

    @pytest.fixture(scope="class")
    def temp_dir(self, target: Target, version: str, kvs_load: str) -> Generator[Path, None, None]:
        # Own working directory per case, because each case has its own storage files.
        yield from temp_dir_common(target, self.__class__.__name__, version, kvs_load)

    @pytest.fixture(scope="class")
    def scenario_name(self) -> str:
        return "cit.multiple_kvs.hold_instance"

    @pytest.fixture(scope="class")
    def test_config(self, target: Target, temp_dir: Path, kvs_load: str, execution_timeout: float) -> dict[str, Any]:
        """
        Leave storage files for both instances, except for case "optional".
        Return the input of process A.
        """
        if STORAGE_EXISTS[kvs_load]:
            for instance_id in (INSTANCE_ID, OTHER_INSTANCE_ID):
                write_file_and_hash_on_target(target, temp_dir / f"kvs_{instance_id}_0.json", b'{"t":"obj","v":{}}')
        return {
            "kvs_parameters": {"instance_id": INSTANCE_ID, "dir": str(temp_dir), "kvs_load": kvs_load},
            "ready_file": str(temp_dir / "ready"),
            "release_file": str(temp_dir / "release"),
            # Process A gives up after half the execution timeout, before the target kills the shell.
            "timeout_ms": int(execution_timeout * 500),
        }

    @pytest.fixture(scope="class")
    def command(self, target_path: Path, scenario_name: str, test_config: dict[str, Any]) -> list[str]:
        """
        Shell that starts process A in the background.
        While A holds instance 1, process B opens instance 1 and process C opens instance 2.
        Then the shell releases A and ends with the exit code of A.
        """
        holder = shlex.join(scenario_command(target_path, scenario_name, test_config))
        same, other = (
            shlex.join(
                scenario_command(
                    target_path,
                    OPEN_SCENARIO,
                    {"kvs_parameters": {**test_config["kvs_parameters"], "instance_id": instance_id}},
                )
            )
            for instance_id in (INSTANCE_ID, OTHER_INSTANCE_ID)
        )
        ready = shlex.quote(test_config["ready_file"])
        release = shlex.quote(test_config["release_file"])
        # The wait for the ready file ends early if A has ended.
        script = (
            f"{holder} & "
            f"while [ ! -e {ready} ] && kill -0 $! 2>/dev/null; do sleep 0.01; done; "
            f"{same}; {other}; : > {release}; wait $!"
        )
        # The QNX image has "sh" only as "/bin/sh", not in the PATH.
        return ["/bin/sh", "-c", script]

    def test_second_process_cannot_open_held_instance(
        self, request: pytest.FixtureRequest, results: ScenarioResult, logs_info_level: LogContainer
    ):
        """
        Checks that a second process cannot open the instance while process A holds it open.

        Steps:
        1. Leave storage files for instances 1 and 2 in an empty folder, except for case "optional".
        2. Start process A: it opens instance 1, creates a ready file and waits for a release file.
        3. When the ready file exists, start process B: it opens instance 1 in the same folder.
        4. Create the release file and wait until process A ends.

        Expected result:
        - Precondition: process A ends without an error after the release.
        - The open in process B returns an error.

        Known defect (eclipse-score/persistency#794): no implementation locks an instance against other processes.
        Both implementations are strict xfail.
        """
        assert results.return_code == ResultCode.SUCCESS, results.stderr
        same = logs_info_level.find_log("instance_id", value=INSTANCE_ID)
        assert same is not None, f"process B logged no open result: {results.stderr}"
        request.applymarker(pytest.mark.xfail(strict=True, reason=NO_PROCESS_LOCK))
        assert not same.opened, "process B opened instance 1 while process A held it open"

    def test_other_instance_opens_while_held(self, results: ScenarioResult, logs_info_level: LogContainer):
        """
        Checks that another instance in the same folder opens while process A holds instance 1 open.

        Steps:
        1. Run steps 1 to 3 of "test_second_process_cannot_open_held_instance".
        2. After process B, start process C: it opens instance 2 in the same folder.
        3. Create the release file and wait until process A ends.

        Expected result:
        - Precondition: process A ends without an error after the release.
        - The open in process C succeeds.
        """
        assert results.return_code == ResultCode.SUCCESS, results.stderr
        other = logs_info_level.find_log("instance_id", value=OTHER_INSTANCE_ID)
        assert other is not None, f"process C logged no open result: {results.stderr}"
        assert other.opened, f"process C failed to open instance 2: {other.open_error}"

    def test_instance_opens_after_holder_ends(
        self,
        target: Target,
        target_path: Path,
        test_config: dict[str, Any],
        execution_timeout: float,
        results: ScenarioResult,
    ):
        """
        Checks that instance 1 opens again after process A has ended.

        Steps:
        1. Run all steps of "test_other_instance_opens_while_held".
        2. Start process D: it opens instance 1 in the same folder.

        Expected result:
        - Precondition: process A ends without an error after the release.
        - The open in process D succeeds.
        """
        assert results.return_code == ResultCode.SUCCESS, results.stderr
        config = {"kvs_parameters": test_config["kvs_parameters"]}
        after = run_named_scenario(target, target_path, OPEN_SCENARIO, config, execution_timeout)
        assert after.return_code == ResultCode.SUCCESS, after.stderr
        log = logs_from_stdout(after.stdout).find_log("instance_id", value=INSTANCE_ID)
        assert log is not None, f"process D logged no open result: {after.stderr}"
        assert log.opened, f"process D failed to open instance 1: {log.open_error}"

    def test_instance_opens_after_holder_is_killed(
        self,
        target: Target,
        target_path: Path,
        temp_dir: Path,
        scenario_name: str,
        test_config: dict[str, Any],
        execution_timeout: float,
    ):
        """
        Checks that instance 1 opens again after process A was killed while it held the instance open.

        Steps:
        1. Leave storage files for instances 1 and 2 in an empty folder, except for case "optional".
        2. Start process A: it opens instance 1, creates its own ready file and waits for a release file.
        3. When the ready file exists, kill process A with SIGKILL and wait until it ends.
        4. Start process E: it opens instance 1 in the same folder.

        Expected result:
        - Precondition: process A still runs when it is killed.
        - The open in process E succeeds.
        """
        # Own ready and release files, so this test does not depend on the shell of the other tests.
        config = {
            **test_config,
            "ready_file": str(temp_dir / "killed_ready"),
            "release_file": str(temp_dir / "killed_release"),
        }
        holder = shlex.join(scenario_command(target_path, scenario_name, config))
        opener = shlex.join(scenario_command(target_path, OPEN_SCENARIO, {"kvs_parameters": config["kvs_parameters"]}))
        ready = shlex.quote(config["ready_file"])
        # The shell ends with exit code 3 if process A has already ended before the kill.
        script = (
            f"{holder} & "
            f"while [ ! -e {ready} ] && kill -0 $! 2>/dev/null; do sleep 0.01; done; "
            f"kill -9 $! || exit 3; wait $!; exec {opener}"
        )
        # The QNX image has "sh" only as "/bin/sh", not in the PATH.
        killed = run_scenario_on_target(target, ["/bin/sh", "-c", script], execution_timeout)
        assert killed.return_code == ResultCode.SUCCESS, f"precondition or open failed: {killed.stderr}"
        log = logs_from_stdout(killed.stdout).find_log("instance_id", value=INSTANCE_ID)
        assert log is not None, f"process E logged no open result: {killed.stderr}"
        assert log.opened, f"process E failed to open instance 1: {log.open_error}"
