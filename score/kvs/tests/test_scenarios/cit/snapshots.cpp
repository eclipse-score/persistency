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

#include "cit/snapshots.h"

#include "helpers/helpers.h"
#include "helpers/kvs_instance.h"
#include "helpers/kvs_parameters.h"
#include "score/kvs/kvs_builder.h"
#include <tracing.hpp>

#include <cstdint>
#include <variant>

using namespace score::kvs;
using namespace score::json;

namespace
{
const std::string kTargetName{"cpp_test_scenarios::snapshots::count"};

template <typename T>
T GetField(const Object& obj, const std::string& field)
{
    auto it{obj.find(field)};
    if (it == obj.end())
    {
        throw std::runtime_error("Missing field: " + field);
    }
    return it->second.As<T>().value();
}

Object GetObject(const std::string& data)
{
    JsonParser parser;
    auto from_buffer_result{parser.FromBuffer(data)};
    if (!from_buffer_result)
    {
        throw std::runtime_error{"Failed to parse JSON"};
    }

    auto as_object_result{from_buffer_result.value().As<Object>()};
    if (!as_object_result)
    {
        throw std::runtime_error{"Failed to cast JSON to object"};
    }

    return std::move(as_object_result.value().get());
}

/// @brief Creates snapshot 1 from the in-memory data, which equals the last flushed data.
///
/// Flush keeps no snapshots, so the scenarios create snapshot 1 explicitly. Calling this before the next set makes
/// snapshot 1 hold the value of the flush before the last one, as the rotation of Rust does.
void CreateSnapshotOfLastFlush(Kvs& kvs)
{
    auto create_result{kvs.SnapshotCreate(SnapshotId{1})};
    if (!create_result)
    {
        throw std::runtime_error{"Failed to create snapshot 1"};
    }
}
}  // namespace

class SnapshotCount final : public Scenario
{
  public:
    ~SnapshotCount() final = default;

    std::string name() const final
    {
        return "count";
    }

    void run(const std::string& input) const final
    {
        auto obj{GetObject(input)};
        auto count{GetField<int32_t>(obj, "count")};
        auto params{KvsParameters::FromJson(input)};

        {
            auto kvs_handle{KvsInstance(params)};
            auto& kvs{*kvs_handle};

            // Create snapshots.
            for (int32_t i{0}; i < count; ++i)
            {
                auto set_result{kvs.SetValue("counter", KvsValue{i})};
                if (!set_result)
                {
                    throw std::runtime_error{"Failed to set value"};
                }

                auto count_result{kvs.SnapshotCount()};
                if (!count_result)
                {
                    throw std::runtime_error{"Unable to get snapshot count"};
                }

                TRACING_INFO(kTargetName, std::pair{std::string{"snapshot_count"}, count_result.value()});

                // Flush KVS.
                auto flush_result{kvs.Flush()};
                if (!flush_result)
                {
                    throw std::runtime_error{"Failed to flush"};
                }
            }

            kvs_handle = nullptr;
            auto unregister_result{Unregister(params.instance_id)};
            if (!unregister_result)
            {
                throw std::runtime_error{"Failed to unregister instance"};
            }
        }

        // Reopen the KVS to read the flushed files.
        {
            auto kvs_handle{KvsInstance(params)};
            auto& kvs{*kvs_handle};
            auto count_result{kvs.SnapshotCount()};
            if (!count_result)
            {
                throw std::runtime_error{"Unable to get snapshot count"};
            }

            TRACING_INFO(kTargetName, std::pair{std::string{"snapshot_count"}, count_result.value()});
        }
    }
};

class SnapshotMaxCount final : public Scenario
{
  public:
    ~SnapshotMaxCount() final = default;

    std::string name() const final
    {
        return "max_count";
    }

    void run(const std::string& input) const final
    {
        auto params{KvsParameters::FromJson(input)};

        auto kvs_handle{KvsInstance(params)};
        auto& kvs{*kvs_handle};
        TRACING_INFO(kTargetName, std::pair{std::string{"max_count"}, kvs.SnapshotMaxCount()});
    }
};

class SnapshotRestore final : public Scenario
{
  public:
    ~SnapshotRestore() final = default;

    std::string name() const final
    {
        return "restore";
    }

