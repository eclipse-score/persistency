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

#include "cit/persistency.h"

#include "helpers/kvs_instance.h"
#include "helpers/kvs_parameters.h"
#include <tracing.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace score::kvs;
using namespace score::json;

namespace
{
const std::string kTargetName{"cpp_test_scenarios::cit::persistency"};

/// @brief Parses the scenario input as a JSON object.
Object ParseInput(const std::string& input)
{
    const JsonParser parser;
    auto any_result{parser.FromBuffer(input)};
    if (!any_result)
    {
        throw score::result::Error(any_result.error());
    }
    auto object_result{any_result.value().As<Object>()};
    if (!object_result)
    {
        throw score::result::Error(object_result.error());
    }
    return std::move(object_result.value().get());
}

/// @brief Every file in the directory as "name=fingerprint", sorted and joined with ','.
///
/// The fingerprint is a hash of the file content, comparable within one run only.
std::string StorageFingerprints(const std::string& dir)
{
    std::vector<std::string> entries;
    for (const auto& entry : std::filesystem::directory_iterator{dir})
    {
        std::ifstream file{entry.path(), std::ios::binary};
        if (!file)
        {
            throw std::runtime_error{"Failed to read file: " + entry.path().string()};
        }
        const std::string content{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
        entries.push_back(entry.path().filename().string() + "=" + std::to_string(std::hash<std::string>{}(content)));
    }
    std::sort(entries.begin(), entries.end());

    std::string storage;
    for (const auto& entry : entries)
    {
        storage += storage.empty() ? entry : "," + entry;
    }
    return storage;
}

/// @brief Logs every written key of the KVS with its I32 value.
void LogStoredValues(const Kvs& kvs)
{
    const auto keys{kvs.GetAllKeys()};
    if (!keys)
    {
        throw std::runtime_error{"Failed to get keys: " + std::string{keys.error().Message()}};
    }

    for (const auto& key : keys.value())
    {
        const auto value{kvs.GetValue(key)};
        if (!value)
        {
            throw std::runtime_error{"Failed to read value of key " + key + ": " +
                                     std::string{value.error().Message()}};
        }
        const auto* const number{std::get_if<int32_t>(&value.value().GetValue())};
        if (number == nullptr)
        {
            throw std::runtime_error{"Value is not an I32, key: " + key};
        }
        TRACING_INFO(kTargetName, std::pair{std::string{"key"}, key}, std::pair{std::string{"value"}, *number});
    }
}

/// @brief Logs the error of a failed load from storage under "load_error", logs nothing on success.
void LogLoadError(const score::Result<void>& result)
{
    if (!result)
    {
        TRACING_INFO(kTargetName, std::pair{std::string{"load_error"}, std::string{result.error().Message()}});
    }
}

/// @brief Throws if the operation failed.
void Check(const std::string& operation, const score::Result<void>& result)
{
    if (!result)
    {
        throw std::runtime_error{"Failed to " + operation + ": " + std::string{result.error().Message()}};
    }
}
}  // namespace

/// @brief Changes the KVS, flushes it twice, changes it again without flush, then destroys the KVS object.
///
/// The second flush overwrites and removes keys already in storage.
/// The changes after it end with a snapshot restore, which replaces the in-memory data.
/// Flush keeps no snapshot, so snapshot 1 is created explicitly after the first flush, with the state of that flush.
/// Logs the files in the working directory with their fingerprints after each step.
class ExplicitFlush final : public Scenario
{
  public:
    ~ExplicitFlush() final = default;

    std::string name() const final
    {
        return "explicit_flush";
    }

