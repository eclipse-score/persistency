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
import json
from collections.abc import Generator
from dataclasses import dataclass
from itertools import pairwise
from pathlib import Path
from typing import Any
from zlib import adler32

import pytest
from common import (
    CommonScenario,
    ResultCode,
    path_exists,
    temp_dir_common,
    write_file_and_hash_on_target,
    write_file_on_target,
)
from score.itf.plugins.core import Target
from test_properties import add_test_properties
from testing_utils import LogContainer, ScenarioResult

pytestmark = pytest.mark.parametrize("version", ["rust", "cpp"], scope="class")

# Slot indices to restore: 2**32 + 1 becomes 1 if cut to 32 bits.
RESTORED_SLOT_INDICES = [0, 1, 2, 3, 4, 2**32 + 1]

# File indices written by "prepared" in the explicit snapshot operations test, 0 is the current storage.
PREPARED_INDICES = {"full": [0, 1, 2, 3], "current_only": [0]}


@dataclass(frozen=True)
class OperationStep:
    """A call of the 'explicit_snapshot_operations' scenario, its result and the value of "slot" in memory after it."""

    name: str
    slot: str | None
    result: str | None = "ok"


# Steps by version. "before_open" and "drop" have no KVS.
SNAPSHOT_OPERATION_STEPS = {
    "cpp": [
        OperationStep("before_open", "none"),
        OperationStep("open", "0"),
        OperationStep("set", "10"),
        OperationStep("remove", "absent"),
        OperationStep("reset", "absent"),
        OperationStep("discard", "0"),
        OperationStep("set", "11"),
        OperationStep("restore_invalid", "11", "error"),
        OperationStep("snapshot_count", "11"),
        # Result and slot depend on "prepared", see RESTORE_OUTCOME.
        OperationStep("restore", None, None),
        OperationStep("set", "12"),
        OperationStep("flush", "12"),
        OperationStep("drop", "none"),
    ]
}
# eclipse-score/persistency#713: Rust has no discard call.
SNAPSHOT_OPERATION_STEPS["rust"] = [step for step in SNAPSHOT_OPERATION_STEPS["cpp"] if step.name != "discard"]

# Current storage files written before open, by state: "damaged" has "slot" = 0 and the hash of other content.
CURRENT_STORAGE_FILES: dict[str, dict[str, bytes]] = {
    "missing": {},
    "damaged": {
        "kvs_1_0.json": json.dumps({"t": "obj", "v": {"slot": {"t": "i32", "v": 0}}}).encode(),
        "kvs_1_0.hash": adler32(b'{"t":"obj","v":{}}').to_bytes(length=4, byteorder="big"),
    },
}

# Known defect, eclipse-score/persistency#436.
FLUSH_ROTATES_SNAPSHOTS = (
    "Flush creates and deletes snapshots by rotating the snapshot files (eclipse-score/persistency#436)"
)


def file_fingerprints(storage: str) -> dict[str, str]:
    """Fingerprint of each file in a logged "storage" value ("name=fingerprint,..."), by file name."""
    fingerprints = {}
    for entry in storage.split(","):
        name, fingerprint = entry.split("=")
        fingerprints[name] = fingerprint
    return fingerprints


def snapshot_fingerprints(storage: str) -> dict[str, str]:
    """Fingerprint of each snapshot file in a logged "storage" value: every file except the current storage."""
    # Files of the current storage, written by flush.
    current_storage = {"kvs_1_0.json", "kvs_1_0.hash"}
    files = file_fingerprints(storage)
    return {name: fingerprint for name, fingerprint in files.items() if name not in current_storage}


class MaxSnapshotsScenario(CommonScenario):
    """
    Common base implementation for snapshots tests.
    """

    @pytest.fixture(scope="class")
    def temp_dir(
        self,
        target: Target,
        version: str,
        snapshot_max_count: int,
    ) -> Generator[Path, None, None]:
        """
        Create temporary directory and remove it after test.
        """
        yield from temp_dir_common(target, self.__class__.__name__, version, str(snapshot_max_count))


