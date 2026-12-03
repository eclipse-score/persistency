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
load("@rules_rust//rust:defs.bzl", "rust_binary")

rust_binary(
    name = "test_scenarios",
    srcs = glob(["**/*.rs"]),
    crate_features = ["score_log_bridge"],
    visibility = [
        "//score/kvs/rust_kvs/tests:__pkg__",
        "//score/kvs/tests:__pkg__",
        # Visibility to deprecation alias.
        "//score/kvs/tests/test_scenarios/rust:__pkg__",
    ],
    deps =
        [
            "//score/kvs/rust_kvs",
            "@score_crates//:serde",
            "@score_crates//:serde_json",
            "@score_crates//:tinyjson",
            "@score_crates//:tracing",
            "@score_crates//:tracing_subscriber",
            "@score_logging//score/mw/log/rust/score_log_bridge",
            "@score_test_scenarios//score/test_scenarios_rust",
        ],
)
