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
#ifndef SCORE_KVS_KVS_H
#define SCORE_KVS_KVS_H

#include "score/filesystem/filesystem.h"
#include "score/json/json_parser.h"
#include "score/json/json_writer.h"
#include "score/kvs/error.h"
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
/// @brief Persistent key-value store (KVS) instance.
///
/// A KVS instance holds key-value pairs and read-only default values in memory.
/// It persists its data on `Flush()` and keeps a configurable number of snapshots.
/// Access default values with `GetDefaultValue()`.
/// Operations on a valid instance are thread-safe.
/// A `Kvs` object itself cannot be copied or moved.
///
/// Shared state:
/// Matching builds for an instance ID return shared pointers to the same `Kvs` object.
/// A change made through any pointer, including a pending one, is immediately visible through all others.
/// `Reset()`, `RemoveAllKeys()`, `DiscardPendingChanges()`, `SnapshotRestore()` and `Flush()` act on the shared object.
/// The registry keeps the object until `Unregister()` from kvs_builder.h is called or the process exits.
///
/// Opening:
/// Shared pointers are obtained with `KvsBuilder::Build()`.
/// The first build of an instance ID loads its data from disk.
/// Later builds reuse the registered object without reading the files again.
/// Each build applies the configuration-by-file entry (if any) to its builder options.
/// A later build whose effective options differ fails with `kInstanceParametersMismatch`.
///
/// @todo(https://github.com/eclipse-score/persistency/issues/620): Introduce a public KVS interface.
/// Make Kvs its hidden implementation and remove the temporary KvsBuilder friendship.
class Kvs final
{
    /// @brief Temporarily allows the builder to construct Kvs and load its private state before registration.
    friend class KvsBuilder;

    /// @brief Constructs an empty KVS for initialization by KvsBuilder.
    /// @param params Open parameters of the instance.
    explicit Kvs(const KvsOpenParameters& params) noexcept;

  public:
    Kvs(const Kvs&) = delete;
    Kvs(Kvs&&) = delete;
    Kvs& operator=(const Kvs&) = delete;
    Kvs& operator=(Kvs&&) = delete;

    /// @brief Resets the key-value store to its initial state.
    /// @return Nothing on success, or an ErrorCode on failure.
    score::Result<void> Reset() noexcept;

    /// @brief Retrieves all keys stored in the key-value store.
    ///
    /// It only retrieves the written keys, no default keys are returned.
    ///
    /// @return All written keys on success, or an ErrorCode on failure.
    score::Result<std::vector<std::string>> GetAllKeys() const noexcept;

    /// @brief Checks if a key exists in the key-value store.
    ///
    /// If the key was never written it will always return false, even if a default value for the key is available.
    ///
    /// @param key The key to check for existence.
    /// @return `true` if the key exists and `false` if it does not on success, or an ErrorCode on failure.
    score::Result<bool> KeyExists(const std::string_view key) const noexcept;

    /// @brief Retrieves the value associated with the specified key from the key-value store.
    /// @param key The key for which the value is to be retrieved.
    /// @return The retrieved value on success, or an ErrorCode on failure.
    score::Result<KvsValue> GetValue(const std::string_view key) const noexcept;

    /// @brief Retrieves the default value associated with the specified key.
    ///
    /// If the key has a default value, the corresponding value is returned.
    /// Otherwise, an error code is provided to indicate the failure reason.
    ///
    /// @param key The key for which the default value is to be retrieved.
    /// @return The default value on success, or an ErrorCode on failure.
    score::Result<KvsValue> GetDefaultValue(const std::string_view key) const noexcept;

    /// @brief Sets a specified key to its default value.
    ///
    /// If no default value is available, it returns an ErrorCode.
    ///
    /// @param key The key to be set to its default value.
    /// @return Nothing on success, or an ErrorCode on failure.
    score::Result<void> SetValueToDefault(const std::string_view key) noexcept;

    /// @brief Checks if the specified key wasn't set yet and uses its default value.
    /// @param key The key to check.
    /// @return `true` if the key uses its default value on success, or an ErrorCode on failure.
    score::Result<bool> IsValueDefault(const std::string_view key) const noexcept;

    /// @brief Stores a key-value pair in the key-value store.
    ///
    /// The key length is limited to kMaxKeyLengthBytes (32) bytes.
    /// @note comp_req__kvs__key_length
    ///
    /// @param key The key associated with the value to be stored.
    /// @param value The value to be stored.
    /// @return Nothing on success, ErrorCode::kInvalidKey if the key is not valid, or another ErrorCode on failure.
    score::Result<void> SetValue(const std::string_view key, const KvsValue& value) noexcept;

