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

#include "score/kvs_tool_cpp/kvs_tool.h"

#include "score/filesystem/filesystem.h"
#include "score/kvs/kvs.h"
#include "score/kvs/kvs_builder.h"
#include "score/kvs/kvs_types.h"
#include "score/os/stdio.h"
#include <charconv>
#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <istream>
#include <iterator>
#include <memory>
#include <ostream>
#include <string>
#include <type_traits>
#include <utility>

namespace score::kvs::tool
{

namespace
{

/// Type tags as written by score::kvs, in the order of KvsValue::Type.
constexpr std::array<std::pair<std::string_view, KvsValue::Type>, 15U> kTypeTable{{
    {"u8", KvsValue::Type::kU8},
    {"u16", KvsValue::Type::kU16},
    {"u32", KvsValue::Type::kU32},
    {"u64", KvsValue::Type::kU64},
    {"i8", KvsValue::Type::kI8},
    {"i16", KvsValue::Type::kI16},
    {"i32", KvsValue::Type::kI32},
    {"i64", KvsValue::Type::kI64},
    {"f32", KvsValue::Type::kF32},
    {"f64", KvsValue::Type::kF64},
    {"bool", KvsValue::Type::kBoolean},
    {"str", KvsValue::Type::kString},
    {"null", KvsValue::Type::kNull},
    {"arr", KvsValue::Type::kArray},
    {"obj", KvsValue::Type::kObject},
}};
constexpr std::string_view kTemporaryDirTemplate{".kvs_tool_tmp_XXXXXX"};
constexpr int kFirstPrintableAscii{0x20};
constexpr int kLastPrintableAscii{0x7E};

bool IsSpace(const char character)
{
    return std::isspace(static_cast<unsigned char>(character)) != 0;
}

/// Same character set as the key validation of score::kvs (printable ASCII, 0x20 - 0x7E).
bool IsPrintableAscii(const char character)
{
    const auto code{std::char_traits<char>::to_int_type(character)};
    return (code >= kFirstPrintableAscii) && (code <= kLastPrintableAscii);
}

/// Type tags of kTypeTable joined by '|', e.g. "u8|u16|...|obj".
std::string TypeNames()
{
    std::string names{};
    for (const auto& entry : kTypeTable)
    {
        if (!names.empty())
        {
            names += '|';
        }
        names += entry.first;
    }
    return names;
}

bool IsComposite(const KvsValue::Type type)
{
    return (type == KvsValue::Type::kArray) || (type == KvsValue::Type::kObject);
}

template <typename Integer>
std::optional<KvsValue> ParseInteger(const std::string_view text)
{
    Integer number{};
    const char* const begin{text.data()};
    const char* const end{std::next(begin, static_cast<std::ptrdiff_t>(text.size()))};
    const auto result{std::from_chars(begin, end, number)};
    if ((text.empty()) || (result.ec != std::errc{}) || (result.ptr != end))
    {
        return std::nullopt;
    }
    return KvsValue{number};
}

template <typename Float>
std::optional<KvsValue> ParseFloat(const std::string_view text)
{
    static_assert(std::is_same_v<Float, float> || std::is_same_v<Float, double>);
    // strtod also accepts leading whitespace, '+' and hexadecimal floats; the KVS format uses plain decimals.
    if (text.empty() || IsSpace(text.front()) || (text.front() == '+') ||
        (text.find_first_of("xX") != std::string_view::npos))
    {
        return std::nullopt;
    }
    const std::string buffer{text};
    char* end{nullptr};
    errno = 0;
    Float number{};
    if constexpr (std::is_same_v<Float, float>)
    {
        number = std::strtof(buffer.c_str(), &end);
    }
    else
    {
        number = std::strtod(buffer.c_str(), &end);
    }
    // ERANGE is also set for subnormal results, which are representable; overflow (±HUGE_VAL/±HUGE_VALF)
    // and underflow to zero are errors.
    const bool out_of_range{(errno == ERANGE) && (std::isinf(number) || (number == Float{0}))};
    const bool other_error{(errno != 0) && (errno != ERANGE)};
    const bool fully_consumed{std::distance(static_cast<const char*>(buffer.c_str()), static_cast<const char*>(end)) ==
                              static_cast<std::ptrdiff_t>(buffer.size())};
    if (out_of_range || other_error || (!fully_consumed) || (!std::isfinite(number)))
    {
        return std::nullopt;
    }
    return KvsValue{number};
}

/// Removes the temporary directory created by Create() on every exit path of WriteFiles.
class TemporaryDirectory final
{
  public:
    /// Creates a uniquely named directory inside parent; Path() is empty on failure.
    explicit TemporaryDirectory(const score::filesystem::Path& parent)
    {
        std::string name{(parent / std::string{kTemporaryDirTemplate}).Native()};
        if (::mkdtemp(name.data()) != nullptr)
        {
            path_ = score::filesystem::Path{name};
        }
    }
    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;
    TemporaryDirectory(TemporaryDirectory&&) = delete;
    TemporaryDirectory& operator=(TemporaryDirectory&&) = delete;
    ~TemporaryDirectory()
    {
        if (!path_.Empty())
        {
            static_cast<void>(score::filesystem::IStandardFilesystem::instance().RemoveAll(path_));
        }
    }
    [[nodiscard]] const score::filesystem::Path& Path() const
    {
        return path_;
    }