    void run(const std::string& input) const final
    {
        const auto params{KvsParameters::FromJson(input)};
        const auto dir{params.dir.value()};

        // Throws if the step failed, then logs the files in the working directory with their fingerprints.
        const auto step{[&dir](const std::string& name, const score::Result<void>& result) {
            if (!result)
            {
                throw std::runtime_error{"Failed to " + name + ": " + std::string{result.error().Message()}};
            }
            TRACING_INFO(kTargetName,
                         std::pair{std::string{"step"}, name},
                         std::pair{std::string{"storage"}, StorageFingerprints(dir)});
        }};

        {
            auto kvs{KvsInstance(params)};
            step("open", {});

            // Changes before the first flush, on empty storage: set.
            step("set", kvs->SetValue("kept", KvsValue{1}));
            step("set", kvs->SetValue("overwritten", KvsValue{1}));
            step("set", kvs->SetValue("removed", KvsValue{3}));
            step("flush", kvs->Flush());

            // Snapshot 1 holds the state of the first flush. The in-memory data equals that state right now.
            step("snapshot_create", kvs->SnapshotCreate(SnapshotId{1}));

            // Changes to stored keys, then the second flush: overwrite, remove.
            step("set", kvs->SetValue("overwritten", KvsValue{2}));
            step("remove", kvs->RemoveKey("removed"));
            step("flush", kvs->Flush());

            // Changes after the last flush, never flushed: overwrite, remove, reset, set, snapshot restore.
            step("set", kvs->SetValue("overwritten", KvsValue{20}));
            step("remove", kvs->RemoveKey("kept"));
            step("reset", kvs->Reset());
            step("set", kvs->SetValue("added", KvsValue{4}));
            step("restore", kvs->SnapshotRestore(SnapshotId{1}));
        }

        // The KVS object is destroyed: a file written now was written by the destructor.
        step("drop", {});
    }
};

/// @brief Runs KVS calls on storage that may already have snapshots.
///
/// The calls are open, set, remove, reset, discard, set, restore 4, count, restore 1, set, flush and drop.
/// Before open and after each call, logs the fingerprints of the files in the working directory.
/// Also logs "result" ("ok" or "error") and the I32 value of key "slot", or "absent", or "none" without a KVS.
/// A failed call does not stop the scenario.
class ExplicitSnapshotOperations final : public Scenario
{
  public:
    ~ExplicitSnapshotOperations() final = default;

    std::string name() const final
    {
        return "explicit_snapshot_operations";
    }

    void run(const std::string& input) const final
    {
        const auto params{KvsParameters::FromJson(input)};
        const auto dir{params.dir.value()};

        // Logs the result of the step, the files and the value of "slot".
        const auto step{[&dir](const std::string& name, const score::Result<void>& result, const Kvs* kvs) {
            std::string slot{"none"};
            if (kvs != nullptr)
            {
                const auto exists{kvs->KeyExists("slot")};
                if (!exists)
                {
                    throw std::runtime_error{"Failed to check key slot: " + std::string{exists.error().Message()}};
                }
                slot = "absent";
                if (exists.value())
                {
                    const auto value{kvs->GetValue("slot")};
                    if (!value)
                    {
                        throw std::runtime_error{"Failed to read slot: " + std::string{value.error().Message()}};
                    }
                    slot = std::to_string(std::get<std::int32_t>(value.value().GetValue()));
                }
            }
            TRACING_INFO(kTargetName,
                         std::pair{std::string{"step"}, name},
                         std::pair{std::string{"result"}, std::string{result ? "ok" : "error"}},
                         std::pair{std::string{"storage"}, StorageFingerprints(dir)},
                         std::pair{std::string{"slot"}, slot});
        }};

        step("before_open", {}, nullptr);
        {
            auto kvs{KvsInstance(params)};
            step("open", {}, kvs.get());
            step("set", kvs->SetValue("slot", KvsValue{std::int32_t{10}}), kvs.get());
            step("remove", kvs->RemoveKey("slot"), kvs.get());
            step("reset", kvs->Reset(), kvs.get());
            step("discard", kvs->DiscardPendingChanges(), kvs.get());
            step("set", kvs->SetValue("slot", KvsValue{std::int32_t{11}}), kvs.get());
            step("restore_invalid", kvs->SnapshotRestore(SnapshotId{4}), kvs.get());
            const auto count{kvs->SnapshotCount()};
            step("snapshot_count",
                 count ? score::Result<void>{} : score::MakeUnexpected<void>(count.error()),
                 kvs.get());
            step("restore", kvs->SnapshotRestore(SnapshotId{1}), kvs.get());
            step("set", kvs->SetValue("slot", KvsValue{std::int32_t{12}}), kvs.get());
            step("flush", kvs->Flush(), kvs.get());
        }

        // The KVS object is destroyed: a file written now was written by the destructor.
        step("drop", {}, nullptr);
    }
};

/// @brief Opens the KVS and logs every written key with its I32 value.
class StoredValues final : public Scenario
{
  public:
    ~StoredValues() final = default;

