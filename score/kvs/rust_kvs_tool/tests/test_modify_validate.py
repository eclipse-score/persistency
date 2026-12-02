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

"""
Tests that `kvs_tool` shows and modifies valid storage files and rejects invalid ones.
"""

import json
from dataclasses import dataclass
from pathlib import Path
from zlib import adler32

import pytest
from attribute_plugin import add_test_properties  # type: ignore[import-untyped]
from helpers import execute, read_file, text, write_file


def hash_of(content: bytes) -> bytes:
    """
    Hash file content of a storage file: Adler-32 checksum, 4 bytes big-endian.
    """
    return adler32(content).to_bytes(length=4, byteorder="big")


# Storage files of KVS instance 0, the instance that the tool opens.
DATA_FILE = "kvs_0_0.json"
HASH_FILE = "kvs_0_0.hash"
DEFAULTS_FILE = "kvs_0_default.json"
DEFAULTS_HASH_FILE = "kvs_0_default.hash"

# Valid data file with two string values.
STORED_DATA = json.dumps(
    {"t": "obj", "v": {"kept": {"t": "str", "v": "a"}, "changed": {"t": "str", "v": "b"}}}
).encode()
# Hash file of STORED_DATA.
STORED_HASH = hash_of(STORED_DATA)
# Data file with one value changed after its hash file was written.
MODIFIED_DATA = STORED_DATA.replace(b'"a"', b'"x"')
# Valid default-values file.
DEFAULTS_DATA = json.dumps({"t": "obj", "v": {"default": {"t": "str", "v": "d"}}}).encode()
# Hash file of DEFAULTS_DATA.
DEFAULTS_HASH = hash_of(DEFAULTS_DATA)
# Malformed JSON: the valid data file without its last byte.
MALFORMED_DATA = STORED_DATA[:-1]
# Valid JSON with a value that is not a valid KVS value: 300 is out of the i8 range.
INVALID_VALUE_DATA = json.dumps({"t": "obj", "v": {"k": {"t": "i8", "v": 300}}}).encode()


@dataclass(frozen=True)
class ModifyCase:
    """
    Modify operation of the tool and the key-value pairs that the data file holds after it.
    """

    operation: str
    expected_values: dict[str, str]


MODIFY_CASES = {
    "setkey_new": ModifyCase("setkey -k added -p c", {"kept": "a", "changed": "b", "added": "c"}),
    "setkey_existing": ModifyCase("setkey -k changed -p c", {"kept": "a", "changed": "c"}),
    "removekey": ModifyCase("removekey -k changed", {"kept": "a"}),
    "reset": ModifyCase("reset", {}),
}


@dataclass(frozen=True)
class InvalidState:
    """
    Storage files that fail validation, the error code that the tool reports, and known-defect marks.
    """

    files: dict[str, bytes]
    error: str
    marks: tuple[pytest.MarkDecorator, ...] = ()


INVALID_STATES = {
    "data_modified": InvalidState({DATA_FILE: MODIFIED_DATA, HASH_FILE: STORED_HASH}, "ValidationFailed"),
    "hash_wrong": InvalidState(
        {DATA_FILE: STORED_DATA, HASH_FILE: bytes(b ^ 0xFF for b in STORED_HASH)}, "ValidationFailed"
    ),
    "hash_truncated": InvalidState({DATA_FILE: STORED_DATA, HASH_FILE: STORED_HASH[:2]}, "ValidationFailed"),
    "json_malformed": InvalidState({DATA_FILE: MALFORMED_DATA, HASH_FILE: hash_of(MALFORMED_DATA)}, "JsonParserError"),
    "value_invalid": InvalidState(
        {DATA_FILE: INVALID_VALUE_DATA, HASH_FILE: hash_of(INVALID_VALUE_DATA)}, "InvalidValueType"
    ),
    "hash_missing": InvalidState(
        {DATA_FILE: STORED_DATA},
        "KvsHashFileReadError",
        marks=(
            pytest.mark.xfail(
                strict=True,
                reason="The tool opens a data file without its hash file as empty storage "
                "(eclipse-score/persistency#729)",
            ),
        ),
    ),
    "defaults_modified": InvalidState(
        {
            DATA_FILE: STORED_DATA,
            HASH_FILE: STORED_HASH,
            DEFAULTS_FILE: DEFAULTS_DATA.replace(b'"d"', b'"x"'),
            DEFAULTS_HASH_FILE: DEFAULTS_HASH,
        },
        "ValidationFailed",
    ),
}


