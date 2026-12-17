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

load("@rules_rust//rust:defs.bzl", "rust_binary", "rust_test")

rust_binary(
    name = "kvs_rust_example",
    srcs = ["main.rs"],
    edition = "2021",
    deps = ["@score_persistency//score/kvs/rust_kvs"],
)

rust_test(
    name = "kvs_rust_smoke_test",
    size = "small",
    crate = ":kvs_rust_example",
)
