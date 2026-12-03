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

#ifndef SCORE_KVS_INTERNAL_KVS_CONFIG_PARSER_H
#define SCORE_KVS_INTERNAL_KVS_CONFIG_PARSER_H

#include "score/kvs/internal/kvs_config_types.h"
#include "score/kvs/kvs_types.h"
#include "score/result/result.h"

#include <cstdint>

// Abstraction over deployment-time configuration-by-file discovery and parsing.
// It has no dependency on the Kvs class: KvsBuilder::Build() passes a copy of its open parameters, which the parser
// overrides in place with the fields set in the matching entry.
// The interface is internal: KvsBuilder uses KvsConfigParserImpl by default, and tests can inject a test double.

namespace score::kvs
{

/// @brief Outcome of applying the configuration-by-file entry of an instance.
enum class ConfigEntryStatus : std::uint8_t
{
    /// No configuration file applies, or the file has no entry for the instance.
    kNotFound,
    /// The entry of the instance was applied.
    kApplied,
};

/// @brief Loads the configuration-by-file entry of a KVS instance.
class KvsConfigParser
{
  public:
    KvsConfigParser() noexcept = default;
    virtual ~KvsConfigParser() noexcept = default;

    KvsConfigParser(const KvsConfigParser&) = delete;
    KvsConfigParser& operator=(const KvsConfigParser&) = delete;
    KvsConfigParser(KvsConfigParser&&) = delete;
    KvsConfigParser& operator=(KvsConfigParser&&) = delete;

    /// @brief Applies the configuration-by-file entry of an instance to its open parameters.
    ///
    /// Discovers whether a configuration-by-file document applies at all. If so, it parses and strictly validates the
    /// whole document before looking for the entry of `params.instance_id`. Called once per KvsBuilder::Build().
    /// The whole file is rejected on any error, even if the broken part belongs to a different instance.
    /// Each field set in the matching entry overrides the corresponding member of `params`; members the entry does not
    /// set, and `snapshot_id`, are left unchanged. `params` is not modified on failure.
    /// @note comp_req__kvs__constraints_priority
    ///
    /// @param params Open parameters of the KVS about to be opened; updated in place.
    /// @return `kApplied` if an entry for `params.instance_id` was applied, or `kNotFound` if no configuration file
    /// applies or the file has no entry for that instance. On failure:
    /// - `kFileNotFound` if `KVS_CONFIG_PATH` names a missing target.
    /// - `kKvsFileReadError` if the document cannot be read.
    /// - `kJsonParserError` if the document is not valid JSON.
    /// - `kInvalidConfiguration` if the document is structurally or semantically invalid.
    virtual score::Result<ConfigEntryStatus> ParseConfigs(KvsOpenParameters& params) noexcept = 0;
};

}  // namespace score::kvs

#endif  // SCORE_KVS_INTERNAL_KVS_CONFIG_PARSER_H