    /// @brief Removes a key-value pair from the store based on the specified key.
    /// @param key The key of the key-value pair to be removed.
    /// @return Nothing on success, or an ErrorCode on failure.
    score::Result<void> RemoveKey(const std::string_view key) noexcept;

    /// @brief Removes all key-value pairs from the store.
    /// @return Nothing on success, or an ErrorCode on failure.
    score::Result<void> RemoveAllKeys() noexcept;

    /// @brief Discards all pending changes to the key-value store.
    ///
    /// Reloads the key-value pairs from storage, dropping every change since the last successful `Flush()`.
    /// If `Flush()` was never called, it drops every change since the KVS was built.
    /// Default values are not affected, since they are read-only for this instance.
    /// A store that was opened without an existing KVS file and never flushed discards to empty.
    ///
    /// @return Nothing on success, or an ErrorCode on failure.
    /// Re-reading persisted data can also fail with `kKvsHashFileReadError`, `kValidationFailed` or `kJsonParserError`.
    score::Result<void> DiscardPendingChanges() noexcept;

    /// @brief Flushes the key-value store, writing all pending changes to the underlying storage.
    /// @return Nothing on success, or an ErrorCode on failure.
    score::Result<void> Flush() noexcept;

    /// @brief Retrieves the number of occupied snapshot slots.
    ///
    /// Counts the slots 1..SnapshotMaxCount() whose KVS file and hash file both exist.
    /// Free slots may lie between occupied ones. The current storage (slot 0) and slots with only one of the
    /// two files are not counted.
    ///
    /// @return The number of occupied snapshot slots on success.
    /// `kPhysicalStorageFailure` if the existence of a file cannot be determined.
    /// @note comp_req__kvs__snapshot_id_api, comp_req__kvs__snapshot_max_num_cfg
    score::Result<size_t> SnapshotCount() const noexcept;

    /// @brief Retrieves the maximum number of snapshots that can be stored.
    ///
    /// The limit is configured per instance via KvsBuilder::SnapshotMaxCount().
    /// It defaults to kDefaultMaxSnapshots and never exceeds kMaxSnapshotsUpperBound.
    ///
    /// @return The maximum number of snapshots.
    size_t SnapshotMaxCount() const noexcept;

    /// @brief Restores the in-memory values from the snapshot in the slot selected by index.
    ///
    /// Only the in-memory values are replaced; no file is written. Call Flush() to persist the restored state.
    /// On failure the in-memory values are not changed.
    ///
    /// @param snapshot_id One-based snapshot slot index in the range 1..SnapshotMaxCount().
    /// @return Nothing on success.
    /// `kInvalidSnapshotId` if the index is 0 or above SnapshotMaxCount(), or if the slot is free
    /// (KVS file or hash file missing).
    /// `kPhysicalStorageFailure` if the existence of the slot files cannot be determined.
    /// `kKvsFileReadError`, `kKvsHashFileReadError`, `kValidationFailed` or a parse error if the snapshot
    /// cannot be read, fails hash validation or cannot be parsed.
    /// @note comp_req__kvs__snapshot_restore_api, comp_req__kvs__snapshot_slot_index_vali,
    /// comp_req__kvs__recovery_snapshot_restore
    score::Result<void> SnapshotRestore(const SnapshotId& snapshot_id) noexcept;

    /// @brief Checks whether the snapshot slot selected by index is occupied.
    ///
    /// A slot is occupied only if both its KVS file and its hash file exist.
    ///
    /// @param snapshot_id One-based snapshot slot index in the range 1..SnapshotMaxCount().
    /// @return `true` if the snapshot exists and `false` if the slot is free on success.
    /// `kInvalidSnapshotId` if the index is 0 or above SnapshotMaxCount().
    /// `kPhysicalStorageFailure` if the existence of a file cannot be determined.
    /// @note comp_req__kvs__snapshot_slot_free_api, comp_req__kvs__snapshot_slot_index_vali
    [[nodiscard]] score::Result<bool> SnapshotExist(const SnapshotId& snapshot_id) const noexcept;

