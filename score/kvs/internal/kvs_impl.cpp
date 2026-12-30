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

#include "score/kvs/internal/kvs_impl.h"

#include "score/kvs/internal/kvs_constants.h"
#include "score/kvs/internal/kvs_helper.h"
#include "score/kvs/internal/logger.h"
#include "score/os/errno.h"
#include "score/os/fcntl.h"
#include "score/os/stat.h"
#include "score/os/stdio.h"
#include "score/os/unistd.h"
#include "score/utility.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

namespace score::kvs
{

namespace
{
/// @brief Size of a snapshot hash file in bytes (Adler-32 checksum).
constexpr size_t kHashFileSize{kHashSize};

/// @brief Permissions of KVS JSON and hash files: 0640.
constexpr score::os::Stat::Mode kKvsFileMode{score::os::Stat::Mode::kReadUser | score::os::Stat::Mode::kWriteUser |
                                             score::os::Stat::Mode::kReadGroup};

/// @brief Permissions of KVS working directories created by the KVS: 01750 (sticky bit set).
constexpr score::os::Stat::Mode kWorkingDirMode{score::os::Stat::Mode::kReadWriteExecUser |
                                                score::os::Stat::Mode::kReadGroup | score::os::Stat::Mode::kExecGroup |
                                                score::os::Stat::Mode::kSticky};

/*
 * input:    params - open parameters with working directory and instance id.
 * behavior: Builds "<working_dir>/kvs_<instance_id>"; an empty working directory means "./".
 * output:   File prefix of the instance; slot files append "_<slot>.json" / "_<slot>.hash".
 */
score::filesystem::Path BuildFilenamePrefix(const KvsOpenParameters& params) noexcept
{
    const std::string directory{params.working_dir.empty() ? std::string{"./"} : params.working_dir};
    const score::filesystem::Path base_path{directory};
    return base_path / (std::string{kFilenamePrefix} + std::to_string(params.instance_id));
}

/*
 * input:    current_size - total size in bytes of all currently persisted KVS files; replaced_size - size in bytes
 *           of the subset of those files that the pending write overwrites; buffer_size - size in bytes of the new
 *           JSON data to be written.
 * behavior: Projects the total persisted size after the write: current_size minus replaced_size (clamped to 0
 *           instead of wrapping around if replaced_size were ever larger, which does not happen for a single
 *           process, since the replaced files are always part of current_size) plus buffer_size plus the new
 *           hash file size. Logs a warning if the clamp is applied.
 * output:   projected total size in bytes.
 */
size_t ProjectStorageSize(const size_t current_size, const size_t replaced_size, const size_t buffer_size) noexcept
{
    size_t remaining{0U};
    if (replaced_size > current_size)
    {
        GetLogger().LogWarn() << "replaced_size exceeds current_size, clamping to 0" << replaced_size << current_size;
    }
    else
    {
        remaining = current_size - replaced_size;
    }

    return remaining + buffer_size + kHashFileSize;
}

/// @brief Checks that a character is printable ASCII (0x20 - 0x7E).
bool IsPrintableAscii(const char c) noexcept
{
    const auto code{std::char_traits<char>::to_int_type(c)};
    return (code >= 0x20) && (code <= 0x7E);
}

/// @brief Checks that a key is valid.
///
/// A valid key:
/// - is 1 to kMaxKeyLengthBytes bytes long,
/// - consists solely of printable ASCII characters (0x20 - 0x7E).
bool IsKeyValid(const std::string_view key) noexcept
{
    // comp_req__kvs__key_length: disallow empty keys and keys too long.
    if (key.empty() || (key.length() > kMaxKeyLengthBytes))
    {
        return false;
    }

    // comp_req__kvs__key_naming: check for allowed characters.
    // comp_req__kvs__key_encoding: allowed characters enforce encoding.
    return std::all_of(key.cbegin(), key.cend(), IsPrintableAscii);
}

/// @brief Returns the path of the temporary file a KVS file is written to before it replaces the KVS file.
score::filesystem::Path TempFilePath(const score::filesystem::Path& path) noexcept
{
    return score::filesystem::Path{path.Native() + std::string{kTempSuffix}};
}

/// @brief Removes a file.
///
/// A missing file is not an error.
bool RemoveIfExists(const score::filesystem::Path& path) noexcept
{
    const auto result{score::os::Unistd::instance().unlink(path.CStr())};
    if (!result.has_value() && (result.error() != score::os::Error::Code::kNoSuchFileOrDirectory))
    {
        GetLogger().LogError() << "Failed to remove file" << path;
        return false;
    }
    return true;
}

/// @brief Retrieves the size of one file in bytes.
///
/// A missing file counts as 0 bytes.
score::Result<size_t> GetFileSize(const score::filesystem::Path& file_path,
                                  const score::filesystem::IStandardFilesystem& filesystem) noexcept
{
    score::os::StatBuffer stat_buffer{};
    const auto stat_result{score::os::Stat::instance().stat(file_path.CStr(), stat_buffer)};
    if (!stat_result)
    {
        if (stat_result.error() == score::os::Error::Code::kNoSuchFileOrDirectory)
        {
            return 0UL;
        }

        GetLogger().LogError() << "Error: Could not get size of file" << file_path << ":"
                               << stat_result.error().ToString();
        return score::MakeUnexpected(ErrorCode::kPhysicalStorageFailure);
    }

    const auto is_regular_file{filesystem.IsRegularFile(file_path)};
    // codeql::misra_deviation_next_line(kvs-bool-ref-load)
    if (!is_regular_file || !*is_regular_file || (stat_buffer.st_size < 0))
    {
        GetLogger().LogError() << "Error: Could not get size of regular file" << file_path;
        return score::MakeUnexpected(ErrorCode::kPhysicalStorageFailure);
    }

    return static_cast<size_t>(stat_buffer.st_size);
}

/// @brief Writes data to the temporary file of a KVS file and ensures it reaches physical storage.
///
/// The live file is not touched, it is replaced by CommitTempFile() once the data is on storage.
score::Result<void> WriteTempFile(const score::filesystem::Path& path,
                                  const void* data,
                                  const std::size_t size) noexcept
{
    const score::os::Unistd& unistd{score::os::Unistd::instance()};
    const score::filesystem::Path tmp_path{TempFilePath(path)};

    // Remove a temporary file left behind by an interrupted write.
    if (!RemoveIfExists(tmp_path))
    {
        return score::MakeUnexpected(ErrorCode::kPhysicalStorageFailure);
    }

    // Create a new file: the mode is applied on creation and a file planted at the path is never opened.
    using Open = score::os::Fcntl::Open;
    const auto open_result{score::os::Fcntl::instance().open(
        tmp_path.CStr(), Open::kWriteOnly | Open::kCreate | Open::kExclusive | Open::kCloseOnExec, kKvsFileMode)};
    if (!open_result.has_value())
    {
        GetLogger().LogError() << "Failed to open file" << tmp_path;
        return score::MakeUnexpected(ErrorCode::kPhysicalStorageFailure);
    }
    const std::int32_t fd{*open_result};

    // Close and remove the temporary file on failure.
    const auto discard = [&unistd, &tmp_path, fd]() {
        score::cpp::ignore = unistd.close(fd);
        // codeql::misra_deviation_next_line(kvs-bool-ref-binding)
        score::cpp::ignore = RemoveIfExists(tmp_path);
        return score::MakeUnexpected(ErrorCode::kPhysicalStorageFailure);
    };

    // Set the mode on the open file, the mode given on creation is restricted by umask.
    if (!score::os::Stat::instance().fchmod(fd, kKvsFileMode).has_value())
    {
        GetLogger().LogError() << "Failed to set file permissions" << tmp_path;
        return discard();
    }

    // codeql::misra_deviation_next_line(kvs-write-byte-pointer)
    const auto* bytes{static_cast<const std::uint8_t*>(data)};
    std::size_t written{0U};
    while (written < size)
    {
        const auto write_result{unistd.write(fd, bytes + written, size - written)};
        if (write_result.has_value() && (*write_result > 0))
        {
            written += static_cast<std::size_t>(*write_result);
        }
        else if (write_result.has_value() ||
                 (write_result.error() != score::os::Error::Code::kOperationWasInterruptedBySignal))
        {
            GetLogger().LogError() << "Failed to write to file" << tmp_path;
            return discard();
        }
        else
        {
            // The write was interrupted by a signal before any data was written, so it is retried.
        }
    }

    // Request the OS to commit the data from its buffers to physical storage.
    if (!unistd.fdatasync(fd).has_value())
    {
        GetLogger().LogError() << "Failed to sync file" << tmp_path;
        return discard();
    }

    if (!unistd.close(fd).has_value())
    {
        GetLogger().LogError() << "Failed to close file" << tmp_path;
        // codeql::misra_deviation_next_line(kvs-bool-ref-binding)
        score::cpp::ignore = RemoveIfExists(tmp_path);
        return score::MakeUnexpected(ErrorCode::kPhysicalStorageFailure);
    }

    return {};
}

/// @brief Replaces a KVS file with its temporary file.
///
/// The rename is atomic, the file is either old or new.
score::Result<void> CommitTempFile(const score::filesystem::Path& path) noexcept
{
    const score::filesystem::Path tmp_path{TempFilePath(path)};
    if (!score::os::Stdio::instance().rename(tmp_path.CStr(), path.CStr()).has_value())
    {
        GetLogger().LogError() << "Failed to replace file" << path;
        // codeql::misra_deviation_next_line(kvs-bool-ref-binding)
        score::cpp::ignore = RemoveIfExists(tmp_path);
        return score::MakeUnexpected(ErrorCode::kPhysicalStorageFailure);
    }

    return {};
}
}  // namespace

score::Result<void> KvsImpl::Reset() noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};

    current_values_.clear();
    return {};
}