    std::string name() const final
    {
        return "stored_values";
    }

    void run(const std::string& input) const final
    {
        const auto params{KvsParameters::FromJson(input)};
        const auto kvs{KvsInstance(params)};
        LogStoredValues(*kvs);
    }
};

/// @brief Opens the KVS, restores snapshot 1 and logs the error if the restore fails.
/// Then logs every written key with its I32 value.
class ValuesAfterRestore final : public Scenario
{
  public:
    ~ValuesAfterRestore() final = default;

    std::string name() const final
    {
        return "values_after_restore";
    }

    void run(const std::string& input) const final
    {
        const auto params{KvsParameters::FromJson(input)};
        auto kvs{KvsInstance(params)};
        LogLoadError(kvs->SnapshotRestore(SnapshotId{1}));
        LogStoredValues(*kvs);
    }
};

/// @brief Opens the KVS, discards pending changes (reloads the stored data) and logs the error if this fails.
/// Then logs every written key with its I32 value.
class ValuesAfterDiscard final : public Scenario
{
  public:
    ~ValuesAfterDiscard() final = default;

    std::string name() const final
    {
        return "values_after_discard";
    }

    void run(const std::string& input) const final
    {
        const auto params{KvsParameters::FromJson(input)};
        auto kvs{KvsInstance(params)};
        LogLoadError(kvs->DiscardPendingChanges());
        LogStoredValues(*kvs);
    }
};

/// @brief Sets one key per value type, then flushes as often as the input field "flush_count" says.
///
/// Before each flush, sets the key "generation" to the number of the flush, 1 for the first.
/// The string value and the key `quote" backslash\` hold characters that JSON must escape.
class FlushValueTypes final : public Scenario
{
  public:
    ~FlushValueTypes() final = default;

    std::string name() const final
    {
        return "flush_value_types";
    }

    void run(const std::string& input) const final
    {
        const auto object{ParseInput(input)};
        const auto flush_count{object.at("flush_count").As<std::int32_t>().value()};
        auto kvs{KvsInstance(KvsParameters::FromValue(object))};

        const std::vector<std::pair<std::string, KvsValue>> values{
            {"u8", KvsValue{std::uint8_t{123U}}},
            {"u16", KvsValue{std::uint16_t{12345U}}},
            {"u32", KvsValue{std::uint32_t{1234U}}},
            {"u64", KvsValue{std::uint64_t{123456789012U}}},
            {"i8", KvsValue{std::int8_t{-123}}},
            {"i16", KvsValue{std::int16_t{-12345}}},
            {"i32", KvsValue{std::int32_t{-321}}},
            {"i64", KvsValue{std::int64_t{-123456789012}}},
            {"f32", KvsValue{12.5F}},
            {"f64", KvsValue{-5432.1}},
            {"bool", KvsValue{true}},
            {"null", KvsValue{nullptr}},
            // "\xc3\xa4" is the UTF-8 encoding of the umlaut a (U+00E4).
            {"str", KvsValue{"quote \" backslash \\ slash / newline \n tab \t control \x01 umlaut \xc3\xa4"}},
            {"arr",
             KvsValue{KvsValue::Array{KvsValue{std::int32_t{1}},
                                      KvsValue{""},
                                      KvsValue{false},
                                      KvsValue{nullptr},
                                      KvsValue{KvsValue::Array{}},
                                      KvsValue{KvsValue::Object{}}}}},
            {"obj",
             KvsValue{KvsValue::Object{{"nested", KvsValue{1.5}},
                                       {"deeper", KvsValue{KvsValue::Object{{"text", KvsValue{"value"}}}}}}}},
            {"quote\" backslash\\", KvsValue{std::int32_t{7}}},
        };
        for (const auto& [key, value] : values)
        {
            Check("set " + key, kvs->SetValue(key, value));
        }

        for (std::int32_t generation{1}; generation <= flush_count; ++generation)
        {
            Check("set generation", kvs->SetValue("generation", KvsValue{generation}));
            Check("flush", kvs->Flush());
        }
    }
};

/// @brief Recovers the data from a snapshot, as an application does when the open finds the storage corrupted.
///
/// Opens the KVS with load mode Required. If the open succeeds, logs "required_open" = "succeeded" and ends: there is
/// nothing to recover. If the open fails, logs the error under "open_error".
/// Then opens it with load mode Ignored, restores the snapshot of the input field "snapshot_id" and logs the error if
/// the restore fails, logs every written key with its I32 value, flushes and logs the error under "flush_error" if the
/// flush fails.
class RecoverFromSnapshot final : public Scenario
{
  public:
    ~RecoverFromSnapshot() final = default;

