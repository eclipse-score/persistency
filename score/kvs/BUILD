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

load("@rules_cc//cc:defs.bzl", "cc_library", "cc_test")
load("@score_docs_as_code//:docs.bzl", "docs_bundle")

docs_bundle(
    name = "kvs_docs",
    code_targets = [
        ":kvs",
        "//score/kvs/rust_kvs:rust_kvs",
    ],
    primary_need_id = "comp__persistency_kvs",
    source_dir = "docs",
    visibility = ["//visibility:public"],
)

cc_library(
    name = "kvs",
    srcs = [
        "error.cpp",
        "internal/kvs_config_parser_impl.cpp",
        "internal/kvs_config_parser_impl.h",
        "internal/kvs_constants.h",
        "internal/kvs_helper.cpp",
        "internal/kvs_helper.h",
        "internal/kvs_instance_registry.cpp",
        "internal/kvs_instance_registry.h",
        "internal/logger.h",
        "kvs.cpp",
        "kvs_builder.cpp",
        "kvs_value.cpp",
    ],
    hdrs = [
        "error.h",
        # Included by kvs_builder.h for the injectable configuration-by-file parser.
        "internal/kvs_config_parser.h",
        "internal/kvs_config_types.h",
        "kvs.h",
        "kvs_builder.h",
        "kvs_types.h",
        "kvs_value.h",
        "deprecated_namespace.h",
        # Deprecated forwarders to the headers above.
        # They are kept for existing includes and warn when included.
        "error.hpp",
        "kvs.hpp",
        "kvsbuilder.hpp",
        "kvsvalue.hpp",
    ],
    visibility = [
        "//visibility:public",
    ],
    deps = [
        "@score_baselibs//score/filesystem",
        "@score_baselibs//score/json",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/mw/log",
        "@score_baselibs//score/os:errno",
        "@score_baselibs//score/os:fcntl",
        "@score_baselibs//score/os:stat",
        "@score_baselibs//score/os:stdio",
        "@score_baselibs//score/os:stdlib",
        "@score_baselibs//score/os:unistd",
        "@score_baselibs//score/result",
    ],
)

alias(
    name = "kvs_cpp",
    actual = "//score/kvs",
    deprecation = "//score/kvs:kvs_cpp has moved to //score/kvs " +
                  "Update your dependency to the //score/kvs label.",
    visibility = ["//visibility:public"],
)

cc_test(
    name = "unit_tests",
    size = "small",
    srcs = [
        "kvs_builder_test.cpp",
        "kvs_config_general_test.cpp",
        "kvs_config_general_test.h",
        "kvs_config_parser_test.cpp",
        "kvs_config_test.cpp",
        "kvs_deprecated_api_test.cpp",
        "kvs_error_test.cpp",
        "kvs_general_test.cpp",
        "kvs_general_test.h",
        "kvs_helper_test.cpp",
        "kvs_test.cpp",
        "kvs_value_test.cpp",
    ],
    visibility = ["//:__pkg__"],
    deps = [
        ":kvs",
        "@googletest//:gtest_main",
        "@score_baselibs//score/filesystem",
        "@score_baselibs//score/json:mock",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/mw/log:backend_stub_testutil",
        "@score_baselibs//score/os:object_seam",
        "@score_baselibs//score/os:stat",
        "@score_baselibs//score/os/mocklib:fcntl_mock",
        "@score_baselibs//score/os/mocklib:stat_mock",
        "@score_baselibs//score/quality/compiler_warnings",
        "@score_baselibs//score/result",
    ],
)