    void run(const std::string& input) const final
    {
        auto obj{GetObject(input)};
        auto count{GetField<int32_t>(obj, "count")};
        auto snapshot_id{GetField<uint64_t>(obj, "snapshot_id")};
        auto params{KvsParameters::FromJson(input)};

        {
            auto kvs_handle{KvsInstance(params)};
            auto& kvs{*kvs_handle};

            // Create snapshots.
            for (int32_t i{0}; i < count; ++i)
            {
                if (i > 0)
                {
                    CreateSnapshotOfLastFlush(kvs);
                }

                auto set_result{kvs.SetValue("counter", KvsValue{i})};
                if (!set_result)
                {
                    throw std::runtime_error{"Failed to set value"};
                }

                // Flush KVS.
                auto flush_result{kvs.Flush()};
                if (!flush_result)
                {
                    throw std::runtime_error{"Failed to flush"};
                }
            }

            kvs_handle = nullptr;
            auto unregister_result{Unregister(params.instance_id)};
            if (!unregister_result)
            {
                throw std::runtime_error{"Failed to unregister instance"};
            }
        }

        // Reopen the KVS to read the flushed files.
        {
            auto kvs_handle{KvsInstance(params)};
            auto& kvs{*kvs_handle};

            auto restore_result{kvs.SnapshotRestore(snapshot_id)};
            TRACING_INFO(kTargetName,
                         std::pair{std::string{"result"}, restore_result ? "Ok(())" : "Err(InvalidSnapshotId)"});

            if (restore_result)
            {
                auto get_result{kvs.GetValue("counter")};
                if (!get_result)
                {
                    throw std::runtime_error{"Failed to read value"};
                }

                auto value{std::get<int32_t>(get_result.value().GetValue())};
                TRACING_INFO(kTargetName, std::pair{std::string{"value"}, value});
            }
        }
    }
};

/// @brief Opens the KVS and restores each snapshot of the input field "snapshot_ids" in turn.
///
/// After each restore, logs "snapshot_id" and "restore".
/// "restore" is "Ok(<n>)" with the U64 value n of key "slot", or "Err(<error message>)".
class SnapshotRestoreByIndex final : public Scenario
{
  public:
    ~SnapshotRestoreByIndex() final = default;

    std::string name() const final
    {
        return "restore_by_index";
    }

    void run(const std::string& input) const final
    {
        const auto obj{GetObject(input)};
        const auto& snapshot_ids{obj.at("snapshot_ids").As<List>().value().get()};
        const auto kvs{KvsInstance(KvsParameters::FromValue(obj))};

        for (const auto& snapshot_id_value : snapshot_ids)
        {
            const auto snapshot_id{snapshot_id_value.As<std::size_t>().value()};
            const auto restore_result{kvs->SnapshotRestore(SnapshotId{snapshot_id})};
            std::string restore{};
            if (restore_result)
            {
                const auto slot_result{kvs->GetValue("slot")};
                if (!slot_result)
                {
                    throw std::runtime_error{"Failed to read slot: " + std::string{slot_result.error().Message()}};
                }
                restore = "Ok(" + std::to_string(std::get<std::uint64_t>(slot_result.value().GetValue())) + ")";
            }
            else
            {
                restore = "Err(" + std::string{restore_result.error().Message()} + ")";
            }
            TRACING_INFO(kTargetName,
                         std::pair{std::string{"snapshot_id"}, snapshot_id},
                         std::pair{std::string{"restore"}, restore});
        }
    }
};

class SnapshotPaths final : public Scenario
{
  public:
    ~SnapshotPaths() final = default;

    std::string name() const final
    {
        return "paths";
    }

    void run(const std::string& input) const final
    {
        auto obj{GetObject(input)};
        auto count{GetField<int32_t>(obj, "count")};
        auto snapshot_id{GetField<uint64_t>(obj, "snapshot_id")};
        auto params{KvsParameters::FromJson(input)};
        auto working_dir{*params.dir};
        auto instance_id{params.instance_id};

        // Create snapshots.
        for (int32_t i{0}; i < count; ++i)
        {
            auto kvs_handle{KvsInstance(params)};
            auto& kvs{*kvs_handle};
            if (i > 0)
            {
                CreateSnapshotOfLastFlush(kvs);
            }
            auto set_result{kvs.SetValue("counter", KvsValue{i})};
            if (!set_result)
            {
                throw std::runtime_error{"Failed to set value"};
            }

            // Flush KVS.
            auto flush_result{kvs.Flush()};
            if (!flush_result)
            {
                throw std::runtime_error{"Failed to flush"};
            }
        }

        {
            auto [kvs_path, hash_path]{KvsHashPaths(working_dir, instance_id, snapshot_id)};
            TRACING_INFO(kTargetName,
                         std::make_pair(std::string{"kvs_path"}, kvs_path),
                         std::make_pair(std::string{"hash_path"}, hash_path));
        }
    }
};

ScenarioGroup::Ptr SnapshotsGroup()
{
    return ScenarioGroup::Ptr{new ScenarioGroupImpl{"snapshots",
                                                    {std::make_shared<SnapshotCount>(),
                                                     std::make_shared<SnapshotMaxCount>(),
                                                     std::make_shared<SnapshotRestore>(),
                                                     std::make_shared<SnapshotRestoreByIndex>(),
                                                     std::make_shared<SnapshotPaths>()},
                                                    {}}};
}