score::Result<std::vector<std::string>> KvsImpl::GetAllKeys() const noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};

    std::vector<std::string> keys;
    keys.reserve(current_values_.size());
    for (const auto& entry : current_values_)
    {
        score::cpp::ignore = keys.emplace_back(entry.first);
    }
    return keys;
}

score::Result<bool> KvsImpl::KeyExists(const std::string_view key) const noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};

    // unordered_map find() needs string and doesn't work with string_view.
    // C++20 heterogeneous lookup would avoid the copy (applies to more functions).
    // codeql::misra_deviation_next_line(kvs-bool-ref-binding)
    return current_values_.find(std::string(key)) != current_values_.end();
}

score::Result<KvsValue> KvsImpl::GetValue(const std::string_view key) const noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};

    const auto search{current_values_.find(std::string(key))};
    if (search == current_values_.end())
    {
        GetLogger().LogError() << "Key not found" << key;
        return score::MakeUnexpected(ErrorCode::kKeyNotFound);
    }
    return search->second;
}

score::Result<KvsValue> KvsImpl::GetDefaultValue(const std::string_view key) const noexcept
{
    const auto search{default_values_.find(std::string(key))};
    if (search == default_values_.end())
    {
        GetLogger().LogError() << "Key not found" << key;
        return score::MakeUnexpected(ErrorCode::kKeyNotFound);
    }
    return search->second;
}