    std::string name() const final
    {
        return "recover_from_snapshot";
    }

    void run(const std::string& input) const final
    {
        const auto object{ParseInput(input)};
        const SnapshotId snapshot_id{object.at("snapshot_id").As<std::size_t>().value()};
        auto params{KvsParameters::FromValue(object)};

        params.kvs_load = KvsLoad::kRequired;
        try
        {
            static_cast<void>(KvsInstance(params));
            TRACING_INFO(kTargetName, std::pair{std::string{"required_open"}, std::string{"succeeded"}});
            return;
        }
        catch (const std::runtime_error& error)
        {
            TRACING_INFO(kTargetName, std::pair{std::string{"open_error"}, std::string{error.what()}});
        }

        params.kvs_load = KvsLoad::kIgnored;
        auto kvs{KvsInstance(params)};
        LogLoadError(kvs->SnapshotRestore(snapshot_id));
        LogStoredValues(*kvs);

        const auto flush_result{kvs->Flush()};
        if (!flush_result)
        {
            TRACING_INFO(kTargetName,
                         std::pair{std::string{"flush_error"}, std::string{flush_result.error().Message()}});
        }
    }
};

/// @brief Flushes three times, then makes a flush fail with NaN.
///
/// Logs the files before the failed flush as "storage_before".
/// If set rejects NaN, logs "set_non_finite_error" and ends.
/// Logs the flush error as "flush_error" and the files after the flush as "storage_after".
/// Then for input "after_failure": "end" ends, "replace" sets "non_finite" to 4 and flushes again.
class FailedFlush final : public Scenario
{
  public:
    ~FailedFlush() final = default;

    std::string name() const final
    {
        return "failed_flush";
    }

