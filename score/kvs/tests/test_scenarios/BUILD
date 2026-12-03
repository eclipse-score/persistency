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
load("@rules_cc//cc:cc_binary.bzl", "cc_binary")

cc_binary(
    name = "test_scenarios",
    testonly = True,
    srcs = glob([
        "**/*.cpp",
        "**/*.h",
    ]),
    copts = [
        "-g",
    ],
    includes = ["."],
    visibility = [
        "//score/kvs/rust_kvs/tests:__pkg__",
        "//score/kvs/tests:__pkg__",
        # Visibility to deprecation alias.
        "//score/kvs/tests/test_scenarios/cpp:__pkg__",
    ],
    deps = [
        "//score/kvs",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/mw/log:backend_stub_testutil",
        "@score_test_scenarios//score/test_scenarios_cpp",
    ],
)