score::Result<void> KvsImpl::SetValueToDefault(const std::string_view key) noexcept
{
    // Validate key.
    if (!IsKeyValid(key))
    {
        GetLogger().LogError() << "Provided key is not valid" << key;
        return score::MakeUnexpected(ErrorCode::kInvalidKey);
    }

    // Get a default value.
    auto default_value_result{GetDefaultValue(key)};
    if (!default_value_result.has_value())
    {
        return score::MakeUnexpected(static_cast<ErrorCode>(*default_value_result.error()));
    }

    // Set value.
    std::lock_guard<std::mutex> lock{mutex_};

    score::cpp::ignore = current_values_.insert_or_assign(std::string(key), std::move(*default_value_result));
    return {};
}

score::Result<bool> KvsImpl::IsValueDefault(const std::string_view key) const noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};

    const std::string key_str{key};
    if (current_values_.find(key_str) != current_values_.end())
    {
        // codeql::misra_deviation_next_line(kvs-bool-ref-binding)
        return false;
    }
    else if (default_values_.find(key_str) != default_values_.end())
    {
        // codeql::misra_deviation_next_line(kvs-bool-ref-binding)
        return true;
    }
    else
    {
        GetLogger().LogError() << "Key not found" << key;
        return score::MakeUnexpected(ErrorCode::kKeyNotFound);
    }
}

score::Result<void> KvsImpl::SetValue(const std::string_view key, const KvsValue& value) noexcept
{
    // Validate key.
    if (!IsKeyValid(key))
    {
        GetLogger().LogError() << "Provided key is not valid" << key;
        return score::MakeUnexpected(ErrorCode::kInvalidKey);
    }

    // Validate value.
    if (!HasUniqueKeys(value))
    {
        GetLogger().LogError() << "Provided value has duplicate object keys" << key;
        return score::MakeUnexpected(ErrorCode::kInvalidValueType);
    }

    std::lock_guard<std::mutex> lock{mutex_};

    score::cpp::ignore = current_values_.insert_or_assign(std::string(key), value);
    return {};
}

score::Result<void> KvsImpl::RemoveKey(const std::string_view key) noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};

    if (current_values_.erase(std::string(key)) == 0U)
    {
        GetLogger().LogError() << "Key not found" << key;
        return score::MakeUnexpected(ErrorCode::kKeyNotFound);
    }
    return {};
}

score::Result<void> KvsImpl::RemoveAllKeys() noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};

    current_values_.clear();
    return {};
}

score::Result<void> KvsImpl::DiscardPendingChanges() noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};

    // Snapshot 0 is the current persisted state: written by Flush().
    const score::filesystem::Path kvs_path{filename_prefix_.Native() + std::string{kSnapshotSeparator} + "0"};

    // Optional: a KVS built without an existing file and never flushed discards to empty.
    auto data_result{OpenJson(kvs_path, OpenJsonNeedFile::kOptional)};
    if (!data_result)
    {
        return score::MakeUnexpected(static_cast<ErrorCode>(*data_result.error()));
    }

    current_values_ = std::move(*data_result);
    return {};
}

/*
 * input:    none.
 * behavior: Serializes the in-memory values and checks the storage limit, excluding the current storage files
 *           (slot 0) that the flush overwrites. Then writes the KVS file and hash file of slot 0 atomically.
 *           Snapshot slots are not changed.
 * output:   void on success; kOutOfStorageSpace if the storage limit would be exceeded,
 *           kPhysicalStorageFailure or a serialization error otherwise.
 */
score::Result<void> KvsImpl::Flush() noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};

    // The flush overwrites slot 0, so its existing files don't count towards the limit.
    const auto replaced_size_res{GetQuotaReplacedSize(SnapshotId{0U})};
    if (!replaced_size_res)
    {
        return score::MakeUnexpected<void>(replaced_size_res.error());
    }

    auto result{SerializeAndCheck(*replaced_size_res)};
    if (!result)
    {
        return score::MakeUnexpected<void>(result.error());
    }

    return WriteJsonData(*result, SnapshotId{0U});
}

score::Result<size_t> KvsImpl::SnapshotCount() const noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};
    return SnapshotCountInternal();
}

/*
 * input:    none; caller holds mutex_.
 * behavior: Checks every snapshot slot 1..SnapshotMaxCount() and counts the occupied ones (KVS file and hash file
 *           both exist). Free slots in between do not stop the count. The current storage (slot 0) and slots with
 *           only one of the two files are not counted. With a maximum of 0 no slot is checked.
 * output:   number of occupied snapshot slots; kPhysicalStorageFailure if a file existence check fails.
 */
score::Result<size_t> KvsImpl::SnapshotCountInternal() const noexcept
{
    size_t count{0U};
    for (size_t index{1U}; index <= params_.snapshot_count_limit; ++index)
    {
        const auto exists_res{SnapshotExistInternal(SnapshotId{index})};
        if (!exists_res)
        {
            return score::MakeUnexpected<size_t>(exists_res.error());
        }
        // codeql::misra_deviation_next_line(kvs-bool-ref-load)
        if (*exists_res)
        {
            ++count;
        }
    }

    return count;
}

size_t KvsImpl::SnapshotMaxCount() const noexcept
{
    return params_.snapshot_count_limit;
}

/*
 * input:    snapshot_id - one-based snapshot slot index.
 * behavior: Validates the index, requires both the KVS file and the hash file of the slot, then loads the slot
 *           with hash validation and replaces the in-memory values. No file is written; on any error the
 *           in-memory values are not changed.
 * output:   void on success; kInvalidSnapshotId for an invalid index or a free slot,
 *           kPhysicalStorageFailure if an existence check fails, or the read/hash/parse error of the slot.
 */
score::Result<void> KvsImpl::SnapshotRestore(const SnapshotId& snapshot_id) noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};

    const auto occupied_res{CheckSnapshotOccupied(snapshot_id)};
    if (!occupied_res)
    {
        return occupied_res;
    }

    const score::filesystem::Path restore_path{filename_prefix_.Native() + std::string{kSnapshotSeparator} +
                                               std::to_string(snapshot_id.id)};
    auto data_result{OpenJson(restore_path, OpenJsonNeedFile::kRequired)};
    if (!data_result)
    {
        return score::MakeUnexpected(static_cast<ErrorCode>(*data_result.error()));
    }

    current_values_ = std::move(*data_result);
    return {};
}