  private:
    score::filesystem::Path path_{};
};

bool MoveFile(const score::filesystem::Path& from, const score::filesystem::Path& to, std::ostream& err)
{
    const auto result{score::os::Stdio::instance().rename(from.CStr(), to.CStr())};
    if (!result.has_value())
    {
        err << "Error: cannot move " << from << " to " << to << ": " << result.error() << '\n';
        return false;
    }
    return true;
}

/// Default storage files are read-only for owner and group (0440).
bool MakeReadOnly(const score::filesystem::Path& path, std::ostream& err)
{
    const auto result{score::filesystem::IStandardFilesystem::instance().Permissions(
        path,
        score::filesystem::Perms::kReadUser | score::filesystem::Perms::kReadGroup,
        score::filesystem::PermOptions::kReplace)};
    if (!result.has_value())
    {
        err << "Error: cannot set permissions of " << path << ": " << result.error().Message() << '\n';
        return false;
    }
    return true;
}

/// Writes the entries as current data (slot 0) of a fresh score::kvs instance in working_dir.
bool FlushEntries(const std::size_t instance_id,
                  const score::filesystem::Path& working_dir,
                  const std::vector<Entry>& entries,
                  std::ostream& err)
{
    const auto kvs{KvsBuilder{InstanceId{instance_id}}
                       .WorkingDir(working_dir.Native())
                       .Defaults(KvsDefaults::kIgnored)
                       .KvsLoad(KvsLoad::kIgnored)
                       .Build()};
    if (!kvs.has_value())
    {
        err << "Error: cannot open score::kvs instance " << instance_id << ": " << kvs.error().Message() << '\n';
        return false;
    }
    for (const Entry& entry : entries)
    {
        const auto set_result{kvs.value()->SetValue(entry.first, entry.second)};
        if (!set_result.has_value())
        {
            err << "Error: cannot set key '" << entry.first << "': " << set_result.error().Message() << '\n';
            return false;
        }
    }
    const auto flush_result{kvs.value()->Flush()};
    if (!flush_result.has_value())
    {
        err << "Error: cannot write storage files: " << flush_result.error().Message() << '\n';
        return false;
    }
    return true;
}

/// An array or object being entered; nested composites are kept on an explicit stack, not by recursion.
class Composite final
{
  public:
    Composite(const KvsValue::Type type, const std::size_t depth)
        : is_array_{type == KvsValue::Type::kArray}, depth_{depth}
    {
    }

