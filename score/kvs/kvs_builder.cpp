/********************************************************************************
 * Copyright (c) 2025 Contributors to the Eclipse Foundation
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

#include "score/kvs/kvs_builder.h"

#include "score/kvs/internal/kvs_config_parser_impl.h"
#include "score/kvs/internal/kvs_constants.h"
#include "score/kvs/internal/kvs_helper.h"
#include "score/kvs/internal/kvs_instance_registry.h"
#include "score/kvs/internal/logger.h"

#include <algorithm>
#include <string>
#include <type_traits>
#include <utility>

namespace score::kvs
{

namespace
{

/// @brief Compares the kvs open options.
///
/// Directories are compared in their lexically normalized form, so different spellings of the same path are equal.
bool operator==(const KvsOpenParameters& v1, const KvsOpenParameters& v2) noexcept
{
    return (v1.current_load_policy == v2.current_load_policy) && (v1.default_load_policy == v2.default_load_policy) &&
           (v1.snapshot_id == v2.snapshot_id) && (v1.instance_id == v2.instance_id) &&
           (v1.snapshot_count_limit == v2.snapshot_count_limit) && (v1.storage_quota == v2.storage_quota) &&
           (NormalizeDir(v1.working_dir) == NormalizeDir(v2.working_dir)) &&
           (NormalizeDir(v1.default_storage_dir) == NormalizeDir(v2.default_storage_dir));
}

bool operator!=(const KvsOpenParameters& v1, const KvsOpenParameters& v2) noexcept
{
    return !(v1 == v2);
}

template <typename LoadPolicy,
          std::enable_if_t<std::is_same_v<LoadPolicy, KvsDefaults> || std::is_same_v<LoadPolicy, KvsLoad>, bool> = true>
score::mw::log::LogStream& operator<<(score::mw::log::LogStream& stream, const LoadPolicy& policy) noexcept
{
    switch (policy)
    {
        case LoadPolicy::kRequired:
            return stream << "kRequired";
        case LoadPolicy::kOptional:
            return stream << "kOptional";
        case LoadPolicy::kIgnored:
            return stream << "kIgnored";
        // COV_JUSTIFIED_START kvs-load-policy-unknown-arm
        default:
            return stream << "unknown";
            // COV_JUSTIFIED_STOP
    }
}

score::mw::log::LogStream& operator<<(score::mw::log::LogStream& stream, const KvsOpenParameters& params)
{
    stream << "[instance_id=" << params.instance_id << "]";
    stream << "[snapshot_id=" << params.snapshot_id << "]";
    stream << "[current_load_policy=" << params.current_load_policy << "]";
    stream << "[default_load_policy=" << params.default_load_policy << "]";
    stream << "[working_dir=" << NormalizeDir(params.working_dir) << "]";
    stream << "[default_storage_dir=" << NormalizeDir(params.default_storage_dir) << "]";
    stream << "[storage_quota=" << (params.storage_quota ? std::to_string(*params.storage_quota) : "unlimited") << "]";
    stream << "[snapshot_count_limit=" << params.snapshot_count_limit << "]";
    return stream;
}

}  // namespace

KvsBuilder::KvsBuilder(const InstanceId& instance_id) noexcept : params_{KvsOpenParameters(instance_id.id)} {}

KvsBuilder& KvsBuilder::Snapshot(const SnapshotId& snapshot_id) noexcept
{
    params_.snapshot_id = snapshot_id.id;
    return *this;
}

KvsBuilder& KvsBuilder::Defaults(const KvsDefaults& mode) noexcept
{
    params_.default_load_policy = mode;
    return *this;
}

KvsBuilder& KvsBuilder::KvsLoad(const score::kvs::KvsLoad& mode) noexcept
{
    params_.current_load_policy = mode;
    return *this;
}

KvsBuilder& KvsBuilder::WorkingDir(const std::string& working_dir) noexcept
{
    params_.working_dir = working_dir;
    return *this;
}

KvsBuilder& KvsBuilder::DefaultStorageDir(const std::string& default_storage_dir) noexcept
{
    params_.default_storage_dir = default_storage_dir;
    return *this;
}

KvsBuilder& KvsBuilder::MaxStorageBytes(const std::optional<size_t>& max_storage_bytes) noexcept
{
    params_.storage_quota = max_storage_bytes;
    return *this;
}

KvsBuilder& KvsBuilder::SnapshotMaxCount(const std::size_t max_count) noexcept
{
    const std::size_t max_snapshots_clamped{std::min(max_count, kMaxSnapshotsUpperBound)};

    if (max_snapshots_clamped != max_count)
    {
        GetLogger().LogWarn() << "[instance=" << params_.instance_id << "]" << "SnapshotMaxCount" << max_count
                              << "exceeds the upper bound, clamped to" << kMaxSnapshotsUpperBound;
    }

    params_.snapshot_count_limit = max_snapshots_clamped;

    return *this;
}

/*
 * input:    kvs - store under construction (not shared yet); snapshot_id - slot selected for loading.
 * behavior: Slot 0 (current storage) is accepted without a check. For a snapshot slot, asks the public
 *           Kvs::SnapshotExist() whether both the KVS file and the hash file exist, so a free slot is never opened
 *           as empty data. Uses no private Kvs members.
 * output:   void on success; kInvalidSnapshotId if the snapshot slot is free or out of range,
 *           kPhysicalStorageFailure if a file existence check fails.
 */