/*
 * input:    snapshot_id - one-based snapshot slot index.
 * behavior: Rejects an invalid index (comp_req__kvs__snapshot_slot_index_vali),
 *           then checks that both the KVS file and the hash file of the slot exist.
 * output:   true if both files exist, false otherwise; kInvalidSnapshotId for an invalid index,
 *           kPhysicalStorageFailure if a file existence check fails.
 */
score::Result<bool> KvsImpl::SnapshotExist(const SnapshotId& snapshot_id) const noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};

    const auto valid_res{ValidateSnapshotId(snapshot_id)};
    if (!valid_res)
    {
        return score::MakeUnexpected<bool>(valid_res.error());
    }

    return SnapshotExistInternal(snapshot_id);
}

/*
 * input:    snapshot_id - one-based snapshot slot index; caller holds mutex_.
 * behavior: Validates the index and requires both the KVS file and the hash file of the slot.
 * output:   void if the slot is occupied; kInvalidSnapshotId for an invalid index or a free slot,
 *           kPhysicalStorageFailure if an existence check fails.
 */
score::Result<void> KvsImpl::CheckSnapshotOccupied(const SnapshotId& snapshot_id) const noexcept
{
    const auto valid_res{ValidateSnapshotId(snapshot_id)};
    if (!valid_res)
    {
        return valid_res;
    }

    const auto exists_res{SnapshotExistInternal(snapshot_id)};
    if (!exists_res)
    {
        return score::MakeUnexpected<void>(exists_res.error());
    }
    // comp_req__kvs__snapshot_restore_api: restoring a free slot is an error.
    // codeql::misra_deviation_next_line(kvs-bool-ref-load)
    if (!*exists_res)
    {
        GetLogger().LogError() << "Snapshot slot is free" << snapshot_id.id;
        return score::MakeUnexpected(ErrorCode::kInvalidSnapshotId);
    }

    return {};
}

/*
 * input:    snapshot_id - snapshot slot index, already validated; caller holds mutex_.
 * behavior: Checks that both the KVS file and the hash file of the slot exist.
 * output:   true if both files exist, false otherwise; kPhysicalStorageFailure if an existence check fails.
 */
score::Result<bool> KvsImpl::SnapshotExistInternal(const SnapshotId& snapshot_id) const noexcept
{
    const std::string slot_prefix{filename_prefix_.Native() + std::string{kSnapshotSeparator} +
                                  std::to_string(snapshot_id.id)};
    const std::array<score::filesystem::Path, 2> paths{score::filesystem::Path{slot_prefix + std::string{kJsonSuffix}},
                                                       score::filesystem::Path{slot_prefix + std::string{kHashSuffix}}};

    for (const auto& path : paths)
    {
        const auto exists_res{FileExists(path)};
        if (!exists_res)
        {
            return exists_res;
        }
        // codeql::misra_deviation_next_line(kvs-bool-ref-load)
        if (!*exists_res)
        {
            // codeql::misra_deviation_next_line(kvs-bool-ref-binding)
            return false;
        }
    }

    // codeql::misra_deviation_next_line(kvs-bool-ref-binding)
    return true;
}

/*
 * input:    snapshot_id - one-based snapshot slot index.
 * behavior: Validates the index, then removes the KVS file and the hash file of the slot (KVS file first) and
 *           syncs the directory. A slot with only one of the two files is cleaned up as well. The current storage
 *           (slot 0) and the in-memory values are not changed.
 * output:   void on success; kInvalidSnapshotId for an invalid index or when neither file exists,
 *           kPhysicalStorageFailure if an existence check, a removal or the directory sync fails.
 */
score::Result<void> KvsImpl::SnapshotDelete(const SnapshotId& snapshot_id) noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};

    const auto valid_res{ValidateSnapshotId(snapshot_id)};
    if (!valid_res)
    {
        return valid_res;
    }

    const std::string slot_prefix{filename_prefix_.Native() + std::string{kSnapshotSeparator} +
                                  std::to_string(snapshot_id.id)};
    // The KVS file is removed first: without it the slot already reads as free.
    const std::array<score::filesystem::Path, 2> paths{score::filesystem::Path{slot_prefix + std::string{kJsonSuffix}},
                                                       score::filesystem::Path{slot_prefix + std::string{kHashSuffix}}};

    bool any_exists{false};
    for (const auto& path : paths)
    {
        const auto exists_res{FileExists(path)};
        if (!exists_res)
        {
            return score::MakeUnexpected<void>(exists_res.error());
        }
        // codeql::misra_deviation_next_line(kvs-bool-ref-load)
        if (*exists_res)
        {
            any_exists = true;
        }
    }

    // comp_req__kvs__snapshot_remove_api: removing a free slot is an error.
    if (!any_exists)
    {
        GetLogger().LogError() << "Snapshot slot is free" << snapshot_id.id;
        return score::MakeUnexpected(ErrorCode::kInvalidSnapshotId);
    }

    for (const auto& path : paths)
    {
        if (!RemoveIfExists(path))
        {
            return score::MakeUnexpected(ErrorCode::kPhysicalStorageFailure);
        }
    }

    // Request the OS to commit the removals to physical storage.
    const score::filesystem::Path dir{paths.front().ParentPath()};
    if (!filesystem_->utils->SyncDirectory(dir).has_value())
    {
        GetLogger().LogError() << "Failed to sync directory" << dir;
        return score::MakeUnexpected(ErrorCode::kPhysicalStorageFailure);
    }

    return {};
}

