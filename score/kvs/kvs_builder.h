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
#ifndef SCORE_KVS_KVS_BUILDER_H
#define SCORE_KVS_KVS_BUILDER_H

#include "score/kvs/kvs.h"
#include <memory>
#include <optional>
#include <string>

namespace score::kvs
{

/// @brief Configures the open options of a KVS instance and builds a shared pointer to it.
class KvsBuilder final
{
  public:
    /// @brief Constructs a KvsBuilder for the given KVS instance.
    ///
    /// Build() lets a configuration-by-file entry override the builder options for the instance ID.
    /// The parser reads `KVS_CONFIG_PATH` or the fallback file `etc/kvs_config.json` in the current working
    /// directory.
    /// @note comp_req__kvs__constraints_priority
    ///
    /// @param instance_id Unique identifier for the KVS instance, in the range 0..kMaxInstanceCount - 1.
    explicit KvsBuilder(const InstanceId& instance_id) noexcept;

    /// @brief Specifies the slot whose data Build() loads as the current values.
    ///
    /// Index 0 (default) selects the current storage. Indices 1..SnapshotMaxCount() select a snapshot slot,
    /// e.g. to open the store when the current storage is corrupted; the next Flush() then replaces the current
    /// storage with the loaded data.
    /// Build() fails with `kInvalidSnapshotId` if the index is above the configured maximum, or if a snapshot slot
    /// (index >= 1) is free, also with KvsLoad::kOptional. With KvsLoad::kIgnored nothing is loaded and the index is
    /// not checked.
    /// @note comp_req__kvs__recovery_snapshot_restore
    ///
    /// @param snapshot_id Slot index in the range 0..SnapshotMaxCount().
    /// @return Reference to this builder (for chaining).
    KvsBuilder& Snapshot(const SnapshotId& snapshot_id) noexcept;

    /// @brief Specifies whether default values must be loaded.
    /// @param mode Whether default values are required, optional or ignored.
    /// @return Reference to this builder (for chaining).
    KvsBuilder& Defaults(const KvsDefaults& mode) noexcept;

    /// @brief Specifies whether KVS data must exist when opening the KVS.
    /// @param mode Whether KVS data is required, optional or ignored.
    /// @return Reference to this builder (for chaining).
    KvsBuilder& KvsLoad(const score::kvs::KvsLoad& mode) noexcept;

    /// @brief Specifies the directory where KVS files are stored.
    /// @param working_dir The directory path.
    /// Use "" or "." for the current directory.
    /// @return Reference to this builder (for chaining).
    KvsBuilder& WorkingDir(const std::string& working_dir) noexcept;

    /// @brief Specifies the directory from which the default values file is read.
    /// @note comp_req__kvs__default_storage_dir
    ///
    /// @param default_storage_dir The directory path.
    /// The default values file is only read from this directory, never written.
    /// When this option is not used, or is set to "", the working directory is used.
    /// @return Reference to this builder (for chaining).
    KvsBuilder& DefaultStorageDir(const std::string& default_storage_dir) noexcept;

    /// @brief Specifies the maximum storage size for the KVS in bytes.
    /// @param max_storage_bytes The maximum allowed total storage size in bytes.
    /// The limit applies to the files of this KVS instance only, not to other instances.
    /// When this option is not used, no storage limit is enforced.
    /// @return Reference to this builder (for chaining).
    KvsBuilder& MaxStorageBytes(const std::optional<size_t>& max_storage_bytes) noexcept;

    /// @brief Specifies the maximum number of snapshots the KVS maintains.
    ///
    /// The maximum number of snapshots is configurable per instance in the range 0..kMaxSnapshotsUpperBound.
    /// When this option is not used, kDefaultMaxSnapshots is applied.
    /// @note comp_req__kvs__snapshot_max_num_cfg
    ///
    /// @param max_count Maximum number of snapshots.
    /// Values above kMaxSnapshotsUpperBound are clamped to it by this call, which logs a warning.
    /// A value of 0 disables snapshot operations.
    /// Flush() still persists the current KVS data.
    /// @return Reference to this builder (for chaining).
    KvsBuilder& SnapshotMaxCount(const std::size_t max_count) noexcept;

