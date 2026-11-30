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

#ifndef SCORE_KVS_INTERNAL_KVS_CONFIG_PARSER_IMPL_H
#define SCORE_KVS_INTERNAL_KVS_CONFIG_PARSER_IMPL_H

#include "score/filesystem/filesystem.h"
#include "score/json/json_parser.h"
#include "score/kvs/error.h"
#include "score/kvs/internal/kvs_config_parser.h"
#include <score/optional.hpp>
#include <string>
#include <string_view>
#include <vector>

// Production implementation of deployment-time configuration-by-file discovery and parsing.
// It has no dependency on the Kvs class: KvsBuilder::Build() passes its open parameters to ParseConfigs(), which
// applies the matching entry in place. Discovery and parsing are private steps of ParseConfigs().

namespace score::kvs
{

/// @brief Discovers, parses and validates the configuration-by-file document.
class KvsConfigParserImpl final : public KvsConfigParser
{
  public:
    KvsConfigParserImpl() noexcept;
    ~KvsConfigParserImpl() noexcept override = default;

    KvsConfigParserImpl(const KvsConfigParserImpl&) = delete;
    KvsConfigParserImpl& operator=(const KvsConfigParserImpl&) = delete;
    KvsConfigParserImpl(KvsConfigParserImpl&&) = delete;
    KvsConfigParserImpl& operator=(KvsConfigParserImpl&&) = delete;

    score::Result<ConfigEntryStatus> ParseConfigs(KvsOpenParameters& params) noexcept override;

  private:
    /// @brief Resolves the path of the configuration-by-file document.
    ///
    /// 1. The `KVS_CONFIG_PATH` environment variable (directory or file; unset or empty is ignored).
    ///    An explicitly configured target that does not exist is an error.
    /// 2. Otherwise `etc/kvs_config.json` relative to the current working directory.
    ///    A missing fallback file is not an error: pure code configuration is used in that case.
    ///
    /// @return The resolved path, or score::cpp::nullopt if no configuration file applies.
    /// `kFileNotFound` if `KVS_CONFIG_PATH` names a missing target.
    [[nodiscard]] score::Result<score::cpp::optional<std::string>> DiscoverConfigFilePath() const noexcept;

    /// @brief Strictly parses and validates the configuration-by-file document at the given path.
    ///
    /// The whole file is validated, including entries unrelated to any particular instance.
    /// Each entry is returned as a copy of `base` with `instance_id` and every field set in the entry overridden;
    /// fields the entry does not set keep the value from `base`.
    ///
    /// @param path Path of the configuration-by-file document.
    /// @param base Open parameters that the fields of each entry are applied to.
    /// @return One parameter set per entry, with unique `instance_id` values, on success. On failure:
    /// - `kKvsFileReadError` if the file cannot be read.
    /// - `kJsonParserError` if the file is not valid JSON.
    /// - `kInvalidConfiguration` for a wrong or missing `format_version`, a missing, wrong-typed or unknown field,
    ///   an out-of-range value or a duplicate `instance_id`.
    [[nodiscard]] score::Result<std::vector<KvsOpenParameters>> ReadConfigFile(
        const std::string& path,
        const KvsOpenParameters& base) const noexcept;

    /// Filesystem handler for file operations.
    score::filesystem::Filesystem filesystem_;

    /// JSON parser for the configuration document.
    score::json::JsonParser parser_;
};

}  // namespace score::kvs

#endif  // SCORE_KVS_INTERNAL_KVS_CONFIG_PARSER_IMPL_H