/*
 * input:    path - file to check.
 * behavior: Checks whether the file exists; logs when the check itself fails.
 * output:   true if the file exists, false otherwise; kPhysicalStorageFailure if the check fails.
 */
score::Result<bool> KvsImpl::FileExists(const score::filesystem::Path& path) const noexcept
{
    const auto exists_res{filesystem_->standard->Exists(path)};
    if (!exists_res)
    {
        GetLogger().LogError() << "Failed to check if file exists" << path;
        return score::MakeUnexpected(ErrorCode::kPhysicalStorageFailure);
    }
    // codeql::misra_deviation_next_line(kvs-bool-ref-load)
    const bool exists{*exists_res};
    // codeql::misra_deviation_next_line(kvs-bool-ref-binding)
    return exists;
}

/*
 * input:    snapshot_id - one-based snapshot slot index.
 * behavior: Validates the index, serializes the in-memory values (including unflushed changes) and checks the
 *           storage limit, excluding the existing files of the slot that are overwritten. Then writes the KVS file
 *           and hash file of the slot atomically. The current storage (slot 0) is not changed.
 * output:   void on success; kInvalidSnapshotId for an invalid index, kOutOfStorageSpace if the storage limit would
 *           be exceeded, kPhysicalStorageFailure or a serialization error otherwise.
 */
score::Result<void> KvsImpl::SnapshotCreate(const SnapshotId& snapshot_id) noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};

    const auto valid_res{ValidateSnapshotId(snapshot_id)};
    if (!valid_res)
    {
        return valid_res;
    }

    // comp_req__kvs__snapshot_overwrite: the existing files of the slot are replaced, so they don't count.
    const auto replaced_size_res{GetQuotaReplacedSize(snapshot_id)};
    if (!replaced_size_res)
    {
        return score::MakeUnexpected<void>(replaced_size_res.error());
    }

    // comp_req__kvs__snapshot_source: the snapshot holds the in-memory values.
    auto buffer_res{SerializeAndCheck(*replaced_size_res)};
    if (!buffer_res)
    {
        return score::MakeUnexpected<void>(buffer_res.error());
    }

    return WriteJsonData(*buffer_res, snapshot_id);
}

/*
 * input:    snapshot_id - snapshot slot index to check.
 * behavior: Rejects index 0 (the current storage) and indices above the configured maximum. With a configured
 *           maximum of 0, every index is rejected (comp_req__kvs__snapshot_slot_index_vali). Caller must hold mutex_.
 * output:   void if the index is valid; kInvalidSnapshotId otherwise.
 */
score::Result<void> KvsImpl::ValidateSnapshotId(const SnapshotId& snapshot_id) const noexcept
{
    if ((snapshot_id.id == 0U) || (snapshot_id.id > params_.snapshot_count_limit))
    {
        GetLogger().LogError() << "Invalid snapshot ID" << snapshot_id.id;
        return score::MakeUnexpected(ErrorCode::kInvalidSnapshotId);
    }
    return {};
}

/*
 * input:    snapshot_id - slot index (0 is the current storage) that the following write overwrites.
 * behavior: Without a configured storage limit returns 0 without file system calls, as SerializeAndCheck() then
 *           measures nothing. Otherwise measures the existing files of the slot via GetSlotFilesSize().
 * output:   size in bytes to exclude from the storage limit check; kPhysicalStorageFailure if a size cannot be read.
 */
score::Result<size_t> KvsImpl::GetQuotaReplacedSize(const SnapshotId& snapshot_id) const noexcept
{
    if (!params_.storage_quota)
    {
        return 0U;
    }
    return GetSlotFilesSize(snapshot_id);
}

/*
 * input:    snapshot_id - slot index whose files are measured (0 is the current storage).
 * behavior: Sums the sizes of the KVS file and hash file of the slot; a missing file counts as 0 bytes.
 * output:   combined size in bytes; kPhysicalStorageFailure if an existing file's size cannot be determined.
 */
score::Result<size_t> KvsImpl::GetSlotFilesSize(const SnapshotId& snapshot_id) const noexcept
{
    const std::string slot_prefix{filename_prefix_.Native() + std::string{kSnapshotSeparator} +
                                  std::to_string(snapshot_id.id)};
    const std::array<std::string_view, 2> file_extensions{kJsonSuffix, kHashSuffix};

    size_t total_size{0U};
    for (const std::string_view extension : file_extensions)
    {
        const score::filesystem::Path file_path{slot_prefix + std::string{extension}};
        const auto size_res{GetFileSize(file_path, *filesystem_->standard)};
        if (!size_res)
        {
            return size_res;
        }
        total_size += *size_res;
    }
    return total_size;
}

/*
 * input:    snapshot_id - slot index, 0 is the current storage and 1..SnapshotMaxCount() are snapshot slots.
 * behavior: Locks the KVS and returns the path of the slot's KVS file via SlotFilePath().
 * output:   path of the existing KVS file; kInvalidSnapshotId if the index is above SnapshotMaxCount(),
 *           kFileNotFound if the file does not exist, kPhysicalStorageFailure if the existence check fails.
 */
score::Result<score::filesystem::Path> KvsImpl::KvsFilePath(const SnapshotId& snapshot_id) const noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};
    return SlotFilePath(snapshot_id, kJsonSuffix);
}

/*
 * input:    snapshot_id - slot index, 0 is the current storage and 1..SnapshotMaxCount() are snapshot slots.
 * behavior: Locks the KVS and returns the path of the slot's hash file via SlotFilePath().
 * output:   path of the existing hash file; kInvalidSnapshotId if the index is above SnapshotMaxCount(),
 *           kFileNotFound if the file does not exist, kPhysicalStorageFailure if the existence check fails.
 */
