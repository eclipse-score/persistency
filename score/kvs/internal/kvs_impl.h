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
#ifndef SCORE_KVS_INTERNAL_KVS_IMPL_H
#define SCORE_KVS_INTERNAL_KVS_IMPL_H

#include "score/filesystem/filesystem.h"
#include "score/json/json_parser.h"
#include "score/json/json_writer.h"
#include "score/kvs/kvs.h"
#include "score/kvs/kvs_types.h"
#include "score/kvs/kvs_value.h"
#include "score/result/result.h"
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace score::kvs
{

/// @brief File-based implementation of the Kvs interface.
class KvsImpl final : public Kvs
{
  public:
    /// @brief Constructs an empty KVS, call Load() before sharing it.
    /// @param params Open parameters of the instance.
    explicit KvsImpl(const KvsOpenParameters& params) noexcept;
    ~KvsImpl() noexcept override = default;

    KvsImpl(const KvsImpl&) = delete;
    KvsImpl(KvsImpl&&) = delete;
    KvsImpl& operator=(const KvsImpl&) = delete;
    KvsImpl& operator=(KvsImpl&&) = delete;

    /// @brief Loads the default and current values selected by the open parameters.
    ///
    /// Must be called once, before the instance is shared.
    /// The instance must be discarded if loading fails.
    ///
    /// @return Nothing on success, or an ErrorCode on failure.
    [[nodiscard]] score::Result<void> Load() noexcept;

    /// @brief Returns the parameters that have been used to open this instance.
    const KvsOpenParameters& OpenParameters() const noexcept;

    score::Result<void> Reset() noexcept override;
    score::Result<std::vector<std::string>> GetAllKeys() const noexcept override;
    score::Result<bool> KeyExists(const std::string_view key) const noexcept override;
    score::Result<KvsValue> GetValue(const std::string_view key) const noexcept override;
    score::Result<KvsValue> GetDefaultValue(const std::string_view key) const noexcept override;
    score::Result<void> SetValueToDefault(const std::string_view key) noexcept override;
    score::Result<bool> IsValueDefault(const std::string_view key) const noexcept override;
    score::Result<void> SetValue(const std::string_view key, const KvsValue& value) noexcept override;
    score::Result<void> RemoveKey(const std::string_view key) noexcept override;
    score::Result<void> RemoveAllKeys() noexcept override;
    score::Result<void> DiscardPendingChanges() noexcept override;
    score::Result<void> Flush() noexcept override;
    score::Result<size_t> SnapshotCount() const noexcept override;
    size_t SnapshotMaxCount() const noexcept override;
    score::Result<void> SnapshotRestore(const SnapshotId& snapshot_id) noexcept override;
    [[nodiscard]] score::Result<bool> SnapshotExist(const SnapshotId& snapshot_id) const noexcept override;
    score::Result<void> SnapshotCreate(const SnapshotId& snapshot_id) noexcept override;
    score::Result<void> SnapshotDelete(const SnapshotId& snapshot_id) noexcept override;
    score::Result<score::filesystem::Path> KvsFilePath(const SnapshotId& snapshot_id) const noexcept override;
    score::Result<score::filesystem::Path> HashFilePath(const SnapshotId& snapshot_id) const noexcept override;
    score::Result<size_t> GetStorageFileSize() const noexcept override;
    score::Result<size_t> CalculatePotentialSize() const noexcept override;

  private:
    /// @brief Counts the occupied snapshot slots 1..SnapshotMaxCount(). Caller must hold `mutex_`.
    score::Result<size_t> SnapshotCountInternal() const noexcept;

    /// @brief Parses JSON data into a map of key-value pairs.
    score::Result<KvsMap> ParseJsonData(const std::string& data) const noexcept;

    /// @brief Opens a JSON file, verifies its hash and returns its contents as a map of key-value pairs.
    score::Result<KvsMap> OpenJson(const score::filesystem::Path& prefix,
                                   const OpenJsonNeedFile need_file) const noexcept;

    /// @brief Checks that a snapshot slot index is in the range 1..SnapshotMaxCount().
    score::Result<void> ValidateSnapshotId(const SnapshotId& snapshot_id) const noexcept;

    /// @brief Checks whether a file exists, mapping a failed check to kPhysicalStorageFailure.
    score::Result<bool> FileExists(const score::filesystem::Path& path) const noexcept;

    /// @brief Checks whether both the KVS file and the hash file of a slot exist.
    /// Caller must hold `mutex_` and has validated the index.
    score::Result<bool> SnapshotExistInternal(const SnapshotId& snapshot_id) const noexcept;

    /// @brief Checks that a snapshot slot index is valid and that the slot is occupied. Caller must hold `mutex_`.
    score::Result<void> CheckSnapshotOccupied(const SnapshotId& snapshot_id) const noexcept;

    /// @brief Retrieves the path of an existing file of a slot (0..SnapshotMaxCount()). Caller must hold `mutex_`.
    /// @param snapshot_id Slot index, 0 is the current storage.
    /// @param suffix File suffix, kJsonSuffix or kHashSuffix.
    score::Result<score::filesystem::Path> SlotFilePath(const SnapshotId& snapshot_id,
                                                        const std::string_view suffix) const noexcept;

    /// @brief Retrieves the combined size of the KVS file and hash file of a slot (missing files count 0).
    /// @param snapshot_id Slot index, 0 is the current storage.
    score::Result<size_t> GetSlotFilesSize(const SnapshotId& snapshot_id) const noexcept;

    /// @brief Retrieves the size of a slot's files that a write replaces, for the storage limit check.
    ///
    /// Returns 0 without file system calls when no storage limit is configured.
    score::Result<size_t> GetQuotaReplacedSize(const SnapshotId& snapshot_id) const noexcept;

    /// @brief Writes the provided data to the JSON file and hash file of the given slot (0 is the current storage).
    score::Result<void> WriteJsonData(const std::string& buffer, const SnapshotId& snapshot_id) const noexcept;

    /// @brief Serializes the KVS and checks the projected total size against the storage limit.
    /// @param replaced_size Size of persisted files that the write replaces, excluded from the projected total.
    score::Result<std::string> SerializeAndCheck(const size_t replaced_size) const noexcept;

    /// @brief Retrieves the current storage size of all persisted files (defaults, current storage and snapshots).
    score::Result<size_t> GetCurrentStorageSize() const noexcept;

    /// Parameters that have been used to open this instance.
    const KvsOpenParameters params_;

    /// Protects the instance state.
    mutable std::mutex mutex_;

    /// Values in the current snapshot.
    KvsMap current_values_;

    /// Default values loaded for this store.
    KvsMap default_values_;

    /// Prefix used to construct this store's file paths.
    score::filesystem::Path filename_prefix_;

    /// Prefix of this store's default-values files ("<default_storage_dir>/kvs_<instance_id>_default").
    score::filesystem::Path default_filename_prefix_;

    /// Filesystem handler for file operations.
    std::unique_ptr<score::filesystem::Filesystem> filesystem_;

    /// JSON parser for reading KVS data.
    std::unique_ptr<score::json::IJsonParser> parser_;

    /// JSON writer for writing KVS data.
    std::unique_ptr<score::json::IJsonWriter> writer_;
};

}  // namespace score::kvs

#endif  // SCORE_KVS_INTERNAL_KVS_IMPL_H