    [[nodiscard]] bool IsArray() const
    {
        return is_array_;
    }
    [[nodiscard]] std::size_t Depth() const
    {
        return depth_;
    }
    [[nodiscard]] const KvsValue::Object& Members() const
    {
        return members_;
    }
    void SetPendingKey(std::string key)
    {
        pending_key_ = std::move(key);
    }
    void Add(KvsValue value)
    {
        if (is_array_)
        {
            elements_.push_back(std::move(value));
        }
        else
        {
            members_.emplace_back(std::move(pending_key_), std::move(value));
            pending_key_.clear();
        }
    }
    [[nodiscard]] KvsValue Close()
    {
        return is_array_ ? KvsValue{std::move(elements_)} : KvsValue{std::move(members_)};
    }

  private:
    bool is_array_;
    std::size_t depth_;
    KvsValue::Array elements_{};
    KvsValue::Object members_{};
    std::string pending_key_{};
};

/// What the user entered for the next element or member of a composite.
enum class NextKind : std::uint8_t
{
    kEndOfInput,
    kClose,
    kChild,
};

struct Next
{
    NextKind kind;
    KvsValue::Type type;
};

/// Streams of an interactive session.
struct Streams
{
    std::istream* in;
    std::ostream* out;
    std::ostream* err;
};

/// Line-based prompting with indentation by nesting depth. Prompts go to out, error messages to err.
/// Every Read* function returns std::nullopt on end of input.
class Prompter final
{
  public:
    explicit Prompter(const Streams& streams) : in_{streams.in}, out_{streams.out}, err_{streams.err} {}

    /// Prints the prompt indented by two spaces per depth and reads one line; false on end of input.
    bool Ask(const std::size_t depth, const std::string_view prompt, std::string& line)
    {
        Indent(*out_, depth) << prompt << std::flush;
        if (!std::getline(*in_, line))
        {
            *out_ << '\n';
            return false;
        }
        if ((!line.empty()) && (line.back() == '\r'))
        {
            line.pop_back();
        }
        return true;
    }

    /// Error stream, indented for the given depth.
    std::ostream& Error(const std::size_t depth)
    {
        return Indent(*err_, depth);
    }

    std::optional<FileKind> ReadFileKind()
    {
        std::string line{};
        while (Ask(0U, "File kind (1 = default storage file, 2 = storage file): ", line))
        {
            const std::optional<FileKind> kind{ParseFileKind(line)};
            if (kind.has_value())
            {
                return kind;
            }
            Error(0U) << "Invalid file kind '" << line << "'.\n";
        }
        return std::nullopt;
    }

    std::optional<std::size_t> ReadInstanceId()
    {
        const std::string prompt{"Instance id (0-" + std::to_string(kMaxInstanceCount - 1U) + "): "};
        std::string line{};
        while (Ask(0U, prompt, line))
        {
            const std::optional<std::size_t> instance_id{ParseInstanceId(line)};
            if (instance_id.has_value())
            {
                return instance_id;
            }
            Error(0U) << "Invalid instance id '" << line << "'.\n";
        }
        return std::nullopt;
    }

    std::optional<score::filesystem::Path> ReadOutputDir(const score::filesystem::Path& base_dir)
    {
        std::string line{};
        while (Ask(0U, "Output directory: ", line))
        {
            if (!line.empty())
            {
                const score::filesystem::Path entered{line};
                return entered.IsAbsolute() ? entered : (base_dir / entered);
            }
            Error(0U) << "Output directory must not be empty.\n";
        }
        return std::nullopt;
    }