score::Result<score::filesystem::Path> KvsImpl::HashFilePath(const SnapshotId& snapshot_id) const noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};
    return SlotFilePath(snapshot_id, kHashSuffix);
}

/*
 * input:    snapshot_id - slot index (0 is the current storage); suffix - file suffix (kJsonSuffix or kHashSuffix).
 *           Caller holds mutex_.
 * behavior: Rejects indices above SnapshotMaxCount() (index 0 is accepted for the current storage), builds the
 *           file path of the slot and checks that the file exists.
 * output:   path of the existing file; kInvalidSnapshotId if the index is above SnapshotMaxCount(),
 *           kFileNotFound if the file does not exist, kPhysicalStorageFailure if the existence check fails.
 */
score::Result<score::filesystem::Path> KvsImpl::SlotFilePath(const SnapshotId& snapshot_id,
                                                             const std::string_view suffix) const noexcept
{
    if (snapshot_id.id > params_.snapshot_count_limit)
    {
        GetLogger().LogError() << "Invalid snapshot ID" << snapshot_id.id;
        return score::MakeUnexpected(ErrorCode::kInvalidSnapshotId);
    }

    score::filesystem::Path filename{filename_prefix_.Native() + std::string{kSnapshotSeparator} +
                                     std::to_string(snapshot_id.id) + std::string{suffix}};

    const auto exists_res{FileExists(filename)};
    if (!exists_res)
    {
        return score::MakeUnexpected<score::filesystem::Path>(exists_res.error());
    }
    // codeql::misra_deviation_next_line(kvs-bool-ref-load)
    if (!*exists_res)
    {
        GetLogger().LogError() << "File not found" << filename;
        return score::MakeUnexpected(ErrorCode::kFileNotFound);
    }
    return filename;
}

score::Result<size_t> KvsImpl::GetStorageFileSize() const noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};

    const std::array<score::filesystem::Path, 2> paths{
        score::filesystem::Path{filename_prefix_.Native() + std::string{kSnapshotSeparator} + "0" +
                                std::string{kJsonSuffix}},
        score::filesystem::Path{filename_prefix_.Native() + std::string{kSnapshotSeparator} + "0" +
                                std::string{kHashSuffix}}};

    size_t total_size{0U};
    for (const auto& path : paths)
    {
        const auto size_result{GetFileSize(path, *filesystem_->standard)};
        if (!size_result)
        {
            return score::MakeUnexpected(ErrorCode::kPhysicalStorageFailure);
        }
        total_size += *size_result;
    }

    return total_size;
}

/*
 * input:    none.
 * behavior: Dry run of Flush(): serializes the in-memory values, checks the storage limit and projects the total
 *           size of all persisted files after a flush, excluding the current storage files (slot 0) it overwrites.
 * output:   projected total size in bytes; kOutOfStorageSpace if the storage limit would be exceeded,
 *           kPhysicalStorageFailure or a serialization error otherwise.
 */
score::Result<size_t> KvsImpl::CalculatePotentialSize() const noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};

    // A flush overwrites slot 0, so its existing files are not part of the projected total.
    const auto replaced_size_res{GetSlotFilesSize(SnapshotId{0U})};
    if (!replaced_size_res)
    {
        return score::MakeUnexpected<size_t>(replaced_size_res.error());
    }

    auto result{SerializeAndCheck(*replaced_size_res)};
    if (!result)
    {
        return score::MakeUnexpected<size_t>(result.error());
    }

    // Re-calculate the size to return it, as SerializeAndCheck() only returns the buffer.
    const std::string& buffer{*result};
    const auto current_size_result{GetCurrentStorageSize()};
    if (!current_size_result)
    {
        return score::MakeUnexpected<size_t>(current_size_result.error());
    }

    return ProjectStorageSize(*current_size_result, *replaced_size_res, buffer.size());
}

/*
 * input:    params - open parameters of the instance.
 * behavior: Stores the parameters, derives the file prefix "<working_dir>/kvs_<instance_id>" (working_dir "./" if
 *           empty) used by all slot file helpers, derives the default-values file prefix
 *           "<default_storage_dir>/kvs_<instance_id>_default" via BuildDefaultFilenamePrefix(), and creates the
 *           filesystem, JSON parser and JSON writer.
 * output:   void (constructor).
 */
KvsImpl::KvsImpl(const KvsOpenParameters& params) noexcept
    : params_{params},
      filename_prefix_{BuildFilenamePrefix(params)},
      default_filename_prefix_{BuildDefaultFilenamePrefix(params)},
      filesystem_{
          std::make_unique<score::filesystem::Filesystem>(score::filesystem::FilesystemFactory{}.CreateInstance())},
      parser_{std::make_unique<score::json::JsonParser>()},
      writer_{std::make_unique<score::json::JsonWriter>()}
{
}

/*
 * input:    none; uses the open parameters of the instance.
 * behavior: Loads the default values and the slot selected by snapshot_id according to their load policies.
 *           Ignored data is not read. A selected snapshot slot must be occupied, also with KvsLoad::kOptional, so a
 *           free slot never opens empty and overwrites the current storage on the next flush.
 * output:   void on success; kInvalidSnapshotId if the selected snapshot slot is invalid or free,
 *           kPhysicalStorageFailure if an existence check fails, or the read/hash/parse error of a file.
 */
