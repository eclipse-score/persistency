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

load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_test")

# Host tool generating KVS default storage files (kvs_<instance_id>_default.json/.hash) and storage files
# (kvs_<instance_id>_0.json/.hash), see README.md.
cc_binary(
    name = "kvs_tool",
    srcs = [
        "kvs_tool.cpp",
        "kvs_tool.h",
        "main.cpp",
    ],
    visibility = ["//visibility:public"],
    deps = [
        "//score/kvs",
        "@score_baselibs//score/filesystem",
        "@score_baselibs//score/os:stdio",
        "@score_baselibs//score/os:stdlib",
    ],
)

cc_test(
    name = "unit_tests",
    size = "small",
    srcs = [
        "kvs_tool.cpp",
        "kvs_tool.h",
        "kvs_tool_test.cpp",
    ],
    tags = ["unit"],
    visibility = ["//:__pkg__"],
    deps = [
        "//score/kvs",
        "@googletest//:gtest",
        "@googletest//:gtest_main",
        "@score_baselibs//score/filesystem",
        "@score_baselibs//score/os:stdio",
        "@score_baselibs//score/os:stdlib",
    ],
)