score::Result<void> KvsBuilder::CheckLoadSlotOccupied(const Kvs& kvs, const SnapshotId& snapshot_id) noexcept
{
    if (snapshot_id.id == 0U)
    {
        return {};
    }

    const auto exists_res{kvs.SnapshotExist(snapshot_id)};
    if (!exists_res)
    {
        return score::MakeUnexpected<void>(exists_res.error());
    }
    // codeql::misra_deviation_next_line(kvs-bool-ref-load)
    if (!*exists_res)
    {
        GetLogger().LogError() << "Snapshot slot is free" << snapshot_id.id;
        return score::MakeUnexpected(ErrorCode::kInvalidSnapshotId);
    }
    return {};
}

score::Result<std::shared_ptr<Kvs>> KvsBuilder::Build() const noexcept
{
    // Lock the registry. Reading the configuration file happens below, still under this lock, so two concurrent
    // first-time builds of the same instance never read it in parallel.
    std::unique_lock<std::mutex> lock{KvsInstanceRegistry::GetInstance().mutex};

    // Out of range.
    if (params_.instance_id >= KvsInstanceRegistry::GetInstance().array.size())
    {
        GetLogger().LogError() << "[instance=" << params_.instance_id << "]"
                               << "Instance ID out of range, must be below" << kMaxInstanceCount;
        return score::MakeUnexpected(ErrorCode::kInvalidInstanceId);
    }

    // Apply the configuration-by-file entry to a copy, so the builder keeps its own options.
    KvsOpenParameters params{params_};
    // comp_req__kvs__constraints_priority: file entry > builder setter > built-in default.
    KvsConfigParserImpl config_parser{};
    const auto entry_res{config_parser.ParseConfigs(params)};
    if (!entry_res)
    {
        return score::MakeUnexpected(static_cast<ErrorCode>(*entry_res.error()));
    }

    if ((params.current_load_policy != KvsLoad::kIgnored) && (params.snapshot_id > params.snapshot_count_limit))
    {
        GetLogger().LogError() << "[instance=" << params.instance_id << "]"
                               << "Invalid snapshot ID" << params.snapshot_id;
        return score::MakeUnexpected(ErrorCode::kInvalidSnapshotId);
    }

    // Without an explicit default storage directory, the default values file is read from the working directory.
    if (params.default_storage_dir.empty())
    {
        params.default_storage_dir = params.working_dir;
    }

    // Check if already exists.
    auto& entry{KvsInstanceRegistry::GetInstance().array.at(params.instance_id)};
    if (entry)
    {
        // Has it been created with different params?
        if (entry->params_ != params)
        {
            GetLogger().LogError() << "[instance=" << params.instance_id << "]"
                                   << "Instance already open with different parameters. Existing:" << entry->params_
                                   << "Requested:" << params;
            return score::MakeUnexpected(ErrorCode::kInstanceParametersMismatch);
        }

        return entry;
    }

    // std::make_shared cannot call the private constructor of Kvs.
    // NOLINTNEXTLINE(bugprone-unhandled-exception-at-new) Build() is noexcept, so a failed allocation terminates.
    std::shared_ptr<Kvs> kvs{new Kvs{params}};  // codeql::misra_deviation(kvs-builder-new)

    const std::string directory{params.working_dir.empty() ? std::string{"./"} : params.working_dir};
    const score::filesystem::Path base_path{directory};
    const score::filesystem::Path filename_prefix{base_path /
                                                  (std::string{kFilenamePrefix} + std::to_string(params.instance_id))};
    // The defaults file is read from the default storage directory, derived by the Kvs constructor.
    const score::filesystem::Path& filename_default{kvs->default_filename_prefix_};

    score::Result<KvsMap> default_values{};
    // Load the default values if requested.
    if (params.default_load_policy != KvsDefaults::kIgnored)
    {
        const OpenJsonNeedFile need_file{(params.default_load_policy == KvsDefaults::kRequired)
                                             ? OpenJsonNeedFile::kRequired
                                             : OpenJsonNeedFile::kOptional};
        default_values = kvs->OpenJson(filename_default, need_file);
        if (!default_values)
        {
            return score::MakeUnexpected(static_cast<ErrorCode>(*default_values.error()));
        }
    }

    const score::filesystem::Path filename_kvs{filename_prefix.Native() + std::string{kSnapshotSeparator} +
                                               std::to_string(params.snapshot_id)};

    score::Result<KvsMap> current_values{};
    // Load the current values if requested.
    if (params.current_load_policy != KvsLoad::kIgnored)
    {
        // comp_req__kvs__recovery_snapshot_restore: opening from a snapshot slot requires an occupied slot, also with
        // KvsLoad::kOptional, so a free slot never opens empty and overwrites the current storage on the next flush.
        const auto occupied_res{CheckLoadSlotOccupied(*kvs, SnapshotId{params.snapshot_id})};
        if (!occupied_res)
        {
            return score::MakeUnexpected(static_cast<ErrorCode>(*occupied_res.error()));
        }

        const OpenJsonNeedFile need_file{(params.current_load_policy == KvsLoad::kRequired)
                                             ? OpenJsonNeedFile::kRequired
                                             : OpenJsonNeedFile::kOptional};
        current_values = kvs->OpenJson(filename_kvs, need_file);
        if (!current_values)
        {
            return score::MakeUnexpected(static_cast<ErrorCode>(*current_values.error()));
        }
    }

    kvs->current_values_ = std::move(*current_values);
    kvs->default_values_ = std::move(*default_values);

    entry = std::move(kvs);

    GetLogger().LogInfo() << "" << entry->params_ << "KVS opened successfully.";

    return entry;
}

score::Result<void> Unregister(const InstanceId& instance_id) noexcept
{
    return KvsInstanceRegistry::GetInstance().Unregister(instance_id.id);
}

}  // namespace score::kvs