score::Result<void> KvsImpl::Load() noexcept
{
    std::lock_guard<std::mutex> lock{mutex_};

    if (params_.default_load_policy != KvsDefaults::kIgnored)
    {
        const OpenJsonNeedFile need_file{(params_.default_load_policy == KvsDefaults::kRequired)
                                             ? OpenJsonNeedFile::kRequired
                                             : OpenJsonNeedFile::kOptional};
        auto default_values{OpenJson(default_filename_prefix_, need_file)};
        if (!default_values)
        {
            return score::MakeUnexpected(static_cast<ErrorCode>(*default_values.error()));
        }
        default_values_ = std::move(*default_values);
    }

    if (params_.current_load_policy != KvsLoad::kIgnored)
    {
        // comp_req__kvs__recovery_snapshot_restore: opening from a snapshot slot requires an occupied slot.
        if (params_.snapshot_id != 0U)
        {
            const auto occupied_res{CheckSnapshotOccupied(SnapshotId{params_.snapshot_id})};
            if (!occupied_res)
            {
                return occupied_res;
            }
        }

        const score::filesystem::Path kvs_path{filename_prefix_.Native() + std::string{kSnapshotSeparator} +
                                               std::to_string(params_.snapshot_id)};
        const OpenJsonNeedFile need_file{(params_.current_load_policy == KvsLoad::kRequired)
                                             ? OpenJsonNeedFile::kRequired
                                             : OpenJsonNeedFile::kOptional};
        auto current_values{OpenJson(kvs_path, need_file)};
        if (!current_values)
        {
            return score::MakeUnexpected(static_cast<ErrorCode>(*current_values.error()));
        }
        current_values_ = std::move(*current_values);
    }

    return {};
}

const KvsOpenParameters& KvsImpl::OpenParameters() const noexcept
{
    return params_;
}

score::Result<KvsMap> KvsImpl::ParseJsonData(const std::string& data) const noexcept
{
    auto any_result{parser_->FromBuffer(data)};
    if (!any_result)
    {
        GetLogger().LogError() << "Failed to parse JSON data";
        return score::MakeUnexpected(ErrorCode::kJsonParserError);
    }

    score::json::Any root{std::move(*any_result)};
    const auto converted{AnyToKvsValue(root)};
    if (!converted)
    {
        GetLogger().LogError() << "Failed to convert JSON data";
        return score::MakeUnexpected(static_cast<ErrorCode>(*converted.error()));
    }
    if (converted->GetType() != KvsValue::Type::kObject)
    {
        GetLogger().LogError() << "JSON root is not an object";
        return score::MakeUnexpected(ErrorCode::kJsonParserError);
    }

    const auto* object{std::get_if<KvsValue::Object>(&converted->GetValue())};
    if (object == nullptr)
    {
        return score::MakeUnexpected(ErrorCode::kJsonParserError);
    }
    KvsMap map;
    map.reserve(object->size());
    for (const auto& member : *object)
    {
        // Validate key.
        if (!IsKeyValid(member.first))
        {
            GetLogger().LogError() << "Provided key is not valid" << member.first;
            return score::MakeUnexpected(ErrorCode::kInvalidKey);
        }
        score::cpp::ignore = map.emplace(member.first, member.second);
    }

    return map;
}

score::Result<KvsMap> KvsImpl::OpenJson(const score::filesystem::Path& prefix,
                                        const OpenJsonNeedFile need_file) const noexcept
{
    const score::filesystem::Path json_file{prefix.Native() + std::string{kJsonSuffix}};
    const score::filesystem::Path hash_file{prefix.Native() + std::string{kHashSuffix}};

    // Read JSON file.
    std::ifstream in{json_file.CStr()};
    if (!in)
    {
        if (need_file == OpenJsonNeedFile::kRequired)
        {
            GetLogger().LogError() << "error: file" << json_file << "could not be read";
            return score::MakeUnexpected(ErrorCode::kKvsFileReadError);
        }
        else
        {
            GetLogger().LogInfo() << "file" << json_file << "not found, using empty data";
            return KvsMap{};
        }
    }

    std::ostringstream stream;
    stream << in.rdbuf();
    const std::string data{stream.str()};

    // Verify JSON hash.
    std::ifstream hash_stream{hash_file.CStr(), std::ios::binary};
    if (!hash_stream)
    {
        GetLogger().LogError() << "error: hash file" << hash_file << "could not be read";
        return score::MakeUnexpected(ErrorCode::kKvsHashFileReadError);
    }
    if (!CheckHash(data, hash_stream))
    {
        GetLogger().LogError() << "error: KVS data corrupted:" << json_file << hash_file;
        return score::MakeUnexpected(ErrorCode::kValidationFailed);
    }
    GetLogger().LogInfo() << "JSON data has valid hash";

    // Parse JSON data.
    auto parse_result{ParseJsonData(data)};
    if (!parse_result)
    {
        GetLogger().LogError() << "error: parsing JSON data failed";
        return score::MakeUnexpected(static_cast<ErrorCode>(*parse_result.error()));
    }

    return std::move(*parse_result);
}

/*
 * input:    buffer - serialized JSON data; snapshot_id - target slot (0 is the current storage).
 * behavior: Creates the directory (and any missing parents) with kWorkingDirMode permissions if it does not exist;
 *           an existing directory is used unchanged. Then writes the JSON and hash data to temporary files,
 *           renames them over the files of the slot (creating or overwriting them) and syncs the directory.
 * output:   void on success; kPhysicalStorageFailure if the directory check/creation fails or a write error
 *           otherwise.
 */
