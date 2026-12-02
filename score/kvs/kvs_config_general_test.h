/********************************************************************************
 * Copyright (c) 2026 Contributors to the Eclipse Foundation
 *
 * See the NOTICE file(s) distributed with this work for additional
 * information regarding copyright ownership.
 *
 * This program and the accompanying materials are made available under the
 * terms of the Apache License Version 2.0 which is available at
 * https://www.apache.org/licenses/LICENSE-2.0
 *
 * SPDX-License-Identifier: Apache-2.0
 ********************************************************************************/

#ifndef SCORE_KVS_KVS_CONFIG_GENERAL_TEST_H
#define SCORE_KVS_KVS_CONFIG_GENERAL_TEST_H

// Shared fixture for the configuration-by-file tests (kvs_config_parser_test.cpp and kvs_config_test.cpp).
// Every test runs in a fresh scratch directory below TEST_TMPDIR (or the working directory when it is unset, so the
// tests also run on targets with a read-only /tmp). KVS_CONFIG_PATH is cleared before each test and restored
// afterwards, so tests neither observe nor leak the caller's environment.

#include "score/kvs/error.h"
#include "score/kvs/internal/kvs_config_types.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

/// @brief Instance ID used by the configuration tests unless a test needs several instances.
constexpr std::size_t kTestInstanceId{7U};

/// @brief Wraps a `key_value_storage_list` payload into a complete, valid-format configuration document.
std::string Doc(const std::string& list);

/// @brief Same as `Doc()` for a single entry of instance `kTestInstanceId`.
/// @param fields Remaining members of the entry, e.g. `"working_dir": "./x"`.
std::string TestInstanceDoc(const std::string& fields = "");

/// @brief Returns the error code of a failed result; the result must hold an error.
template <typename TResult>
score::kvs::ErrorCode CodeOf(const TResult& result)
{
    return static_cast<score::kvs::ErrorCode>(*result.error());
}

class KvsConfigTest : public ::testing::Test
{
  protected:
    void SetUp() override;
    void TearDown() override;

    /// @brief Points KVS_CONFIG_PATH at `value` (a directory, a file, or empty).
    void SetConfigEnv(const std::string& value) const;

    /// @brief Creates (if needed) and returns the path of a subdirectory of the scratch directory.
    std::string SubDir(const std::string& name) const;

    /// @brief Writes `content` to `<scratch>/<relative>`, creating parent directories, and returns the path.
    std::string WriteFile(const std::string& relative, const std::string& content) const;

    /// @brief Writes a configuration document to `<scratch>/<relative>` and returns its path.
    std::string WriteConfig(const std::string& content, const std::string& relative = "etc/cfg.json") const;

    /// @brief Returns the path of `<scratch>/<relative>` without creating it.
    std::string PathOf(const std::string& relative) const;

    /// @brief Sorted names of the entries directly inside `dir` (empty if it does not exist).
    static std::vector<std::string> ListDir(const std::string& dir);

    /// @brief Returns whether `path` exists.
    static bool Exists(const std::string& path);

  private:
    std::string base_dir_;
    bool had_previous_env_{false};
    std::string previous_env_;
};

#endif  // SCORE_KVS_KVS_CONFIG_GENERAL_TEST_H