@add_test_properties(
    partially_verifies=["comp_req__kvs__snapshot_create_api"],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
@pytest.mark.parametrize("snapshot_max_count", [0, 1, 3], scope="class")
class TestSnapshotCountFirstFlush(MaxSnapshotsScenario):
    """
    Verifies that a snapshot is only created after the first flush, and not before.

    Rust flush rotates the data into a snapshot, so the count rises with each flush. C++ flush creates no snapshot,
    snapshots are created explicitly, so the count stays 0.
    """

    @pytest.fixture(scope="class")
    def scenario_name(self) -> str:
        return "cit.snapshots.count"

    @pytest.fixture(scope="class")
    def test_config(self, temp_dir: Path, snapshot_max_count: int) -> dict[str, Any]:
        return {
            "kvs_parameters": {
                "instance_id": 1,
                "dir": str(temp_dir),
                "snapshot_max_count": snapshot_max_count,
            },
            "count": 1,
        }

    def test_ok(
        self,
        version: str,
        test_config: dict[str, Any],
        results: ScenarioResult,
        logs_info_level: LogContainer,
        snapshot_max_count: int,
    ):
        assert results.return_code == ResultCode.SUCCESS

        count = test_config["count"]
        logs = logs_info_level.get_logs("snapshot_count")
        assert len(logs) == count + 1
        for i in range(count):
            expected = min(i, snapshot_max_count) if version == "rust" else 0
            assert logs[i].snapshot_count == expected

        assert logs[-1].snapshot_count == (min(count, snapshot_max_count) if version == "rust" else 0)


@add_test_properties(
    partially_verifies=["comp_req__kvs__snapshot_create_api"],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
class TestSnapshotCountFull(TestSnapshotCountFirstFlush):
    """
    Checks that the snapshot count of Rust increases with each flush, up to the maximum allowed count.
    C++ count stays 0, see TestSnapshotCountFirstFlush.
    """

    @pytest.fixture(scope="class")
    def test_config(self, temp_dir: Path, snapshot_max_count: int) -> dict[str, Any]:
        return {
            "kvs_parameters": {
                "instance_id": 1,
                "dir": str(temp_dir),
                "snapshot_max_count": snapshot_max_count,
            },
            "count": snapshot_max_count + 1,
        }


@add_test_properties(
    partially_verifies=["comp_req__kvs__snapshot_max_num_cfg"],
    test_type="requirements-based",
    derivation_technique="boundary-values",
)
@pytest.mark.parametrize("snapshot_max_count", [0, 1, 3], scope="class")
class TestSnapshotMaxCount(MaxSnapshotsScenario):
    """Verifies that the KVS instance reports the configured maximum number of snapshots."""

    @pytest.fixture(scope="class")
    def scenario_name(self) -> str:
        return "cit.snapshots.max_count"

    @pytest.fixture(scope="class")
    def test_config(self, temp_dir: Path, snapshot_max_count: int) -> dict[str, Any]:
        return {
            "kvs_parameters": {
                "instance_id": 1,
                "dir": str(temp_dir),
                "snapshot_max_count": snapshot_max_count,
            }
        }

    def test_ok(
        self,
        results: ScenarioResult,
        logs_info_level: LogContainer,
        snapshot_max_count: int,
    ):
        assert results.return_code == ResultCode.SUCCESS
        assert logs_info_level.find_log("max_count", value=snapshot_max_count) is not None


@add_test_properties(
    partially_verifies=[
        "comp_req__kvs__snapshot_restore_api",
        "comp_req__kvs__snapshot_create_api",
        "comp_req__kvs__snapshot_overwrite",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
@pytest.mark.parametrize("snapshot_max_count", [3], scope="class")
class TestSnapshotRestorePrevious(MaxSnapshotsScenario):
    """Verifies restoring to a previous snapshot returns the expected value."""

    @pytest.fixture(scope="class")
    def scenario_name(self) -> str:
        return "cit.snapshots.restore"

    @pytest.fixture(scope="class")
    def test_config(self, temp_dir: Path, snapshot_max_count: int) -> dict[str, Any]:
        return {
            "kvs_parameters": {
                "instance_id": 1,
                "dir": str(temp_dir),
                "snapshot_max_count": snapshot_max_count,
            },
            "snapshot_id": 1,
            "count": 3,
        }

    def test_ok(
        self,
        results: ScenarioResult,
        logs_info_level: LogContainer,
    ):
        assert results.return_code == ResultCode.SUCCESS

        result_log = logs_info_level.find_log("result")
        assert result_log is not None
        assert result_log.result == "Ok(())"

        value_log = logs_info_level.find_log("value")
        assert value_log is not None
        assert value_log.value == 1


@add_test_properties(
    partially_verifies=["comp_req__kvs__snapshot_create_api"],
    test_type="fault-injection",
    derivation_technique="requirements-analysis",
)
class TestSnapshotRestoreCurrent(CommonScenario):
    """Checks that restoring the current snapshot ID fails with InvalidSnapshotId error."""

    @pytest.fixture(scope="class")
    def scenario_name(self) -> str:
        return "cit.snapshots.restore"

    @pytest.fixture(scope="class")
    def test_config(self, temp_dir: Path) -> dict[str, Any]:
        return {
            "kvs_parameters": {"instance_id": 1, "dir": str(temp_dir)},
            "snapshot_id": 0,
            "count": 3,
        }

    def test_error(
        self,
        results: ScenarioResult,
        logs_info_level: LogContainer,
        version: str,
    ):
        assert results.return_code == ResultCode.SUCCESS

        if version == "rust":
            assert "Restoring current KVS snapshot is not allowed" in results.stdout

        result_log = logs_info_level.find_log("result")
        assert result_log is not None
        assert result_log.result == "Err(InvalidSnapshotId)"


@add_test_properties(
    partially_verifies=[
        "comp_req__kvs__snapshot_create_api",
        "comp_req__kvs__snapshot_restore_api",
    ],
    test_type="fault-injection",
    derivation_technique="requirements-analysis",
)
class TestSnapshotRestoreNonexistent(CommonScenario):
    """Checks that restoring a non-existing snapshot fails with InvalidSnapshotId error."""

    @pytest.fixture(scope="class")
    def scenario_name(self) -> str:
        return "cit.snapshots.restore"

    @pytest.fixture(scope="class")
    def test_config(self, temp_dir: Path) -> dict[str, Any]:
        return {
            "kvs_parameters": {"instance_id": 1, "dir": str(temp_dir)},
            "snapshot_id": 2,
            "count": 1,
        }

    def test_error(self, results: ScenarioResult, logs_info_level: LogContainer, version: str):
        assert results.return_code == ResultCode.SUCCESS

        if version == "rust":
            assert "Unable to restore non-existing snapshot" in results.stdout

        result_log = logs_info_level.find_log("result")
        assert result_log is not None
        assert result_log.result == "Err(InvalidSnapshotId)"


@add_test_properties(
    partially_verifies=[
        "comp_req__kvs__snapshot_id_api",
        "comp_req__kvs__snapshot_slot_index_vali",
        "comp_req__kvs__snapshot_restore_api",
    ],
    test_type="interface-test",
    derivation_technique="boundary-values",
)
@pytest.mark.parametrize("snapshot_max_count", [0, 1, 3, 4], scope="class")
class TestSnapshotRestoreBySlotIndex(MaxSnapshotsScenario):
    """
    Verifies that snapshot restore selects a slot by its one-based index 1 to 3.
    It rejects index 0, an index above 3 and an index above snapshot_max_count.
    Every index has a valid snapshot file, so only the index can cause an error.
    snapshot_max_count 4 checks that the range stays 1 to 3 when the maximum is higher.
    Not covered: the missing create, remove and slot query APIs.
    """

    @pytest.fixture(scope="class")
    def scenario_name(self) -> str:
        return "cit.snapshots.restore_by_index"

    @pytest.fixture(scope="class")
    def test_config(self, target: Target, temp_dir: Path, snapshot_max_count: int) -> dict[str, Any]:
        """
        Write the current storage and one valid snapshot file per index, each with "slot" = its index.
        """
        for index in RESTORED_SLOT_INDICES:
            data = json.dumps({"t": "obj", "v": {"slot": {"t": "u64", "v": index}}}).encode()
            write_file_and_hash_on_target(target, temp_dir / f"kvs_1_{index}.json", data)
        return {
            "kvs_parameters": {
                "instance_id": 1,
                "dir": str(temp_dir),
                "kvs_load": "required",
                "snapshot_max_count": snapshot_max_count,
            },
            "snapshot_ids": RESTORED_SLOT_INDICES,
        }

    def test_index_in_range_restores_its_slot(
        self, results: ScenarioResult, logs_info_level: LogContainer, snapshot_max_count: int
    ):
        """
        Checks that each index from 1 to snapshot_max_count, at most 3, restores its own slot.

        Steps:
        1. Write a valid "kvs_1_<n>.json" and its hash file with "slot" = n, for n = 0 to 4 and 2**32 + 1.
        2. Open the KVS with load mode Required and the snapshot_max_count of the case.
        3. Restore each index n in turn.
        4. After each restore, log the error or the value of "slot".

        Expected result:
        - Index 1 to snapshot_max_count, at most 3: no error, and "slot" = index.
        """
        assert results.return_code == ResultCode.SUCCESS, results.stderr
        restored = {log.snapshot_id: log.restore for log in logs_info_level.get_logs("snapshot_id")}
        assert restored.keys() == set(RESTORED_SLOT_INDICES), f"precondition: every index restored once: {restored}"
        in_range = range(1, min(snapshot_max_count, 3) + 1)
        assert {i: restored[i] for i in in_range} == {i: f"Ok({i})" for i in in_range}

    def test_index_out_of_range_is_rejected(
        self,
        request: pytest.FixtureRequest,
        version: str,
        results: ScenarioResult,
        logs_info_level: LogContainer,
        snapshot_max_count: int,
    ):
        """
        Checks that restore returns an error for each index outside 1 to 3 or above snapshot_max_count.

        Steps:
        1. Run steps 1 to 4 of "test_index_in_range_restores_its_slot".

        Expected result:
        - Index 0, 4 and 2**32 + 1: an error.
        - Index above snapshot_max_count (2 and 3 with max 1, every index with max 0): an error.

        Known Rust defect (eclipse-score/persistency#416): Rust restores index 4 when snapshot_max_count is 4.
        The Rust case with snapshot_max_count 4 is strict xfail.
        """
        assert results.return_code == ResultCode.SUCCESS, results.stderr
        restored = {log.snapshot_id: log.restore for log in logs_info_level.get_logs("snapshot_id")}
        assert restored.keys() == set(RESTORED_SLOT_INDICES), f"precondition: every index restored once: {restored}"
        in_range = range(1, min(snapshot_max_count, 3) + 1)
        accepted = {i: r for i, r in restored.items() if i not in in_range and not r.startswith("Err(")}
        if (version, snapshot_max_count) == ("rust", 4):
            # Known Rust defect, eclipse-score/persistency#416.
            request.applymarker(
                pytest.mark.xfail(
                    strict=True,
                    raises=AssertionError,
                    reason="Rust accepts index 4 when snapshot_max_count is above 3 (eclipse-score/persistency#416)",
                )
            )
        assert accepted == {}, "index must be rejected"


@add_test_properties(
    partially_verifies=["comp_req__kvs__snapshot_create_api"],
    test_type="interface-test",
    derivation_technique="requirements-analysis",
)
class TestSnapshotPathsExist(CommonScenario):
    """Verifies that the KVS and hash filenames for an existing snapshot is generated correctly."""

    @pytest.fixture(scope="class")
    def scenario_name(self) -> str:
        return "cit.snapshots.paths"

    @pytest.fixture(scope="class")
    def test_config(self, temp_dir: Path) -> dict[str, Any]:
        return {
            "kvs_parameters": {"instance_id": 1, "dir": str(temp_dir)},
            "snapshot_id": 1,
            "count": 3,
        }

    def test_ok(
        self,
        target: Target,
        temp_dir: Path,
        results: ScenarioResult,
        logs_info_level: LogContainer,
    ):
        assert results.return_code == ResultCode.SUCCESS

        paths_log = logs_info_level.find_log("kvs_path")
        assert paths_log is not None
        assert paths_log.kvs_path == f"{temp_dir}/kvs_1_1.json"
        assert path_exists(target, Path(paths_log.kvs_path))
        assert paths_log.hash_path == f"{temp_dir}/kvs_1_1.hash"
        assert path_exists(target, Path(paths_log.hash_path))


@add_test_properties(
    partially_verifies=["comp_req__kvs__snapshot_create_api"],
    test_type="fault-injection",
    derivation_technique="requirements-analysis",
)
class TestSnapshotPathsNonexistent(CommonScenario):
    """Checks that requesting the KVS and hash filenames for a non-existing snapshot returns FileNotFound error."""

    @pytest.fixture(scope="class")
    def scenario_name(self) -> str:
        return "cit.snapshots.paths"

    @pytest.fixture(scope="class")
    def test_config(self, temp_dir: Path) -> dict[str, Any]:
        return {
            "kvs_parameters": {"instance_id": 1, "dir": str(temp_dir)},
            "snapshot_id": 2,
            "count": 1,
        }

    def test_error(
        self,
        target: Target,
        temp_dir: Path,
        results: ScenarioResult,
        logs_info_level: LogContainer,
    ):
        assert results.return_code == ResultCode.SUCCESS

        paths_log = logs_info_level.find_log("kvs_path")
        assert paths_log is not None
        assert paths_log.kvs_path == f"{temp_dir}/kvs_1_2.json"
        assert not path_exists(target, Path(paths_log.kvs_path))
        assert paths_log.hash_path == f"{temp_dir}/kvs_1_2.hash"
        assert not path_exists(target, Path(paths_log.hash_path))


@add_test_properties(
    partially_verifies=["comp_req__kvs__explicit_snapshot_operations", "comp_req__kvs__snapshot_restore_api"],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
@pytest.mark.parametrize("prepared", list(PREPARED_INDICES), scope="class")
class TestExplicitSnapshotOperations(CommonScenario):
    """
    Verifies that only a snapshot call creates, restores or deletes a snapshot.
    Storage with full or empty snapshot slots goes through data calls, a snapshot count and two restores.
    Partial: there is no API to create or delete a snapshot, so only restore is called explicitly.
    """

    @pytest.fixture(scope="class")
    def temp_dir(self, target: Target, version: str, prepared: str) -> Generator[Path, None, None]:
        yield from temp_dir_common(target, self.__class__.__name__, version, prepared)

    @pytest.fixture(scope="class")
    def scenario_name(self) -> str:
        return "cit.persistency.explicit_snapshot_operations"

    @pytest.fixture(scope="class")
    def test_config(self, target: Target, temp_dir: Path, prepared: str) -> dict[str, Any]:
        """
        Write the storage files of "prepared", each with "slot" = its index.
        """
        for index in PREPARED_INDICES[prepared]:
            data = json.dumps({"t": "obj", "v": {"slot": {"t": "i32", "v": index}}}).encode()
            write_file_and_hash_on_target(target, temp_dir / f"kvs_1_{index}.json", data)
        return {
            "kvs_parameters": {
                "instance_id": 1,
                "dir": str(temp_dir),
                "kvs_load": "required",
                "snapshot_max_count": 3,
            }
        }

    def test_snapshot_files_change_only_at_flush(
        self, version: str, prepared: str, results: ScenarioResult, logs_info_level: LogContainer
    ):
        """
        Checks that no call except flush adds, changes or removes a snapshot file.

        Steps:
        1. Write "kvs_1_0.json" and its hash file with "slot" = 0, with "full" also snapshots 1 to 3.
        2. Log the fingerprint of every file in the folder.
        3. Open the KVS with load mode Required and snapshot_max_count 3.
        4. Set, remove, reset, discard (C++ only), set, restore 4, count, restore 1, set, flush, drop.
        5. After each call, log the fingerprint of every file in the folder.

        Expected result:
        - The program ends without an error and logs the calls in this order.
        - Before open, the snapshot files are the ones written in step 1.
        - After each call except flush, the snapshot files are the same as before the call.
        """
        assert results.return_code == ResultCode.SUCCESS, results.stderr
        logs = logs_info_level.get_logs("step")
        assert [log.step for log in logs] == [step.name for step in SNAPSHOT_OPERATION_STEPS[version]]
        snapshot_indices = PREPARED_INDICES[prepared][1:]
        written = {f"kvs_1_{i}.json" for i in snapshot_indices} | {f"kvs_1_{i}.hash" for i in snapshot_indices}
        assert snapshot_fingerprints(logs[0].storage).keys() == written
        # Calls after which the snapshot files differ from those before the call.
        changed_by = []
        for before, after in pairwise(logs):
            if snapshot_fingerprints(after.storage) != snapshot_fingerprints(before.storage):
                changed_by.append(after.step)
        assert [step for step in changed_by if step != "flush"] == []

    def test_flush_changes_no_snapshot_file(
        self, version: str, request: pytest.FixtureRequest, results: ScenarioResult, logs_info_level: LogContainer
    ):
        """
        Checks that flush writes the current storage but adds, changes or removes no snapshot file.

        Steps:
        1. Run steps 1 to 5 of "test_snapshot_files_change_only_at_flush".

        Expected result:
        - Flush writes "kvs_1_0.json".
        - The snapshot files after flush are the same as before.

        Known defect (eclipse-score/persistency#436): the Rust implementation rotates the snapshot files on flush.
        Rust is strict xfail; C++ does not rotate and must pass.
        """
        assert results.return_code == ResultCode.SUCCESS, results.stderr
        logs = logs_info_level.get_logs("step")
        flush = [log.step for log in logs].index("flush")
        before, after = logs[flush - 1], logs[flush]
        current_before = file_fingerprints(before.storage)["kvs_1_0.json"]
        current_after = file_fingerprints(after.storage)["kvs_1_0.json"]
        assert current_before != current_after, "precondition: flush wrote the storage"
        snapshots_before = snapshot_fingerprints(before.storage)
        snapshots_after = snapshot_fingerprints(after.storage)
        if version == "rust":
            request.applymarker(pytest.mark.xfail(strict=True, raises=AssertionError, reason=FLUSH_ROTATES_SNAPSHOTS))
        assert snapshots_after == snapshots_before, "flush changed the snapshot files"

    def test_other_calls_load_no_snapshot(self, version: str, results: ScenarioResult, logs_info_level: LogContainer):
        """
        Checks that no call except restore of a used slot loads a snapshot into memory.

        Steps:
        1. Run steps 1 to 5 of "test_snapshot_files_change_only_at_flush".
        2. After each call, log its result and the value of "slot" in memory.

        Expected result:
        - Open and discard load "slot" = 0 from the current storage.
        - Remove and reset leave no "slot".
        - Only restore of snapshot 4 returns an error.
        """
        assert results.return_code == ResultCode.SUCCESS, results.stderr
        logs = [log for log in logs_info_level.get_logs("step") if log.step != "restore"]
        steps = [step for step in SNAPSHOT_OPERATION_STEPS[version] if step.name != "restore"]
        assert [(log.step, log.result, log.slot) for log in logs] == [(s.name, s.result, s.slot) for s in steps]

    def test_restore_loads_the_selected_snapshot(
        self, prepared: str, results: ScenarioResult, logs_info_level: LogContainer
    ):
        """
        Checks that restore of snapshot 1 loads it, or returns an error when slot 1 is free.

        Steps:
        1. Run steps 1 to 5 of "test_snapshot_files_change_only_at_flush".
        2. After restore of snapshot 1, log its result and the value of "slot" in memory.

        Expected result:
        - "full": restore succeeds and "slot" = 1.
        - "current_only": restore returns an error and "slot" stays 11.
        """
        restore_outcome = {"full": ("ok", "1"), "current_only": ("error", "11")}
        assert results.return_code == ResultCode.SUCCESS, results.stderr
        log = logs_info_level.find_log("step", value="restore")
        assert log is not None, "precondition: restore was called"
        assert (log.result, log.slot) == restore_outcome[prepared]


@add_test_properties(
    partially_verifies=["comp_req__kvs__explicit_snapshot_operations", "comp_req__kvs__open_need_kvs_behavior"],
    test_type="fault-injection",
    derivation_technique="equivalence-classes",
)
@pytest.mark.parametrize(
    ("current", "kvs_load", "return_code"),
    [
        ("missing", "optional", ResultCode.SUCCESS),
        ("missing", "required", ResultCode.PANIC),
        ("missing", "ignored", ResultCode.SUCCESS),
        ("damaged", "required", ResultCode.PANIC),
        ("damaged", "optional", ResultCode.PANIC),
        ("damaged", "ignored", ResultCode.SUCCESS),
    ],
    scope="class",
)
class TestOpenLoadsNoSnapshot(CommonScenario):
    """
    Verifies that open never loads a snapshot in place of missing or damaged current storage.
    Snapshots 1 to 3 are valid, and the current storage is missing or fails the integrity check.
    Each load mode is used with missing and with damaged current storage.
    The open opens an empty KVS or reports an error, as the load mode requires.
    """

    @pytest.fixture(scope="class")
    def temp_dir(self, target: Target, version: str, current: str, kvs_load: str) -> Generator[Path, None, None]:
        yield from temp_dir_common(target, self.__class__.__name__, version, current, kvs_load)

    @pytest.fixture(scope="class")
    def scenario_name(self) -> str:
        return "cit.persistency.stored_values"

    @pytest.fixture(scope="class")
    def test_config(self, target: Target, temp_dir: Path, current: str, kvs_load: str) -> dict[str, Any]:
        """
        Write snapshots 1 to 3, each with "slot" = its index, and the current storage files of "current".
        """
        for index in [1, 2, 3]:
            data = json.dumps({"t": "obj", "v": {"slot": {"t": "i32", "v": index}}}).encode()
            write_file_and_hash_on_target(target, temp_dir / f"kvs_1_{index}.json", data)
        for name, content in CURRENT_STORAGE_FILES[current].items():
            write_file_on_target(target, temp_dir / name, content)
        return {
            "kvs_parameters": {
                "instance_id": 1,
                "dir": str(temp_dir),
                "kvs_load": kvs_load,
                "snapshot_max_count": 3,
            }
        }

    def test_open_loads_no_snapshot(self, results: ScenarioResult, logs_info_level: LogContainer, return_code: int):
        """
        Checks that the open follows the load mode and loads no key from a snapshot.

        Steps:
        1. Write snapshots 1 to 3, each with "slot" = its index.
        2. "damaged": write "kvs_1_0.json" with "slot" = 0 and a hash file that does not match it.
        3. Open the KVS with the load mode of the case and log every key with its value.

        Expected result:
        - Required, and Optional with "damaged": the program stops with "Failed to create KVS instance".
        - Optional with "missing", and Ignored: the program ends without an error.
        - No key is logged.
        """
        assert results.return_code == return_code, results.stderr
        open_failed = "Failed to create KVS instance" in results.stderr
        expect_failure = return_code == ResultCode.PANIC
        assert open_failed == expect_failure, results.stderr
        assert {log.key: log.value for log in logs_info_level.get_logs("key")} == {}