score::Result<void> KvsImpl::WriteJsonData(const std::string& buffer, const SnapshotId& snapshot_id) const noexcept
{
    const std::string slot_prefix{filename_prefix_.Native() + std::string{kSnapshotSeparator} +
                                  std::to_string(snapshot_id.id)};
    const score::filesystem::Path json_path{slot_prefix + std::string{kJsonSuffix}};
    const score::filesystem::Path hash_path{slot_prefix + std::string{kHashSuffix}};
    const score::filesystem::Path dir{json_path.ParentPath()};
    if (dir.Empty())
    {
        GetLogger().LogError() << "Provided directory path is empty" << json_path;
        return score::MakeUnexpected(ErrorCode::kPhysicalStorageFailure);
    }

    const auto dir_exists{filesystem_->standard->Exists(dir)};
    if (!dir_exists.has_value())
    {
        GetLogger().LogError() << "Failed to check KVS directory" << dir;
        return score::MakeUnexpected(ErrorCode::kPhysicalStorageFailure);
    }
    // codeql::misra_deviation_next_line(kvs-bool-ref-load)
    if (!*dir_exists)
    {
        const auto create_path_result{filesystem_->utils->CreateDirectories(dir, kWorkingDirMode)};
        if (!create_path_result.has_value())
        {
            GetLogger().LogError() << "Failed to create directory for KVS file" << json_path;
            return score::MakeUnexpected(ErrorCode::kPhysicalStorageFailure);
        }
    }

    // Write JSON and hash files to temporary files, the live files stay untouched.
    auto json_result{WriteTempFile(json_path, buffer.data(), buffer.size())};
    if (!json_result.has_value())
    {
        return json_result;
    }

    const std::array<uint8_t, kHashSize> hash_bytes{GetHashBytes(buffer)};
    auto hash_result{WriteTempFile(hash_path, hash_bytes.data(), hash_bytes.size())};
    if (!hash_result.has_value())
    {
        // codeql::misra_deviation_next_line(kvs-bool-ref-binding)
        score::cpp::ignore = RemoveIfExists(TempFilePath(json_path));
        return hash_result;
    }

    // Replace live files with temporary files.
    auto json_commit_result{CommitTempFile(json_path)};
    if (!json_commit_result.has_value())
    {
        // codeql::misra_deviation_next_line(kvs-bool-ref-binding)
        score::cpp::ignore = RemoveIfExists(TempFilePath(hash_path));
        return json_commit_result;
    }

    auto hash_commit_result{CommitTempFile(hash_path)};
    if (!hash_commit_result.has_value())
    {
        GetLogger().LogError() << "KVS file and hash file are inconsistent" << json_path;
        return hash_commit_result;
    }

    // Request the OS to commit the renames to physical storage.
    if (!filesystem_->utils->SyncDirectory(dir).has_value())
    {
        GetLogger().LogError() << "Failed to sync directory" << dir;
        return score::MakeUnexpected(ErrorCode::kPhysicalStorageFailure);
    }

    return {};
}

/*
 * input:    replaced_size - size of persisted files that the following write overwrites (0 if none).
 * behavior: Serializes the in-memory values to JSON. With a configured storage limit, projects the total size as
 *           all persisted files minus replaced_size plus the new JSON and hash data, and checks it against the limit.
 * output:   the JSON buffer on success; kJsonGeneratorError or a serialization error if serialization fails,
 *           kOutOfStorageSpace if the limit would be exceeded, kPhysicalStorageFailure if a size cannot be read.
 */
score::Result<std::string> KvsImpl::SerializeAndCheck(const size_t replaced_size) const noexcept
{
    // 1. Serialize the current KVS map.
    auto converted{KvsValueToAny(current_values_)};
    if (!converted)
    {
        GetLogger().LogError() << "Failed to serialize KVS data";
        return score::MakeUnexpected<std::string>(converted.error());
    }
    const score::json::Any root_obj{std::move(*converted)};

    auto buffer_result{writer_->ToBuffer(root_obj)};
    if (!buffer_result)
    {
        GetLogger().LogError() << "Failed to generate JSON data";
        return score::MakeUnexpected(ErrorCode::kJsonGeneratorError);
    }
    const std::string& buffer{*buffer_result};

    // Without a configured limit there is nothing to check, so the persisted files are not measured at all.
    // Flush() then behaves exactly as it does without this feature: no extra file system calls, and no new way to fail.
    if (params_.storage_quota)
    {
        const std::size_t quota{*params_.storage_quota};

        // 2. Size of all other persisted files.
        const auto current_size_result{GetCurrentStorageSize()};
        if (!current_size_result)
        {
            return score::MakeUnexpected<std::string>(current_size_result.error());
        }

        // 3. Projected total after this write. The replaced files are part of the current size.
        const size_t total_size{ProjectStorageSize(*current_size_result, replaced_size, buffer.size())};

        // 4. Check against the limit.
        if (total_size > quota)
        {
            GetLogger().LogError() << "error: KVS storage limit would be exceeded. total_size:" << total_size
                                   << "max_storage_bytes:" << quota;
            return score::MakeUnexpected(ErrorCode::kOutOfStorageSpace);
        }
    }

    return buffer;
}

score::Result<size_t> KvsImpl::GetCurrentStorageSize() const noexcept
{
    size_t total_size{0U};
    const std::array<std::string_view, 2> file_extensions{kJsonSuffix, kHashSuffix};

    // Add the size of the default files, located in the default storage directory.
    for (const std::string_view extension : file_extensions)
    {
        const score::filesystem::Path file_path{default_filename_prefix_.Native() + std::string{extension}};
        auto size_result{GetFileSize(file_path, *filesystem_->standard)};
        if (!size_result)
        {
            return size_result;
        }
        total_size += *size_result;
    }

    // Add the size of the current storage (0) and of all snapshot slots (1 to N).
    for (size_t snapshot_index{0U}; snapshot_index <= params_.snapshot_count_limit; ++snapshot_index)
    {
        const std::string snapshot_suffix{std::string{kSnapshotSeparator} + std::to_string(snapshot_index)};

        for (const std::string_view extension : file_extensions)
        {
            const score::filesystem::Path file_path{filename_prefix_.Native() + snapshot_suffix +
                                                    std::string{extension}};
            auto size_result{GetFileSize(file_path, *filesystem_->standard)};
            if (!size_result)
            {
                return size_result;
            }
            total_size += *size_result;
        }
    }
    return total_size;
}

}  // namespace score::kvs
