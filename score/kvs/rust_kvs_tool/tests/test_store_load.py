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
Bi-directional load/store tests.
- `test_store` - create data using `createtestdata`, check if it's readable by both C++ and Rust implementations.
- `test_load` - create data using C++ and Rust implementations, check if it's readable by KVS tool.
"""

from itertools import takewhile
from pathlib import Path

import pytest
from attribute_plugin import add_test_properties  # type: ignore[import-untyped]
from helpers import execute

# Values written by the `load` scenario of the test utilities, as `getkey` prints them.
LOADED_VALUES = {
    "i8": "I8(-123)",
    "u8": "U8(123)",
    "i16": "I16(-12345)",
    "u16": "U16(12345)",
    "f32": "F32(12.5)",
    "i32": "I32(-123)",
    "u32": "U32(123)",
    "i64": "I64(-12345)",
    "u64": "U64(12345)",
    "f64": "F64(12345.6)",
    "bool": "Boolean(true)",
    "string": 'String("string-value")',
    "null": "Null",
    "array": 'Array([I64(555), String("string-in-array")])',
    "object": 'Object({"f64-in-object": F64(123.456)})',
    "i8-min": "I8(-128)",
    "i8-max": "I8(127)",
    "u8-max": "U8(255)",
    "i16-min": "I16(-32768)",
    "i16-max": "I16(32767)",
    "u16-max": "U16(65535)",
    "i32-min": "I32(-2147483648)",
    "i32-max": "I32(2147483647)",
    "u32-max": "U32(4294967295)",
    "i64-min": "I64(-9223372036854775808)",
    "i64-max": "I64(9223372036854775807)",
    "u64-max": "U64(18446744073709551615)",
    "f32-min": "F32(-3.4028235e38)",
    "f32-max": "F32(3.4028235e38)",
    "f64-min": "F64(-1.7976931348623157e308)",
    "f64-max": "F64(1.7976931348623157e308)",
}


@add_test_properties(
    partially_verifies=["comp_req__kvs__storage_tool"],
    test_type="interface-test",
    derivation_technique="requirements-analysis",
)
@pytest.mark.parametrize("impl", ["cpp", "rust"])
def test_store(target, deployed_package: Path, impl: str, data_dir: Path):
    """
    The C++ and the Rust KVS load storage files that the tool writes.

    Steps:
    1. Write storage files with `createtestdata`.
    2. Load them with the C++ or the Rust KVS and check each value.

    Expected result:
    - The KVS loads every value that the tool wrote.
    """
    execute(target, f"exec {deployed_package}/kvs_tool -o createtestdata -d {data_dir}")

    out = execute(target, f"exec {deployed_package}/{impl}_test_utility store {data_dir}")
    assert "PASSED" in out


@add_test_properties(
    partially_verifies=["comp_req__kvs__storage_tool"],
    test_type="requirements-based",
    derivation_technique="equivalence-classes",
)
@pytest.mark.parametrize("impl", ["cpp", "rust"])
def test_load(target, deployed_package: Path, impl: str, data_dir: Path):
    """
    The tool shows the content of storage files that the C++ and the Rust KVS write.

    Steps:
    1. Write storage files with the C++ or the Rust KVS.
    2. Read each key with `getkey`.
    3. List the keys with `listkeys`.

    Expected result:
    - `getkey` shows the stored value of each key.
    - `listkeys` shows exactly the stored keys.
    """
    execute(target, f"exec {deployed_package}/{impl}_test_utility load {data_dir}")

    for key, value in LOADED_VALUES.items():
        out = execute(target, f"exec {deployed_package}/kvs_tool -d {data_dir} -o getkey -k {key}")
        assert f"Key '{key}' exists!" in out
        assert f"Key Value: {value}" in out

    lines = execute(target, f"exec {deployed_package}/kvs_tool -d {data_dir} -o listkeys").splitlines()
    # The keys are the lines after the "List Keys" title, up to the closing line of dashes.
    keys = takewhile(lambda line: not line.startswith("-"), lines[lines.index("List Keys") + 1 :])
    assert sorted(keys) == sorted(LOADED_VALUES)