    void run(const std::string& input) const final
    {
        const auto object{ParseInput(input)};
        const std::string after_failure{object.at("after_failure").As<std::string>().value().get()};
        const auto params{KvsParameters::FromValue(object)};
        const auto dir{params.dir.value()};
        auto kvs{KvsInstance(params)};

        // Successful flushes create the current storage and the snapshots.
        Check("set kept", kvs->SetValue("kept", KvsValue{1}));
        Check("set overwritten", kvs->SetValue("overwritten", KvsValue{1}));
        Check("set removed", kvs->SetValue("removed", KvsValue{1}));
        for (std::int32_t generation{1}; generation <= 3; ++generation)
        {
            Check("set generation", kvs->SetValue("generation", KvsValue{generation}));
            Check("flush", kvs->Flush());
        }
        TRACING_INFO(kTargetName, std::pair{std::string{"storage_before"}, StorageFingerprints(dir)});

        // Valid changes in the failed flush.
        Check("set overwritten", kvs->SetValue("overwritten", KvsValue{2}));
        Check("remove removed", kvs->RemoveKey("removed"));
        Check("set added", kvs->SetValue("added", KvsValue{3}));

        // NaN makes the flush fail.
        // comp_req__kvs__value_data_types requires set to reject NaN.
        const auto set_result{kvs->SetValue("non_finite", KvsValue{std::numeric_limits<double>::quiet_NaN()})};
        if (!set_result)
        {
            TRACING_INFO(kTargetName,
                         std::pair{std::string{"set_non_finite_error"}, std::string{set_result.error().Message()}});
            return;
        }

        const auto flush_result{kvs->Flush()};
        TRACING_INFO(kTargetName, std::pair{std::string{"storage_after"}, StorageFingerprints(dir)});
        if (flush_result)
        {
            TRACING_INFO(kTargetName, std::pair{std::string{"flush"}, std::string{"succeeded"}});
            return;
        }
        TRACING_INFO(kTargetName, std::pair{std::string{"flush_error"}, std::string{flush_result.error().Message()}});

        if (after_failure == "end")
        {
            return;
        }
        if (after_failure != "replace")
        {
            throw std::runtime_error{"Unknown after_failure: " + after_failure};
        }
        Check("set non_finite", kvs->SetValue("non_finite", KvsValue{4}));
        Check("flush after the failed flush", kvs->Flush());
    }
};

/// @brief Opens the KVS, logs every stored key with its I32 value, sets "written" to 2 and flushes.
///
/// Throws if the open, the set or the flush fails.
/// The message names the failed step and the error.
class SetAndFlush final : public Scenario
{
  public:
    ~SetAndFlush() final = default;

    std::string name() const final
    {
        return "set_and_flush";
    }

    void run(const std::string& input) const final
    {
        auto kvs{KvsInstance(KvsParameters::FromJson(input))};
        LogStoredValues(*kvs);
        Check("set written", kvs->SetValue("written", KvsValue{2}));
        Check("flush", kvs->Flush());
    }
};

/// @brief Flushes a one-character string, then a string of "large_value_bytes" characters.
///
/// Logs "small_flush_ok", true if the first flush succeeded.
/// Logs "large_flush", "ok" if the second flush succeeded, else the message of its error code.
class FlushStorageLimit final : public Scenario
{
  public:
    ~FlushStorageLimit() final = default;

    std::string name() const final
    {
        return "flush_storage_limit";
    }

    void run(const std::string& input) const final
    {
        const auto object{ParseInput(input)};
        const auto large_value_bytes{object.at("large_value_bytes").As<std::size_t>().value()};
        auto kvs{KvsInstance(KvsParameters::FromValue(object))};

        Check("set small", kvs->SetValue("small", KvsValue{"s"}));
        TRACING_INFO(kTargetName, std::pair{std::string{"small_flush_ok"}, kvs->Flush().has_value()});

        Check("set large", kvs->SetValue("large", KvsValue{std::string(large_value_bytes, 'l')}));
        const auto large_flush{kvs->Flush()};
        TRACING_INFO(
            kTargetName,
            std::pair{std::string{"large_flush"},
                      large_flush.has_value() ? std::string{"ok"} : std::string{large_flush.error().Message()}});
    }
};

ScenarioGroup::Ptr PersistencyGroup()
{
    return ScenarioGroup::Ptr{new ScenarioGroupImpl{"persistency",
                                                    {std::make_shared<ExplicitFlush>(),
                                                     std::make_shared<ExplicitSnapshotOperations>(),
                                                     std::make_shared<StoredValues>(),
                                                     std::make_shared<ValuesAfterRestore>(),
                                                     std::make_shared<ValuesAfterDiscard>(),
                                                     std::make_shared<FlushValueTypes>(),
                                                     std::make_shared<RecoverFromSnapshot>(),
                                                     std::make_shared<FailedFlush>(),
                                                     std::make_shared<SetAndFlush>(),
                                                     std::make_shared<FlushStorageLimit>()},
                                                    {}}};
}
