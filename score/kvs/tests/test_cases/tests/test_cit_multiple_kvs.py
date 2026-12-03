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
    execute_checked,
    file_exists,
    logs_from_stdout,
    read_file_on_target,
    run_named_scenario,
    run_scenario_on_target,
    scenario_command,
    scenario_executable,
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


def shell_command(executable: Path, scenario: str, config: dict[str, Any]) -> str:
    """One process of the test scenario as a shell command."""
    return shlex.join(scenario_command(executable, scenario, config))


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
@pytest.mark.parametrize("opener", ["cpp", "rust"], ids=["opener_cpp", "opener_rust"], scope="class")
class TestSingleProcessAccess(CommonScenario):
    """
    Verifies that a second process cannot open a KVS instance that another process holds open.
    Controls: another instance opens while A holds it, and the instance opens after A closes it, ends or dies.
    Each case opens in one load mode, so the protection must not depend on reading storage files.
    For "optional", the folder has no storage files.
    Processes A and F run implementation "version", and all other processes run implementation "opener".
    """

    @pytest.fixture(scope="class")
    def temp_dir(self, target: Target, version: str, kvs_load: str, opener: str) -> Generator[Path, None, None]:
        # Own working directory per case, because each case has its own storage files.
        yield from temp_dir_common(target, self.__class__.__name__, version, kvs_load, opener)

    @pytest.fixture(scope="class")
    def opener_path(self, target: Target, opener: str, request: pytest.FixtureRequest) -> Path:
        """Path to the test scenario executable of implementation "opener"."""
        return scenario_executable(target, opener, request)

    @pytest.fixture(scope="class")
    def folder_aliases(self, target: Target, temp_dir: Path) -> dict[str, Path]:
        """
        Create the symlink "alias" in the folder, pointing to the folder.
        Return other spellings of the folder: the symlink, and "<folder>/../<name>".
        """
        aliases = {"symlink": temp_dir / "alias", "dotdot": temp_dir / ".." / temp_dir.name}
        execute_checked(target, f"ln -s {shlex.quote(str(temp_dir))} {shlex.quote(str(aliases['symlink']))}")
        return aliases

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
            # A process gives up waiting after half the execution timeout in total, before the target kills the shell.
            "timeout_ms": int(execution_timeout * 500),
        }

    @pytest.fixture(scope="class")
    def command(
        self,
        target_path: Path,
        opener_path: Path,
        temp_dir: Path,
        folder_aliases: dict[str, Path],
        scenario_name: str,
        test_config: dict[str, Any],
    ) -> list[str]:
        """
        Shell that starts process A in the background.
        While A holds instance 1, process B opens instance 1 twice and process C opens instance 2.
        Then process B opens instance 1 through each folder alias, with its own output file.
        Then the shell releases A and ends with the exit code of A.
        """

        def open_command(**kvs_parameters: Any) -> str:
            """Process of implementation "opener" that opens with the parameters of A, changed by "kvs_parameters"."""
            config = {"kvs_parameters": {**test_config["kvs_parameters"], **kvs_parameters}}
            return shell_command(opener_path, OPEN_SCENARIO, config)

        holder = shell_command(target_path, scenario_name, test_config)
        same = open_command(instance_id=INSTANCE_ID)
        other = open_command(instance_id=OTHER_INSTANCE_ID)
        aliased_commands = []
        for name, path in folder_aliases.items():
            output = shlex.quote(str(temp_dir / f"alias_{name}.out"))
            aliased_commands.append(f"{open_command(dir=str(path))} >{output}")
        aliased = "; ".join(aliased_commands)
        ready = shlex.quote(test_config["ready_file"])
        release = shlex.quote(test_config["release_file"])
        # The wait for the ready file ends early if A has ended.
        script = (
            f"{holder} & "
            f"while [ ! -e {ready} ] && kill -0 $! 2>/dev/null; do sleep 0.01; done; "
            f"{same}; {same}; {other}; {aliased}; : > {release}; wait $!"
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
        4. Process B opens instance 1 a second time.
        5. Create the release file and wait until process A ends.

        Expected result:
        - Precondition: process A ends without an error after the release, and B logs 2 open results.
        - Both opens in process B return an error.

        Known defect (eclipse-score/persistency#794): no implementation locks an instance against other processes.
        Both implementations are strict xfail.
        """
        assert results.return_code == ResultCode.SUCCESS, results.stderr
        same = logs_info_level.get_logs("instance_id", value=INSTANCE_ID)
        assert len(same) == 2, f"process B logged {len(same)} open results: {results.stderr}"
        request.applymarker(pytest.mark.xfail(strict=True, reason=NO_PROCESS_LOCK))
        assert not any(log.opened for log in same), "process B opened instance 1 while process A held it open"

    def test_other_instance_opens_while_held(self, results: ScenarioResult, logs_info_level: LogContainer):
        """
        Checks that another instance in the same folder opens while process A holds instance 1 open.

        Steps:
        1. Run steps 1 to 4 of "test_second_process_cannot_open_held_instance".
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

    @pytest.mark.parametrize("alias", ["symlink", "dotdot"])
    def test_aliased_folder_cannot_open_held_instance(
        self,
        request: pytest.FixtureRequest,
        target: Target,
        temp_dir: Path,
        folder_aliases: dict[str, Path],
        alias: str,
        results: ScenarioResult,
    ):
        """
        Checks that a process cannot open the held instance through another spelling of its folder.

        Steps:
        1. Create the symlink "alias" in the folder, pointing to the folder.
        2. Run steps 1 and 2 of "test_other_instance_opens_while_held".
        3. Process B opens instance 1 through the folder spelling "alias": the symlink or "<folder>/../<name>".
        4. Create the release file and wait until process A ends.

        Expected result:
        - Precondition: process A ends without an error, the spelling reaches its ready file, and B logs a result.
        - The open through the spelling returns an error.

        Known defect (eclipse-score/persistency#794): no implementation locks an instance against other processes.
        Both implementations are strict xfail.
        """
        assert results.return_code == ResultCode.SUCCESS, results.stderr
        assert file_exists(target, folder_aliases[alias] / "ready"), f"{folder_aliases[alias]} is not the folder of A"
        output = read_file_on_target(target, temp_dir / f"alias_{alias}.out").decode()
        log = logs_from_stdout(output).find_log("instance_id", value=INSTANCE_ID)
        assert log is not None, f"process B logged no open result through {alias}: {results.stderr}"
        request.applymarker(pytest.mark.xfail(strict=True, reason=NO_PROCESS_LOCK))
        assert not log.opened, f"process B opened instance 1 through {folder_aliases[alias]} while process A held it"

    def test_instance_opens_after_holder_ends(
        self,
        target: Target,
        opener_path: Path,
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
        after = run_named_scenario(target, opener_path, OPEN_SCENARIO, config, execution_timeout)
        assert after.return_code == ResultCode.SUCCESS, after.stderr
        log = logs_from_stdout(after.stdout).find_log("instance_id", value=INSTANCE_ID)
        assert log is not None, f"process D logged no open result: {after.stderr}"
        assert log.opened, f"process D failed to open instance 1: {log.open_error}"

    def test_instance_opens_after_holder_is_killed(
        self,
        target: Target,
        target_path: Path,
        opener_path: Path,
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
        holder = shell_command(target_path, scenario_name, config)
        opener = shell_command(opener_path, OPEN_SCENARIO, {"kvs_parameters": config["kvs_parameters"]})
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

    def test_instance_opens_after_holder_closes_it(
        self,
        target: Target,
        target_path: Path,
        opener_path: Path,
        temp_dir: Path,
        scenario_name: str,
        test_config: dict[str, Any],
        execution_timeout: float,
    ):
        """
        Checks that instance 1 opens after process A has closed it, while process A still runs.

        Steps:
        1. Leave storage files for instances 1 and 2 in an empty folder, except for case "optional".
        2. Start process A: it opens and closes instance 1, creates a closed file and waits for a release file.
        3. When the closed file exists, start process H: it opens instance 1 in the same folder.
        4. Create the release file and wait until process A ends.

        Expected result:
        - Precondition: process A still runs when process H starts, and ends without an error.
        - The open in process H succeeds.
        """
        # Own closed and release files, so this test does not depend on the shell of the other tests.
        config = {
            **test_config,
            "closed_file": str(temp_dir / "closed"),
            "release_file": str(temp_dir / "closed_release"),
        }
        holder = shell_command(target_path, scenario_name, config)
        opener = shell_command(opener_path, OPEN_SCENARIO, {"kvs_parameters": config["kvs_parameters"]})
        closed = shlex.quote(config["closed_file"])
        release = shlex.quote(config["release_file"])
        # The shell ends with exit code 3 if process A has already ended before process H starts.
        script = (
            f"{holder} & "
            f"while [ ! -e {closed} ] && kill -0 $! 2>/dev/null; do sleep 0.01; done; "
            f"kill -0 $! || exit 3; {opener}; : > {release}; wait $!"
        )
        # The QNX image has "sh" only as "/bin/sh", not in the PATH.
        closed_run = run_scenario_on_target(target, ["/bin/sh", "-c", script], execution_timeout)
        assert closed_run.return_code == ResultCode.SUCCESS, f"precondition failed: {closed_run.stderr}"
        log = logs_from_stdout(closed_run.stdout).find_log("instance_id", value=INSTANCE_ID)
        assert log is not None, f"process H logged no open result: {closed_run.stderr}"
        assert log.opened, f"process H failed to open instance 1: {log.open_error}"

    def test_one_of_two_simultaneous_processes_opens(
        self,
        request: pytest.FixtureRequest,
        target: Target,
        target_path: Path,
        opener_path: Path,
        temp_dir: Path,
        test_config: dict[str, Any],
        execution_timeout: float,
    ):
        """
        Checks that only one of two processes opens instance 1 when both open it at the same time.

        Steps:
        1. Leave storage files for instances 1 and 2 in an empty folder, except for case "optional".
        2. Start processes F and G: each creates its own waiting file and waits for a start file.
        3. When both waiting files exist, create the start file: F and G open instance 1 right after it.
        4. A process that opened instance 1 creates its own ready file and waits for a release file.
        5. When each process has a ready file or has ended, create the release file and wait for both.

        Expected result:
        - Precondition: both processes end without an error and log an open result.
        - Exactly one open succeeds, and the other open returns an error.

        Known defect (eclipse-score/persistency#794): no implementation locks an instance against other processes.
        Both implementations are strict xfail.
        """
        shared = {
            "start_file": str(temp_dir / "simultaneous_start"),
            "release_file": str(temp_dir / "simultaneous_release"),
            # F and G wait twice, so each wait gets half of this time.
            "timeout_ms": test_config["timeout_ms"] // 2,
        }
        config_f = {
            **test_config,
            **shared,
            "waiting_file": str(temp_dir / "simultaneous_waiting_f"),
            "ready_file": str(temp_dir / "simultaneous_ready_f"),
        }
        config_g = {
            **test_config,
            **shared,
            "waiting_file": str(temp_dir / "simultaneous_waiting_g"),
            "ready_file": str(temp_dir / "simultaneous_ready_g"),
        }
        process_f = shell_command(target_path, OPEN_SCENARIO, config_f)
        process_g = shell_command(opener_path, OPEN_SCENARIO, config_g)
        waiting_f, waiting_g = shlex.quote(config_f["waiting_file"]), shlex.quote(config_g["waiting_file"])
        ready_f, ready_g = shlex.quote(config_f["ready_file"]), shlex.quote(config_g["ready_file"])
        start, release = shlex.quote(shared["start_file"]), shlex.quote(shared["release_file"])
        # Own output file per process, so the logs of both processes do not mix.
        out_f = shlex.quote(str(temp_dir / "simultaneous_f.out"))
        out_g = shlex.quote(str(temp_dir / "simultaneous_g.out"))
        # Each wait for a file ends early if its process has ended.
        # The shell ends with the first non-zero exit code of F and G.
        script = (
            f"{process_f} >{out_f} & pf=$!; {process_g} >{out_g} & pg=$!; "
            f"while {{ [ ! -e {waiting_f} ] && kill -0 $pf 2>/dev/null; }} "
            f"|| {{ [ ! -e {waiting_g} ] && kill -0 $pg 2>/dev/null; }}; do sleep 0.01; done; "
            f": > {start}; "
            f"while {{ [ ! -e {ready_f} ] && kill -0 $pf 2>/dev/null; }} "
            f"|| {{ [ ! -e {ready_g} ] && kill -0 $pg 2>/dev/null; }}; do sleep 0.01; done; "
            f": > {release}; wait $pf; sf=$?; wait $pg; sg=$?; cat {out_f} {out_g}; "
            '[ "$sf" -eq 0 ] && exit "$sg"; exit "$sf"'
        )
        # The QNX image has "sh" only as "/bin/sh", not in the PATH.
        both = run_scenario_on_target(target, ["/bin/sh", "-c", script], execution_timeout)
        assert both.return_code == ResultCode.SUCCESS, both.stderr
        logs = logs_from_stdout(both.stdout).get_logs("instance_id", value=INSTANCE_ID)
        assert len(logs) == 2, f"processes F and G logged {len(logs)} open results: {both.stderr}"
        request.applymarker(pytest.mark.xfail(strict=True, reason=NO_PROCESS_LOCK))
        opened = sorted(log.opened for log in logs)
        assert opened == [False, True], f"open results of processes F and G: {opened}"
