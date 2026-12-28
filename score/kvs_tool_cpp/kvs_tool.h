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

#ifndef SCORE_KVS_TOOL_CPP_KVS_TOOL_H
#define SCORE_KVS_TOOL_CPP_KVS_TOOL_H

#include "score/filesystem/filesystem.h"
#include "score/kvs/kvs_value.h"
#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace score::kvs::tool
{

/// @brief Top-level key that ends the interactive input and writes the files.
constexpr std::string_view kExitKeyword{"exit"};

/// @brief Element type or member key that closes the current array or object.
constexpr std::string_view kEndKeyword{"end"};

/// @brief Kind of files to generate.
enum class FileKind : std::uint8_t
{
    /// kvs_<instance_id>_default.json/.hash, loaded from default_storage_dir.
    kDefault,
    /// kvs_<instance_id>_0.json/.hash, the current storage data loaded from working_dir.
    kStorage,
};

/// @brief Key-value pair of an object or of the top-level storage.
using Entry = KvsValue::Object::value_type;

/// @brief Maps a menu choice to its file kind.
/// @param choice "1" (default storage file) or "2" (storage file).
/// @return The file kind, or std::nullopt for any other text.
std::optional<FileKind> ParseFileKind(std::string_view choice);

/// @brief Builds the file name prefix without extension.
/// @param kind Kind of files.
/// @param instance_id KVS instance id.
/// @return For example "kvs_3_default" or "kvs_3_0".
std::string FileBaseName(FileKind kind, std::size_t instance_id);

/// @brief Checks an object member key: non-empty, no leading/trailing whitespace and not entered before.
/// @param key Key to check.
/// @param entries Members entered so far in the same object.
/// @return An error message if the key is invalid, std::nullopt otherwise.
std::optional<std::string> CheckKey(std::string_view key, const std::vector<Entry>& entries);

/// @brief Checks a top-level storage key: the rules of CheckKey() plus the KVS key rules (at most
///        kMaxKeyLengthBytes bytes, printable ASCII only), so that SetValue() accepts it.
/// @param key Key to check.
/// @param entries Top-level entries entered so far.
/// @return An error message if the key is invalid, std::nullopt otherwise.
std::optional<std::string> CheckStorageKey(std::string_view key, const std::vector<Entry>& entries);

/// @brief Maps a KVS file type tag to its value type.
/// @param name One of u8, u16, u32, u64, i8, i16, i32, i64, f32, f64, bool, str, null, arr, obj.
/// @return The value type, or std::nullopt for any other text.
std::optional<KvsValue::Type> ParseValueType(std::string_view name);

/// @brief Parses the complete text as a value of the given scalar type.
///
/// Integers must be fully consumed and in range of their type. f32/f64 must be finite decimal numbers
/// (no leading '+' or whitespace, no hexadecimal form); values that overflow or underflow to zero are
/// rejected, subnormal values are accepted. bool is "true"/"false" and str is taken verbatim.
/// kNull, kArray and kObject are not entered as text (null has no value, arrays and objects are entered
/// element by element), so they always yield std::nullopt.
/// @param type Value type.
/// @param text Text to parse.
/// @return The value, or std::nullopt if the text is invalid or the type is kNull, kArray or kObject.
std::optional<KvsValue> ParseValue(KvsValue::Type type, std::string_view text);

/// @brief Parses an instance id.
/// @param text Text to parse.
/// @return The instance id in the range 0..kMaxInstanceCount - 1, or std::nullopt.
std::optional<std::size_t> ParseInstanceId(std::string_view text);

/// @brief Writes <output_dir>/<FileBaseName(kind, instance_id)>.json and .hash, overwriting existing files.
///
/// The files are produced by score::kvs (SetValue + Flush in a unique temporary directory inside output_dir)
/// and renamed unchanged, so format and hash always match what score::kvs expects. Default storage files
/// are made read-only (0440) before the rename; storage files keep the 0640 written by Flush. The .json is
/// renamed before the .hash; if the second rename fails, the pair is inconsistent and reported as such.
/// @param kind Kind of files.
/// @param instance_id KVS instance id.
/// @param output_dir Directory receiving the files; created if missing.
/// @param entries Top-level entries.
/// @param err Stream receiving error messages.
/// @return true on success, false on failure.
bool WriteFiles(FileKind kind,
                std::size_t instance_id,
                const score::filesystem::Path& output_dir,
                const std::vector<Entry>& entries,
                std::ostream& err);

/// @brief Runs the interactive session and writes the files.
///
/// Prompts for file kind, instance id, output directory and key/type/value entries until the key "exit" is
/// entered. Arrays and objects are entered through nested prompts closed by "end". Invalid input is reported
/// on err and asked for again.
/// @param in Input stream.
/// @param out Stream receiving prompts and the final summary.
/// @param err Stream receiving error messages.
/// @param base_dir Directory a relative output directory is resolved against.
/// @return true if the files were written; false on end of input before "exit" or on write failure.
bool RunInteractive(std::istream& in, std::ostream& out, std::ostream& err, const score::filesystem::Path& base_dir);

}  // namespace score::kvs::tool

#endif  // SCORE_KVS_TOOL_CPP_KVS_TOOL_H