    /// Reads top-level entries until "exit".
    std::optional<std::vector<Entry>> ReadEntries()
    {
        const std::string key_prompt{"Key ('" + std::string{kExitKeyword} + "' to save and quit): "};
        std::vector<Entry> entries{};
        std::string line{};
        while (Ask(0U, key_prompt, line))
        {
            if (line == kExitKeyword)
            {
                return entries;
            }
            const std::optional<std::string> key_error{CheckStorageKey(line, entries)};
            if (key_error.has_value())
            {
                Error(0U) << "Invalid key: " << *key_error << ".\n";
                continue;
            }
            std::string key{line};
            const Next type{ReadType(0U, false)};
            if (type.kind != NextKind::kChild)
            {
                return std::nullopt;
            }
            std::optional<KvsValue> value{ReadValue(0U, type.type)};
            if (!value.has_value())
            {
                return std::nullopt;
            }
            entries.emplace_back(std::move(key), std::move(*value));
        }
        return std::nullopt;
    }

  private:
    static std::ostream& Indent(std::ostream& stream, const std::size_t depth)
    {
        for (std::size_t level{0U}; level < depth; ++level)
        {
            stream << "  ";
        }
        return stream;
    }

    /// Reads a type name; with allow_end, "end" closes the composite.
    Next ReadType(const std::size_t depth, const bool allow_end)
    {
        const std::string prompt{allow_end ? ("Element type [" + TypeNames() + "|" + std::string{kEndKeyword} + "]: ")
                                           : ("Type [" + TypeNames() + "]: ")};
        std::string line{};
        while (Ask(depth, prompt, line))
        {
            if (allow_end && (line == kEndKeyword))
            {
                return Next{NextKind::kClose, KvsValue::Type::kString};
            }
            const std::optional<KvsValue::Type> type{ParseValueType(line)};
            if (type.has_value())
            {
                return Next{NextKind::kChild, *type};
            }
            Error(depth) << "Invalid type '" << line << "'.\n";
        }
        return Next{NextKind::kEndOfInput, KvsValue::Type::kString};
    }

    /// Reads a scalar value; null has no value to enter.
    std::optional<KvsValue> ReadScalar(const std::size_t depth, const KvsValue::Type type)
    {
        if (type == KvsValue::Type::kNull)
        {
            return KvsValue{nullptr};
        }
        std::string line{};
        while (Ask(depth, "Value: ", line))
        {
            std::optional<KvsValue> value{ParseValue(type, line)};
            if (value.has_value())
            {
                return value;
            }
            Error(depth) << "Invalid value '" << line << "' for the selected type.\n";
        }
        return std::nullopt;
    }

    /// Asks for the next element (array) or member key and type (object) of the composite.
    Next ReadNext(Composite& composite)
    {
        const std::size_t depth{composite.Depth()};
        if (composite.IsArray())
        {
            return ReadType(depth, true);
        }

        const std::string key_prompt{"Member key ('" + std::string{kEndKeyword} + "' to close object): "};
        std::string line{};
        while (Ask(depth, key_prompt, line))
        {
            if (line == kEndKeyword)
            {
                return Next{NextKind::kClose, KvsValue::Type::kString};
            }
            const std::optional<std::string> key_error{CheckKey(line, composite.Members())};
            if (key_error.has_value())
            {
                Error(depth) << "Invalid key: " << *key_error << ".\n";
                continue;
            }
            composite.SetPendingKey(line);
            return ReadType(depth, false);
        }
        return Next{NextKind::kEndOfInput, KvsValue::Type::kString};
    }

    /// Reads a value of the given type; arrays and objects are entered element by element one level deeper.
    std::optional<KvsValue> ReadValue(const std::size_t depth, const KvsValue::Type type)
    {
        if (!IsComposite(type))
        {
            return ReadScalar(depth, type);
        }
        std::vector<Composite> stack{};
        stack.emplace_back(type, depth + 1U);
        while (true)
        {
            const Next next{ReadNext(stack.back())};
            const std::size_t child_depth{stack.back().Depth()};
            std::optional<KvsValue> completed{};
            if (next.kind == NextKind::kEndOfInput)
            {
                return std::nullopt;
            }
            if (next.kind == NextKind::kClose)
            {
                completed = stack.back().Close();
                stack.pop_back();
            }
            else if (IsComposite(next.type))
            {
                stack.emplace_back(next.type, child_depth + 1U);
                continue;
            }
            else
            {
                completed = ReadScalar(child_depth, next.type);
            }
            if (!completed.has_value())
            {
                return std::nullopt;
            }
            if (stack.empty())
            {
                return completed;
            }
            stack.back().Add(std::move(*completed));
        }
    }

