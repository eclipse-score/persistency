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

#ifndef SCORE_KVS_INTERNAL_KVS_CONFIG_TYPES_H
#define SCORE_KVS_INTERNAL_KVS_CONFIG_TYPES_H

#include <cstdint>
#include <string_view>

// Constants for deployment-time configuration by file.

namespace score::kvs
{

/// @brief Name of the environment variable naming the configuration directory or file.
inline constexpr std::string_view kKvsConfigPathEnvVar{"KVS_CONFIG_PATH"};

/// @brief File name of the configuration-by-file document.
///
/// Used standalone, or appended to a directory named by kKvsConfigPathEnvVar or to the fallback directory `etc` in the
/// current working directory.
inline constexpr std::string_view kKvsConfigFileName{"kvs_config.json"};

/// Supported value of the top-level "format_version" key in the configuration file.
inline constexpr std::int64_t kConfigFormatVersion{1};

/// @name Keys of the configuration-by-file document
/// @{
inline constexpr std::string_view kConfigKeyFormatVersion{"format_version"};
inline constexpr std::string_view kConfigKeyInstanceList{"key_value_storage_list"};
inline constexpr std::string_view kConfigKeyInstanceId{"instance_id"};
inline constexpr std::string_view kConfigKeyWorkingDir{"working_dir"};
inline constexpr std::string_view kConfigKeyDefaultStorageDir{"default_storage_dir"};
inline constexpr std::string_view kConfigKeyDefaultLoadPolicy{"default_load_policy"};
inline constexpr std::string_view kConfigKeyCurrentLoadPolicy{"current_load_policy"};
inline constexpr std::string_view kConfigKeySnapshotCountLimit{"snapshot_count_limit"};
inline constexpr std::string_view kConfigKeyStorageQuota{"storage_quota"};
/// @}

}  // namespace score::kvs

#endif  // SCORE_KVS_INTERNAL_KVS_CONFIG_TYPES_H