    /// @brief Builds and opens the Kvs instance with the configured options.
    ///
    /// Before opening, the configuration-by-file entry of the instance ID is applied, if one exists.
    /// Each field set in that entry overrides the corresponding builder option (file > builder setter > default).
    /// The configuration file is `KVS_CONFIG_PATH` (a directory or a file), or otherwise
    /// `etc/kvs_config.json` relative to the current working directory (not the binary location) if it exists.
    /// The builder itself is not modified.
    /// @note comp_req__kvs__constraints_priority
    ///
    /// The instance ID is range-checked before the configuration file is read. The file is then read and applied on
    /// every Build() call; if the instance is already open, the resulting effective parameters are compared against
    /// the ones it was opened with. A later edit of the file is picked up by the next Build() of that instance ID,
    /// but is rejected as a mismatch unless it produces the same effective parameters as before.
    ///
    /// Builds for the same instance ID and effective parameters return the same object retained by the registry.
    /// An already-open instance is matched when its directories (`working_dir`, `default_storage_dir`) are equal
    /// after removing redundant "." and "/" parts, without resolving "..". After `Unregister()`, a later build
    /// creates a new object.
    ///
    /// @return The opened store on success, or an ErrorCode on failure:
    /// - `kFileNotFound` if `KVS_CONFIG_PATH` names a missing configuration file or directory.
    /// - `kKvsFileReadError` if the configuration file cannot be read.
    /// - `kJsonParserError` if the configuration file is not valid JSON.
    /// - `kInvalidConfiguration` if the configuration file is structurally or semantically invalid.
    /// - `kInvalidInstanceId` if the instance ID is not below `kMaxInstanceCount`.
    /// - `kInvalidSnapshotId` if the slot selected with Snapshot() is above the configured maximum or is a free
    ///   snapshot slot (not checked with KvsLoad::kIgnored).
    /// - `kInstanceParametersMismatch` if the instance is already open with different effective parameters.
    /// - `kKvsFileReadError` if a required defaults or KVS file cannot be read.
    /// - `kKvsHashFileReadError` if the hash file of an existing defaults or KVS file cannot be read.
    /// - `kValidationFailed` if a defaults or KVS file does not match its hash.
    /// - `kJsonParserError` if a defaults or KVS file is not a valid JSON object.
    /// - `kInvalidKey` if a defaults or KVS file contains an invalid key.
    /// - `kInvalidValueType` if a defaults or KVS file contains a value of an unsupported type.
    [[nodiscard]] score::Result<std::shared_ptr<Kvs>> Build() const noexcept;

  private:
    /// @brief Checks that the snapshot slot selected for loading is occupied (KVS file and hash file exist).
    ///
    /// Slot 0 (current storage) is not checked. Uses only the public Kvs::SnapshotExist().
    /// `kvs` must not be shared yet.
    /// @param kvs Store under construction.
    /// @param snapshot_id Slot selected with Snapshot().
    /// @return Nothing on success; `kInvalidSnapshotId` if the snapshot slot is free or out of range,
    /// `kPhysicalStorageFailure` if the existence of a file cannot be determined.
    static score::Result<void> CheckLoadSlotOccupied(const Kvs& kvs, const SnapshotId& snapshot_id) noexcept;

    /// Open parameters of the instance to build.
    KvsOpenParameters params_;
};

/// @brief Removes the instance registered under the given ID from the registry and destroys it.
///
/// Changes not flushed before the call are lost.
///
/// @param instance_id Identifier of the instance to remove.
/// @return Nothing on success, or an ErrorCode on failure:
/// - `kInvalidInstanceId` if the ID is out of range or no instance is registered under it.
/// - `kResourceBusy` if a pointer to the instance is held outside the registry.
[[nodiscard]] score::Result<void> Unregister(const InstanceId& instance_id) noexcept;

}  // namespace score::kvs

#endif  // SCORE_KVS_KVS_BUILDER_H