    std::istream* in_;
    std::ostream* out_;
    std::ostream* err_;
};

}  // namespace

std::optional<std::string> CheckKey(const std::string_view key, const std::vector<Entry>& entries)
{
    if (key.empty())
    {
        return std::string{"key must not be empty"};
    }
    if (IsSpace(key.front()) || IsSpace(key.back()))
    {
        return std::string{"key must not start or end with whitespace"};
    }
    const bool duplicate{std::any_of(entries.cbegin(), entries.cend(), [key](const Entry& entry) {
        return entry.first == key;
    })};
    if (duplicate)
    {
        return "key '" + std::string{key} + "' was already entered";
    }
    return std::nullopt;
}

std::optional<std::string> CheckStorageKey(const std::string_view key, const std::vector<Entry>& entries)
{
    if (key.size() > kMaxKeyLengthBytes)
    {
        return "key must not be longer than " + std::to_string(kMaxKeyLengthBytes) + " bytes";
    }
    if (!std::all_of(key.cbegin(), key.cend(), IsPrintableAscii))
    {
        return std::string{"key must consist of printable ASCII characters only"};
    }
    return CheckKey(key, entries);
}

std::optional<KvsValue::Type> ParseValueType(const std::string_view name)
{
    const auto* const found{std::find_if(kTypeTable.cbegin(), kTypeTable.cend(), [name](const auto& type) {
        return type.first == name;
    })};
    if (found == kTypeTable.cend())
    {
        return std::nullopt;
    }
    return found->second;
}

std::optional<KvsValue> ParseValue(const KvsValue::Type type, const std::string_view text)
{
    switch (type)
    {
        case KvsValue::Type::kU8:
            return ParseInteger<std::uint8_t>(text);
        case KvsValue::Type::kU16:
            return ParseInteger<std::uint16_t>(text);
        case KvsValue::Type::kU32:
            return ParseInteger<std::uint32_t>(text);
        case KvsValue::Type::kU64:
            return ParseInteger<std::uint64_t>(text);
        case KvsValue::Type::kI8:
            return ParseInteger<std::int8_t>(text);
        case KvsValue::Type::kI16:
            return ParseInteger<std::int16_t>(text);
        case KvsValue::Type::kI32:
            return ParseInteger<std::int32_t>(text);
        case KvsValue::Type::kI64:
            return ParseInteger<std::int64_t>(text);
        case KvsValue::Type::kF32:
            return ParseFloat<float>(text);
        case KvsValue::Type::kF64:
            return ParseFloat<double>(text);
        case KvsValue::Type::kBoolean:
            if (text == "true")
            {
                return KvsValue{true};
            }
            if (text == "false")
            {
                return KvsValue{false};
            }
            return std::nullopt;
        case KvsValue::Type::kString:
            return KvsValue{std::string{text}};
        case KvsValue::Type::kNull:
        case KvsValue::Type::kArray:
        case KvsValue::Type::kObject:
        default:
            return std::nullopt;
    }
}

std::optional<std::size_t> ParseInstanceId(const std::string_view text)
{
    std::size_t instance_id{};
    const char* const begin{text.data()};
    const char* const end{std::next(begin, static_cast<std::ptrdiff_t>(text.size()))};
    const auto result{std::from_chars(begin, end, instance_id)};
    if (text.empty() || (result.ec != std::errc{}) || (result.ptr != end) || (instance_id >= kMaxInstanceCount))
    {
        return std::nullopt;
    }
    return instance_id;
}

std::optional<FileKind> ParseFileKind(const std::string_view choice)
{
    if (choice == "1")
    {
        return FileKind::kDefault;
    }
    if (choice == "2")
    {
        return FileKind::kStorage;
    }
    return std::nullopt;
}

std::string FileBaseName(const FileKind kind, const std::size_t instance_id)
{
    const std::string suffix{(kind == FileKind::kDefault) ? "_default" : "_0"};
    return "kvs_" + std::to_string(instance_id) + suffix;
}

bool WriteFiles(const FileKind kind,
                const std::size_t instance_id,
                const score::filesystem::Path& output_dir,
                const std::vector<Entry>& entries,
                std::ostream& err)
{
    const auto created{score::filesystem::IStandardFilesystem::instance().CreateDirectories(output_dir)};
    if (!created.has_value())
    {
        err << "Error: cannot create output directory " << output_dir << ": " << created.error().Message() << '\n';
        return false;
    }

    // Inside output_dir so the final rename never crosses a filesystem boundary.
    const TemporaryDirectory temp_dir{output_dir};
    if (temp_dir.Path().Empty())
    {
        err << "Error: cannot create a temporary directory in " << output_dir << '\n';
        return false;
    }

    const bool flushed{FlushEntries(instance_id, temp_dir.Path(), entries, err)};
    // Release the registry entry so the same instance id can be opened again with other directories.
    static_cast<void>(Unregister(InstanceId{instance_id}));
    if (!flushed)
    {
        return false;
    }

    const std::string flushed_name{FileBaseName(FileKind::kStorage, instance_id)};
    const score::filesystem::Path temp_json{temp_dir.Path() / (flushed_name + ".json")};
    const score::filesystem::Path temp_hash{temp_dir.Path() / (flushed_name + ".hash")};
    // rename() keeps the mode, so the files are read-only from the moment they appear in output_dir.
    if ((kind == FileKind::kDefault) && ((!MakeReadOnly(temp_json, err)) || (!MakeReadOnly(temp_hash, err))))
    {
        return false;
    }

    const std::string target_name{FileBaseName(kind, instance_id)};
    const score::filesystem::Path target_json{output_dir / (target_name + ".json")};
    const score::filesystem::Path target_hash{output_dir / (target_name + ".hash")};
    if (!MoveFile(temp_json, target_json, err))
    {
        return false;
    }
    if (!MoveFile(temp_hash, target_hash, err))
    {
        err << "Error: " << target_json << " was replaced but " << target_hash
            << " was not; the pair is inconsistent and must be regenerated.\n";
        return false;
    }
    return true;
}

bool RunInteractive(std::istream& in, std::ostream& out, std::ostream& err, const score::filesystem::Path& base_dir)
{
    Prompter prompter{Streams{&in, &out, &err}};
    const std::optional<FileKind> kind{prompter.ReadFileKind()};
    const std::optional<std::size_t> instance_id{kind.has_value() ? prompter.ReadInstanceId() : std::nullopt};
    const std::optional<score::filesystem::Path> output_dir{instance_id.has_value() ? prompter.ReadOutputDir(base_dir)
                                                                                    : std::nullopt};
    const std::optional<std::vector<Entry>> entries{output_dir.has_value() ? prompter.ReadEntries() : std::nullopt};
    if ((!kind.has_value()) || (!instance_id.has_value()) || (!output_dir.has_value()) || (!entries.has_value()))
    {
        err << "Input ended before '" << kExitKeyword << "'; nothing written.\n";
        return false;
    }

    if (!WriteFiles(*kind, *instance_id, *output_dir, *entries, err))
    {
        return false;
    }
    const std::string name{FileBaseName(*kind, *instance_id)};
    out << "Wrote " << entries->size() << " key(s) to " << (*output_dir / (name + ".json")) << " and "
        << (*output_dir / (name + ".hash")) << ".\n";
    return true;
}

}  // namespace score::kvs::tool