@add_test_properties(
    partially_verifies=["comp_req__kvs__storage_tool"],
    test_type="requirements-based",
    derivation_technique="equivalence-classes",
)
@pytest.mark.parametrize("case", [pytest.param(case, id=name) for name, case in MODIFY_CASES.items()])
def test_modify(target, deployed_package: Path, data_dir: Path, case: ModifyCase):
    """
    The tool applies a change to valid storage files.

    Steps:
    1. Write valid storage files with the keys "kept" and "changed".
    2. Run the tool with the modify operation.
    3. Read the data file and the hash file.

    Expected result:
    - The data file payload holds the stored keys with the change applied.
    - The hash file holds the Adler-32 checksum of the data file.
    """
    write_file(target, data_dir / DATA_FILE, STORED_DATA)
    write_file(target, data_dir / HASH_FILE, STORED_HASH)

    execute(target, f"exec {deployed_package}/kvs_tool -d {data_dir} -o {case.operation}")

    data = read_file(target, data_dir / DATA_FILE)
    assert json.loads(data)["v"] == {k: {"t": "str", "v": v} for k, v in case.expected_values.items()}
    assert read_file(target, data_dir / HASH_FILE) == hash_of(data)


@add_test_properties(
    partially_verifies=["comp_req__kvs__storage_tool"],
    test_type="requirements-based",
    derivation_technique="equivalence-classes",
)
def test_view_defaults(target, deployed_package: Path, data_dir: Path):
    """
    The tool shows a value from the default-values file.

    Steps:
    1. Write a valid default-values file with the key "default".
    2. Read the key with `getkey`.

    Expected result:
    - `getkey` shows the default value of the key.
    """
    write_file(target, data_dir / DEFAULTS_FILE, DEFAULTS_DATA)
    write_file(target, data_dir / DEFAULTS_HASH_FILE, DEFAULTS_HASH)

    out = execute(target, f"exec {deployed_package}/kvs_tool -d {data_dir} -o getkey -k default")

    assert 'Default Value: String("d")' in out


@add_test_properties(
    partially_verifies=["comp_req__kvs__storage_tool"],
    test_type="fault-injection",
    derivation_technique="error-guessing",
)
@pytest.mark.parametrize(
    "state", [pytest.param(state, id=name, marks=state.marks) for name, state in INVALID_STATES.items()]
)
@pytest.mark.parametrize("operation", ["listkeys", "setkey -k added -p c"], ids=["view", "modify"])
def test_validate(target, deployed_package: Path, data_dir: Path, operation: str, state: InvalidState):
    """
    The tool reports storage files that fail validation and does not change them.

    Steps:
    1. Write storage files in a state that fails validation.
    2. Run the tool with a view or a modify operation.
    3. Compare the storage files with their content before the run.

    Expected result:
    - The tool exits with an error and prints the error code.
    - The storage files are unchanged.
    """
    for name, content in state.files.items():
        write_file(target, data_dir / name, content)
    files_before = execute(target, f"cd {data_dir} && cksum *")

    exit_code, output = target.execute(f"exec {deployed_package}/kvs_tool -d {data_dir} -o {operation} 2>&1")

    assert exit_code != 0, text(output)
    assert f"Error: {state.error}" in text(output)
    assert execute(target, f"cd {data_dir} && cksum *") == files_before