    /// @brief Creates a snapshot of the in-memory values in the snapshot slot selected by index.
    ///
    /// The in-memory values are written including changes that have not been flushed.
    /// An existing snapshot in the slot is overwritten, otherwise a new one is created.
    /// The KVS file and its hash file are written; the current storage (slot 0) is not changed.
    ///
    /// @param snapshot_id One-based snapshot slot index in the range 1..SnapshotMaxCount().
    /// @return Nothing on success.
    /// `kInvalidSnapshotId` if the index is 0 or above SnapshotMaxCount().
    /// `kOutOfStorageSpace` if the configured storage limit would be exceeded.
    /// `kPhysicalStorageFailure` if the files cannot be written.
    /// Another ErrorCode for other failures (e.g. serialization).
    /// @note comp_req__kvs__snapshot_create_api, comp_req__kvs__snapshot_create, comp_req__kvs__snapshot_overwrite,
    /// comp_req__kvs__snapshot_source, comp_req__kvs__snapshot_slot_index_vali
    score::Result<void> SnapshotCreate(const SnapshotId& snapshot_id) noexcept;

    /// @brief Deletes the snapshot in the snapshot slot selected by index.
    ///
    /// The KVS file and its hash file are removed. If only one of them exists, it is removed as well.
    /// The current storage (slot 0) and the in-memory values are not changed.
    ///
    /// @param snapshot_id One-based snapshot slot index in the range 1..SnapshotMaxCount().
    /// @return Nothing on success.
    /// `kInvalidSnapshotId` if the index is 0 or above SnapshotMaxCount(), or if the slot is free.
    /// `kPhysicalStorageFailure` if a file cannot be checked or removed, or the removal cannot be synced.
    /// @note comp_req__kvs__snapshot_remove_api, comp_req__kvs__snapshot_slot_index_vali,
    /// comp_req__kvs__explicit_snapshot_operations
    score::Result<void> SnapshotDelete(const SnapshotId& snapshot_id) noexcept;

    /// @brief Retrieves the path of the KVS file of a slot.
    ///
    /// Index 0 selects the current storage; indices 1..SnapshotMaxCount() select snapshot slots.
    ///
    /// @param snapshot_id Slot index in the range 0..SnapshotMaxCount().
    /// @return The path of the existing KVS file on success.
    /// `kInvalidSnapshotId` if the index is above SnapshotMaxCount().
    /// `kFileNotFound` if the file does not exist.
    /// `kPhysicalStorageFailure` if the existence of the file cannot be determined.
    score::Result<score::filesystem::Path> KvsFilePath(const SnapshotId& snapshot_id) const noexcept;

    /// @brief Retrieves the path of the hash file of a slot.
    ///
    /// The hash file stores integrity information for the KVS file of the slot.
    /// Index 0 selects the current storage; indices 1..SnapshotMaxCount() select snapshot slots.
    ///
    /// @param snapshot_id Slot index in the range 0..SnapshotMaxCount().
    /// @return The path of the existing hash file on success.
    /// `kInvalidSnapshotId` if the index is above SnapshotMaxCount().
    /// `kFileNotFound` if the file does not exist.
    /// `kPhysicalStorageFailure` if the existence of the file cannot be determined.
    score::Result<score::filesystem::Path> HashFilePath(const SnapshotId& snapshot_id) const noexcept;

    /// @brief Retrieves the size of the persisted key-value store on disk.
    ///
    /// Returns the combined size in bytes of the current KVS data file and its hash file (snapshot 0).
    /// Snapshot files and the defaults files are not included.
    /// The size is read from storage, so it reflects the last successful `Flush()` and not pending in-memory changes.
    /// A missing file counts as 0 bytes, so a store that was never flushed reports 0 instead of an error.
    ///
    /// @return The combined size of both files in bytes on success.
    /// `ErrorCode::kPhysicalStorageFailure` if a file exists but its size cannot be determined.
    score::Result<size_t> GetStorageFileSize() const noexcept;

    /// @brief Performs a 'dry run' to check if flushing the in-memory store would exceed the storage limit.
    ///
    /// This function serializes the key-value data to a temporary buffer and calculates the potential total size.
    /// It checks this size against the configured `max_storage_bytes` limit.
    ///
    /// @return The estimated total size that the KVS would occupy after a flush on success.
    /// `kOutOfStorageSpace` if the limit would be exceeded.
    /// Another ErrorCode for other failures (e.g. serialization).
    score::Result<size_t> CalculatePotentialSize() const noexcept;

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

#endif  // SCORE_KVS_KVS_H
