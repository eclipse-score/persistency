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

#include "score/kvs/internal/kvs_config_parser_impl.h"

#include "score/kvs/internal/logger.h"
#include "score/os/stdlib.h"
#include "score/utility.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <utility>

namespace score::kvs
{

namespace
{

/// @brief Keys accepted inside a `key_value_storage_list` element.
constexpr std::array<std::string_view, 7U> kAllowedEntryKeys{kConfigKeyInstanceId,
                                                             kConfigKeyWorkingDir,
                                                             kConfigKeyDefaultStorageDir,
                                                             kConfigKeyDefaultLoadPolicy,
                                                             kConfigKeyCurrentLoadPolicy,
                                                             kConfigKeySnapshotCountLimit,
                                                             kConfigKeyStorageQuota};

/// @brief Keys accepted at the top level of the configuration document.
constexpr std::array<std::string_view, 2U> kAllowedRootKeys{kConfigKeyFormatVersion, kConfigKeyInstanceList};

/// @brief Checks that every key of the object is in the allowed set.
template <std::size_t N>
bool HasOnlyAllowedKeys(const score::json::Object& obj, const std::array<std::string_view, N>& allowed) noexcept
{
    return std::all_of(obj.begin(), obj.end(), [&allowed](const auto& member) {
        return std::find(allowed.begin(), allowed.end(), member.first.GetAsStringView()) != allowed.end();
    });
}

/// @brief Logs a configuration error and returns it.
score::Unexpected Fail(const ErrorCode code, const std::string_view message) noexcept
{
    GetLogger().LogError() << "KVS config:" << message;
    return score::MakeUnexpected(code);
}

/// @brief Value of an optional `default_load_policy` or `current_load_policy` field.
enum class NeedMode : std::uint8_t
{
    kUnset,
    kOptional,
    kRequired,
    kIgnored,
};

/// @brief Whether a filesystem query succeeded and answered "yes".
bool IsTrue(const score::Result<bool>& result) noexcept
{
    if (!result.has_value())
    {
        return false;
    }
    // codeql::misra_deviation_next_line(kvs-bool-ref-load)
    return *result;
}

/// @brief Reads an optional `default_load_policy` or `current_load_policy` field as "is the resource required".
/// @return The mode, `kUnset` if the field is absent, or
/// `kInvalidConfiguration` for a non-string or unknown value.
score::Result<NeedMode> ParseNeedRequired(const score::json::Object& obj, const std::string_view key) noexcept
{
    const auto it{obj.find(key)};
    if (it == obj.end())
    {
        return NeedMode::kUnset;
    }
    const auto str_res{it->second.As<std::string>()};
    if (!str_res)
    {
        return Fail(ErrorCode::kInvalidConfiguration, "need_* must be a string");
    }
    const std::string_view value{str_res->get()};
    if (value == "optional")
    {
        return NeedMode::kOptional;
    }
    if (value == "required")
    {
        return NeedMode::kRequired;
    }
    if (value == "ignored")
    {
        return NeedMode::kIgnored;
    }
    return Fail(ErrorCode::kInvalidConfiguration, "unknown need_* value");
}

/// @brief Maps a parsed `NeedMode` to the corresponding `KvsDefaults` value.
/// @return `kRequired`, `kOptional` or `kIgnored` matching `mode`. `mode` must not be `kUnset`.
KvsDefaults ToKvsDefaults(const NeedMode mode) noexcept
{
    switch (mode)
    {
        case NeedMode::kRequired:
            return KvsDefaults::kRequired;
        case NeedMode::kIgnored:
            return KvsDefaults::kIgnored;
        case NeedMode::kOptional:
            return KvsDefaults::kOptional;
        // COV_JUSTIFIED_START kvs-need-mode-unset-arm
        case NeedMode::kUnset:
        default:
            return KvsDefaults::kOptional;
            // COV_JUSTIFIED_STOP
    }
}

/// @brief Maps a parsed `NeedMode` to the corresponding `KvsLoad` value.
/// @return `kRequired`, `kOptional` or `kIgnored` matching `mode`. `mode` must not be `kUnset`.
KvsLoad ToKvsLoad(const NeedMode mode) noexcept
{
    switch (mode)
    {
        case NeedMode::kRequired:
            return KvsLoad::kRequired;
        case NeedMode::kIgnored:
            return KvsLoad::kIgnored;
        case NeedMode::kOptional:
            return KvsLoad::kOptional;
        // COV_JUSTIFIED_START kvs-need-mode-unset-arm
        case NeedMode::kUnset:
        default:
            return KvsLoad::kOptional;
            // COV_JUSTIFIED_STOP
    }
}

/// @brief Parses a single element of the `key_value_storage_list` array.
/// @return A copy of `base` with `instance_id` and every field set in the element overridden.
score::Result<KvsOpenParameters> ParseConfigEntry(const score::json::Any& element,
                                                  const KvsOpenParameters& base) noexcept
{
    const auto obj_res{element.As<score::json::Object>()};
    if (!obj_res)
    {
        return Fail(ErrorCode::kInvalidConfiguration, "config entry is not an object");
    }
    const score::json::Object& entry_obj{obj_res->get()};

    if (!HasOnlyAllowedKeys(entry_obj, kAllowedEntryKeys))
    {
        return Fail(ErrorCode::kInvalidConfiguration, "config entry has an unknown key");
    }

    KvsOpenParameters params{base};

    const auto instance_id_it{entry_obj.find(kConfigKeyInstanceId)};
    if (instance_id_it == entry_obj.end())
    {
        return Fail(ErrorCode::kInvalidConfiguration, "config entry is missing instance_id");
    }
    const auto instance_id_res{instance_id_it->second.As<std::int64_t>()};
    if (!instance_id_res || (*instance_id_res < 0))
    {
        return Fail(ErrorCode::kInvalidConfiguration, "config entry has an invalid instance_id");
    }
    params.instance_id = static_cast<std::size_t>(*instance_id_res);

    const auto storage_path_it{entry_obj.find(kConfigKeyWorkingDir)};
    if (storage_path_it != entry_obj.end())
    {
        const auto str_res{storage_path_it->second.As<std::string>()};
        if (!str_res)
        {
            return Fail(ErrorCode::kInvalidConfiguration, "working_dir must be a string");
        }
        params.working_dir = str_res->get();
    }

    const auto default_storage_dir_it{entry_obj.find(kConfigKeyDefaultStorageDir)};
    if (default_storage_dir_it != entry_obj.end())
    {
        const auto str_res{default_storage_dir_it->second.As<std::string>()};
        if (!str_res)
        {
            return Fail(ErrorCode::kInvalidConfiguration, "default_storage_dir must be a string");
        }
        params.default_storage_dir = str_res->get();
    }

    const auto need_defaults_res{ParseNeedRequired(entry_obj, kConfigKeyDefaultLoadPolicy)};
    if (!need_defaults_res)
    {
        return score::MakeUnexpected<KvsOpenParameters>(need_defaults_res.error());
    }
    if (*need_defaults_res != NeedMode::kUnset)
    {
        params.default_load_policy = ToKvsDefaults(*need_defaults_res);
    }

    const auto need_kvs_res{ParseNeedRequired(entry_obj, kConfigKeyCurrentLoadPolicy)};
    if (!need_kvs_res)
    {
        return score::MakeUnexpected<KvsOpenParameters>(need_kvs_res.error());
    }
    if (*need_kvs_res != NeedMode::kUnset)
    {
        params.current_load_policy = ToKvsLoad(*need_kvs_res);
    }

    const auto snapshot_max_count_it{entry_obj.find(kConfigKeySnapshotCountLimit)};
    if (snapshot_max_count_it != entry_obj.end())
    {
        const auto count_res{snapshot_max_count_it->second.As<std::int64_t>()};
        if (!count_res || (*count_res < 0) || (*count_res > static_cast<std::int64_t>(kMaxSnapshotsUpperBound)))
        {
            return Fail(ErrorCode::kInvalidConfiguration,
                        "snapshot_count_limit must be an integer within the allowed range");
        }
        params.snapshot_count_limit = static_cast<std::size_t>(*count_res);
    }

    const auto max_storage_it{entry_obj.find(kConfigKeyStorageQuota)};
    if (max_storage_it != entry_obj.end())
    {
        const auto size_res{max_storage_it->second.As<std::int64_t>()};
        if (!size_res || (*size_res <= 0))
        {
            return Fail(ErrorCode::kInvalidConfiguration, "storage_quota must be a positive integer");
        }
        params.storage_quota = static_cast<std::size_t>(*size_res);
    }

    return params;
}

}  // namespace

KvsConfigParserImpl::KvsConfigParserImpl() noexcept
    : KvsConfigParser{}, filesystem_{score::filesystem::FilesystemFactory{}.CreateInstance()}, parser_{}
{
}

score::Result<score::cpp::optional<std::string>> KvsConfigParserImpl::DiscoverConfigFilePath() const noexcept
{
    const auto stdlib{score::os::Stdlib::Default()};
    const char* const env_value{stdlib->getenv(std::string{kKvsConfigPathEnvVar}.c_str())};
    if ((env_value != nullptr) && (*env_value != '\0'))
    {
        score::filesystem::Path candidate{std::string{env_value}};
        const auto is_directory{filesystem_.standard->IsDirectory(candidate)};
        if (IsTrue(is_directory))
        {
            candidate /= std::string{kKvsConfigFileName};
        }
        const auto exists{filesystem_.standard->Exists(candidate)};
        if (!IsTrue(exists))
        {
            GetLogger().LogError() << "KVS config: configured path does not exist:" << candidate.Native();
            return score::MakeUnexpected(ErrorCode::kFileNotFound);
        }
        return score::cpp::optional<std::string>{candidate.Native()};
    }

    const score::filesystem::Path candidate{score::filesystem::Path{"etc"} / std::string{kKvsConfigFileName}};
    const auto exists{filesystem_.standard->Exists(candidate)};
    if (!IsTrue(exists))
    {
        return score::cpp::optional<std::string>{score::cpp::nullopt};
    }
    return score::cpp::optional<std::string>{candidate.Native()};
}

score::Result<std::vector<KvsOpenParameters>> KvsConfigParserImpl::ReadConfigFile(
    const std::string& path,
    const KvsOpenParameters& base) const noexcept
{
    const auto in{filesystem_.streams->Open(score::filesystem::Path{path}, std::ios::in)};
    if (!in)
    {
        GetLogger().LogError() << "KVS config: failed to open config file:" << path;
        return score::MakeUnexpected(ErrorCode::kKvsFileReadError);
    }
    const std::string data{std::istreambuf_iterator<char>(**in), std::istreambuf_iterator<char>()};

    auto any_res{parser_.FromBuffer(data)};
    if (!any_res)
    {
        GetLogger().LogError() << "KVS config: failed to parse config file as JSON:" << path;
        return score::MakeUnexpected(ErrorCode::kJsonParserError);
    }
    const score::json::Any root{std::move(*any_res)};

    const auto root_obj_res{root.As<score::json::Object>()};
    if (!root_obj_res)
    {
        return Fail(ErrorCode::kInvalidConfiguration, "config root is not an object");
    }
    const score::json::Object& root_obj{root_obj_res->get()};

    if (!HasOnlyAllowedKeys(root_obj, kAllowedRootKeys))
    {
        return Fail(ErrorCode::kInvalidConfiguration, "config root has an unknown key");
    }

    const auto format_version_it{root_obj.find(kConfigKeyFormatVersion)};
    if (format_version_it == root_obj.end())
    {
        return Fail(ErrorCode::kInvalidConfiguration, "config is missing format_version");
    }
    const auto format_version_res{format_version_it->second.As<std::int64_t>()};
    if (!format_version_res || (*format_version_res != kConfigFormatVersion))
    {
        return Fail(ErrorCode::kInvalidConfiguration, "unsupported format_version");
    }

    const auto list_it{root_obj.find(kConfigKeyInstanceList)};
    if (list_it == root_obj.end())
    {
        return Fail(ErrorCode::kInvalidConfiguration, "config is missing key_value_storage_list");
    }
    const auto list_res{list_it->second.As<score::json::List>()};
    if (!list_res)
    {
        return Fail(ErrorCode::kInvalidConfiguration, "key_value_storage_list must be an array");
    }
    const score::json::List& list{list_res->get()};

    std::vector<KvsOpenParameters> entries{};
    entries.reserve(list.size());
    for (const auto& element : list)
    {
        auto entry_res{ParseConfigEntry(element, base)};
        if (!entry_res)
        {
            return score::MakeUnexpected<std::vector<KvsOpenParameters>>(entry_res.error());
        }
        const bool duplicate{
            std::any_of(entries.begin(), entries.end(), [&entry_res](const KvsOpenParameters& existing) {
                return existing.instance_id == entry_res->instance_id;
            })};
        if (duplicate)
        {
            return Fail(ErrorCode::kInvalidConfiguration, "duplicate instance_id");
        }
        score::cpp::ignore = entries.emplace_back(std::move(*entry_res));
    }

    return entries;
}

score::Result<ConfigEntryStatus> KvsConfigParserImpl::ParseConfigs(KvsOpenParameters& params) noexcept
{
    const auto path_res{DiscoverConfigFilePath()};
    if (!path_res)
    {
        return score::MakeUnexpected<ConfigEntryStatus>(path_res.error());
    }
    if (!path_res->has_value())
    {
        return ConfigEntryStatus::kNotFound;
    }

    // The whole file is validated before anything is applied, so params stays unchanged on failure.
    auto entries_res{ReadConfigFile(**path_res, params)};
    if (!entries_res)
    {
        return score::MakeUnexpected<ConfigEntryStatus>(entries_res.error());
    }

    for (auto& entry : *entries_res)
    {
        if (entry.instance_id == params.instance_id)
        {
            params = std::move(entry);
            return ConfigEntryStatus::kApplied;
        }
    }

    return ConfigEntryStatus::kNotFound;
}

}  // namespace score::kvs
