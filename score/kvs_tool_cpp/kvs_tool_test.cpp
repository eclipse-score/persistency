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
#include "score/os/stdlib.h"
#include <gtest/gtest.h>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <variant>

namespace score::kvs::tool
{
namespace
{

using score::filesystem::Perms;

constexpr Perms kDefaultFilePermissions{Perms::kReadUser | Perms::kReadGroup};
constexpr Perms kStorageFilePermissions{Perms::kReadUser | Perms::kWriteUser | Perms::kReadGroup};

template <typename T>
T ValueAs(const std::optional<KvsValue>& value)
{
    return std::get<T>(value.value().GetValue());
}

const KvsValue& Member(const KvsValue& object, const std::string& key)
{
    const auto& members{std::get<KvsValue::Object>(object.GetValue())};
    for (const auto& member : members)
    {
        if (member.first == key)
        {
            return member.second;
        }
    }
    ADD_FAILURE() << "missing member '" << key << "'";
    static const KvsValue kMissing{nullptr};
    return kMissing;
}

TEST(kvs_tool_check_key, rejects_empty_whitespace_and_duplicate_keys)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that member keys must be non-empty, untrimmed and unique.");
    const std::vector<Entry> entries{{"known", KvsValue{true}}};

    EXPECT_FALSE(CheckKey("new.key", entries).has_value());
    EXPECT_FALSE(CheckKey("with inner space", entries).has_value());
    EXPECT_FALSE(CheckKey(std::string(40U, 'k'), entries).has_value());
    EXPECT_TRUE(CheckKey("", entries).has_value());
    EXPECT_TRUE(CheckKey(" leading", entries).has_value());
    EXPECT_TRUE(CheckKey("trailing\t", entries).has_value());
    EXPECT_TRUE(CheckKey("known", entries).has_value());
}

TEST(kvs_tool_check_storage_key, enforces_kvs_key_length_and_charset)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool, comp_req__kvs__storage_tool");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that top-level keys follow the KVS key length and character rules.");
    const std::vector<Entry> entries{{"known", KvsValue{true}}};

    EXPECT_FALSE(CheckStorageKey(std::string(kMaxKeyLengthBytes, 'k'), entries).has_value());
    EXPECT_TRUE(CheckStorageKey(std::string(kMaxKeyLengthBytes + 1U, 'k'), entries).has_value());
    EXPECT_TRUE(CheckStorageKey("tab\tinside", entries).has_value());
    EXPECT_TRUE(CheckStorageKey("caf\xC3\xA9", entries).has_value());
    EXPECT_TRUE(CheckStorageKey("known", entries).has_value());
    EXPECT_TRUE(CheckStorageKey("", entries).has_value());
}

TEST(kvs_tool_parse_value_type, accepts_only_supported_type_names)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that only the supported type names are accepted.");
    EXPECT_EQ(ParseValueType("u8"), KvsValue::Type::kU8);
    EXPECT_EQ(ParseValueType("u16"), KvsValue::Type::kU16);
    EXPECT_EQ(ParseValueType("u32"), KvsValue::Type::kU32);
    EXPECT_EQ(ParseValueType("u64"), KvsValue::Type::kU64);
    EXPECT_EQ(ParseValueType("i8"), KvsValue::Type::kI8);
    EXPECT_EQ(ParseValueType("i16"), KvsValue::Type::kI16);
    EXPECT_EQ(ParseValueType("i32"), KvsValue::Type::kI32);
    EXPECT_EQ(ParseValueType("i64"), KvsValue::Type::kI64);
    EXPECT_EQ(ParseValueType("f32"), KvsValue::Type::kF32);
    EXPECT_EQ(ParseValueType("f64"), KvsValue::Type::kF64);
    EXPECT_EQ(ParseValueType("bool"), KvsValue::Type::kBoolean);
    EXPECT_EQ(ParseValueType("str"), KvsValue::Type::kString);
    EXPECT_EQ(ParseValueType("null"), KvsValue::Type::kNull);
    EXPECT_EQ(ParseValueType("arr"), KvsValue::Type::kArray);
    EXPECT_EQ(ParseValueType("obj"), KvsValue::Type::kObject);
    EXPECT_FALSE(ParseValueType("int").has_value());
    EXPECT_FALSE(ParseValueType("I32").has_value());
    EXPECT_FALSE(ParseValueType("u128").has_value());
    EXPECT_FALSE(ParseValueType("end").has_value());
}

TEST(kvs_tool_parse_value, integers_are_range_checked_and_fully_consumed)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check integer parsing at the type limits and rejection of partial input.");
    EXPECT_EQ(ValueAs<std::int32_t>(ParseValue(KvsValue::Type::kI32, "-2147483648")),
              std::numeric_limits<std::int32_t>::min());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kI32, "2147483648").has_value());
    EXPECT_EQ(ValueAs<std::uint32_t>(ParseValue(KvsValue::Type::kU32, "4294967295")),
              std::numeric_limits<std::uint32_t>::max());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kU32, "-1").has_value());
    EXPECT_EQ(ValueAs<std::int64_t>(ParseValue(KvsValue::Type::kI64, "-9223372036854775808")),
              std::numeric_limits<std::int64_t>::min());
    EXPECT_EQ(ValueAs<std::uint64_t>(ParseValue(KvsValue::Type::kU64, "18446744073709551615")),
              std::numeric_limits<std::uint64_t>::max());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kI32, "12a").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kI32, " 12").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kI32, "").has_value());
}

TEST(kvs_tool_parse_value, small_integers_are_range_checked)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check u8, u16, i8 and i16 parsing at and beyond the type limits.");
    EXPECT_EQ(ValueAs<std::uint8_t>(ParseValue(KvsValue::Type::kU8, "0")), 0U);
    EXPECT_EQ(ValueAs<std::uint8_t>(ParseValue(KvsValue::Type::kU8, "255")), 255U);
    EXPECT_FALSE(ParseValue(KvsValue::Type::kU8, "256").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kU8, "-1").has_value());
    EXPECT_EQ(ValueAs<std::uint16_t>(ParseValue(KvsValue::Type::kU16, "65535")), 65535U);
    EXPECT_FALSE(ParseValue(KvsValue::Type::kU16, "65536").has_value());
    EXPECT_EQ(ValueAs<std::int8_t>(ParseValue(KvsValue::Type::kI8, "-128")), -128);
    EXPECT_EQ(ValueAs<std::int8_t>(ParseValue(KvsValue::Type::kI8, "127")), 127);
    EXPECT_FALSE(ParseValue(KvsValue::Type::kI8, "128").has_value());
    EXPECT_EQ(ValueAs<std::int16_t>(ParseValue(KvsValue::Type::kI16, "-32768")), -32768);
    EXPECT_FALSE(ParseValue(KvsValue::Type::kI16, "32768").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kU8, "1x").has_value());
}

TEST(kvs_tool_parse_value, f32_accepts_only_finite_decimal_numbers_in_range)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description",
                   "Check f32 parsing accepts finite decimals incl. subnormals and rejects overflow and underflow.");
    EXPECT_FLOAT_EQ(ValueAs<float>(ParseValue(KvsValue::Type::kF32, "3.4e38")), 3.4e38F);
    EXPECT_EQ(ValueAs<float>(ParseValue(KvsValue::Type::kF32, "3.40282356e38")), std::numeric_limits<float>::max());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF32, "3.40282357e38").has_value());
    EXPECT_EQ(ValueAs<float>(ParseValue(KvsValue::Type::kF32, "1e-45")), std::numeric_limits<float>::denorm_min());
    EXPECT_FLOAT_EQ(ValueAs<float>(ParseValue(KvsValue::Type::kF32, "-0.5")), -0.5F);
    EXPECT_FLOAT_EQ(ValueAs<float>(ParseValue(KvsValue::Type::kF32, "0")), 0.0F);
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF32, "3.5e38").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF32, "1e-50").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF32, "inf").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF32, "nan").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF32, "0x1p4").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF32, "+1").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF32, " 1").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF32, "").has_value());
}

TEST(kvs_tool_parse_value, f64_accepts_only_finite_decimal_numbers)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description",
                   "Check f64 parsing accepts finite decimals incl. subnormals and rejects overflow and underflow.");
    EXPECT_DOUBLE_EQ(ValueAs<double>(ParseValue(KvsValue::Type::kF64, "-1.5e3")), -1500.0);
    EXPECT_EQ(ValueAs<double>(ParseValue(KvsValue::Type::kF64, "1e-310")), std::strtod("1e-310", nullptr));
    EXPECT_EQ(ValueAs<double>(ParseValue(KvsValue::Type::kF64, "5e-324")), std::numeric_limits<double>::denorm_min());
    EXPECT_DOUBLE_EQ(ValueAs<double>(ParseValue(KvsValue::Type::kF64, "0")), 0.0);
    EXPECT_DOUBLE_EQ(ValueAs<double>(ParseValue(KvsValue::Type::kF64, "0.0")), 0.0);
    EXPECT_DOUBLE_EQ(ValueAs<double>(ParseValue(KvsValue::Type::kF64, "0e-400")), 0.0);
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF64, "1e-400").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF64, "-1e-400").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF64, "1e999").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF64, "-1e999").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF64, "nan").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF64, "inf").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF64, "0x1p4").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF64, "+1").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF64, " 1").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF64, "1.5x").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kF64, "").has_value());
}

TEST(kvs_tool_parse_value, bool_is_lowercase_and_str_is_verbatim)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check bool accepts only true/false and str keeps the text unchanged.");
    EXPECT_TRUE(ValueAs<bool>(ParseValue(KvsValue::Type::kBoolean, "true")));
    EXPECT_FALSE(ValueAs<bool>(ParseValue(KvsValue::Type::kBoolean, "false")));
    EXPECT_FALSE(ParseValue(KvsValue::Type::kBoolean, "True").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kBoolean, "1").has_value());
    EXPECT_EQ(ValueAs<std::string>(ParseValue(KvsValue::Type::kString, " hello world ")), " hello world ");
    EXPECT_EQ(ValueAs<std::string>(ParseValue(KvsValue::Type::kString, "")), "");
}

TEST(kvs_tool_parse_value, composite_types_have_no_text_form)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that null, arrays and objects cannot be parsed from a single line.");
    EXPECT_FALSE(ParseValue(KvsValue::Type::kNull, "null").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kNull, "").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kArray, "[]").has_value());
    EXPECT_FALSE(ParseValue(KvsValue::Type::kObject, "{}").has_value());
}

TEST(kvs_tool_parse_file_kind, accepts_only_menu_choices)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool, comp_req__kvs__storage_tool");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that only the menu choices 1 and 2 select a file kind.");
    EXPECT_EQ(ParseFileKind("1"), FileKind::kDefault);
    EXPECT_EQ(ParseFileKind("2"), FileKind::kStorage);
    EXPECT_FALSE(ParseFileKind("0").has_value());
    EXPECT_FALSE(ParseFileKind("3").has_value());
    EXPECT_FALSE(ParseFileKind("default").has_value());
    EXPECT_FALSE(ParseFileKind("").has_value());
}

TEST(kvs_tool_parse_instance_id, accepts_only_kvs_instance_range)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool, comp_req__kvs__storage_tool");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that instance ids are limited to 0..kMaxInstanceCount - 1.");
    EXPECT_EQ(ParseInstanceId("0"), 0U);
    EXPECT_EQ(ParseInstanceId("9"), 9U);
    EXPECT_FALSE(ParseInstanceId("10").has_value());
    EXPECT_FALSE(ParseInstanceId("-1").has_value());
    EXPECT_FALSE(ParseInstanceId("").has_value());
    EXPECT_FALSE(ParseInstanceId("1x").has_value());
}

class kvs_tool_files : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        const char* const test_tmpdir{score::os::Stdlib::instance().getenv("TEST_TMPDIR")};
        ASSERT_NE(test_tmpdir, nullptr);
        base_dir_ = score::filesystem::Path{test_tmpdir} /
                    std::string{::testing::UnitTest::GetInstance()->current_test_info()->name()};
        static_cast<void>(filesystem_.RemoveAll(base_dir_));
        ASSERT_TRUE(filesystem_.CreateDirectories(base_dir_).has_value());
        static_cast<void>(score::os::Stdlib::instance().unsetenv("KVS_CONFIG_PATH"));
    }

    void TearDown() override
    {
        const score::filesystem::Path out{OutDir()};
        if (FileExists(out))
        {
            static_cast<void>(
                filesystem_.Permissions(out, Perms::kReadWriteExecUser, score::filesystem::PermOptions::kReplace));
        }
        static_cast<void>(filesystem_.RemoveAll(base_dir_));
    }

    bool Run(const std::string& script)
    {
        std::istringstream in{script};
        return RunInteractive(in, output_, errors_, base_dir_);
    }

    score::filesystem::Path OutDir() const
    {
        return base_dir_ / std::string{"out"};
    }

    bool FileExists(const score::filesystem::Path& path) const
    {
        const auto exists{filesystem_.Exists(path)};
        return exists.has_value() && exists.value();
    }

    Perms FilePermissions(const score::filesystem::Path& path) const
    {
        const auto status{filesystem_.Status(path)};
        return status.has_value() ? status.value().Permissions() : Perms::kUnknown;
    }

    static std::string FileContent(const score::filesystem::Path& path)
    {
        std::ifstream file{path.Native(), std::ios::binary};
        return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    }

    // True if a directory entry starting with ".kvs_tool_tmp" exists in dir.
    static bool HasTemporaryDir(const score::filesystem::Path& dir)
    {
        for (const auto& entry : std::filesystem::directory_iterator{dir.Native()})
        {
            if (entry.path().filename().string().rfind(".kvs_tool_tmp", 0U) == 0U)
            {
                return true;
            }
        }
        return false;
    }

    // Opens the generated defaults through score::kvs; kRequired makes Build() verify the hash file.
    std::shared_ptr<Kvs> OpenDefaults(const std::size_t instance_id, const score::filesystem::Path& dir)
    {
        auto kvs{KvsBuilder{InstanceId{instance_id}}
                     .WorkingDir((base_dir_ / std::string{"working"}).Native())
                     .DefaultStorageDir(dir.Native())
                     .Defaults(KvsDefaults::kRequired)
                     .KvsLoad(KvsLoad::kIgnored)
                     .Build()};
        EXPECT_TRUE(kvs.has_value());
        return kvs.has_value() ? kvs.value() : nullptr;
    }

    // Opens the generated current data; kRequired makes Build() read the file and verify its hash.
    static std::shared_ptr<Kvs> OpenStorage(const std::size_t instance_id, const score::filesystem::Path& dir)
    {
        auto kvs{KvsBuilder{InstanceId{instance_id}}
                     .WorkingDir(dir.Native())
                     .Defaults(KvsDefaults::kIgnored)
                     .KvsLoad(KvsLoad::kRequired)
                     .Build()};
        EXPECT_TRUE(kvs.has_value());
        return kvs.has_value() ? kvs.value() : nullptr;
    }

    static void CloseKvs(std::shared_ptr<Kvs>& kvs, const std::size_t instance_id)
    {
        kvs.reset();
        static_cast<void>(Unregister(InstanceId{instance_id}));
    }

    score::filesystem::IStandardFilesystem& filesystem_{score::filesystem::IStandardFilesystem::instance()};
    score::filesystem::Path base_dir_{};
    std::ostringstream output_{};
    std::ostringstream errors_{};
};

TEST_F(kvs_tool_files, writes_defaults_loadable_by_kvs_after_reprompts)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check that invalid input is re-prompted and the defaults load through score::kvs.");
    const std::string script{
        "3\n"            // invalid file kind
        "1\n"            // default storage file
        "42\n"           // invalid instance id
        "3\n"            // instance id
        "\n"             // empty output dir
        "config\n"       // relative output dir
        "\n"             // empty key
        "app.count\n"    // key
        "int\n"          // invalid type
        "u32\n"          // type
        "-5\n"           // invalid u32
        "5\n"            // value
        "app.count\n"    // duplicate key
        "app.name\n"     // key
        "str\n"          // type
        "demo app\n"     // value
        "app.enabled\n"  // key
        "bool\n"         // type
        "true\n"         // value
        "app.ratio\n"    // key
        "f64\n"          // type
        "0.25\n"         // value
        "app.offset\n"   // key
        "i64\n"          // type
        "-7\n"           // value
        "exit\n"};

    ASSERT_TRUE(Run(script)) << errors_.str();

    EXPECT_NE(errors_.str().find("Invalid file kind '3'."), std::string::npos);
    EXPECT_EQ(output_.str().find("Invalid"), std::string::npos);
    const score::filesystem::Path output_dir{base_dir_ / std::string{"config"}};
    EXPECT_TRUE(FileExists(output_dir / std::string{"kvs_3_default.json"}));
    EXPECT_TRUE(FileExists(output_dir / std::string{"kvs_3_default.hash"}));
    EXPECT_FALSE(HasTemporaryDir(output_dir));

    auto kvs{OpenDefaults(3U, output_dir)};
    ASSERT_NE(kvs, nullptr);
    EXPECT_EQ(std::get<std::uint32_t>(kvs->GetDefaultValue("app.count").value().GetValue()), 5U);
    EXPECT_EQ(std::get<std::string>(kvs->GetDefaultValue("app.name").value().GetValue()), "demo app");
    EXPECT_TRUE(std::get<bool>(kvs->GetDefaultValue("app.enabled").value().GetValue()));
    EXPECT_DOUBLE_EQ(std::get<double>(kvs->GetDefaultValue("app.ratio").value().GetValue()), 0.25);
    EXPECT_EQ(std::get<std::int64_t>(kvs->GetDefaultValue("app.offset").value().GetValue()), -7);
    CloseKvs(kvs, 3U);
}

TEST_F(kvs_tool_files, top_level_keys_follow_kvs_key_rules)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__storage_tool");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that 33-byte and non-printable keys are re-prompted and 32-byte keys work.");
    const std::string key_32(kMaxKeyLengthBytes, 'k');
    const std::string key_33(kMaxKeyLengthBytes + 1U, 'k');
    ASSERT_TRUE(Run("2\n2\nout\n" + key_33 + "\nbad\x01key\n" + key_32 + "\ni32\n1\nexit\n")) << errors_.str();

    EXPECT_NE(errors_.str().find("longer than 32 bytes"), std::string::npos);
    EXPECT_NE(errors_.str().find("printable ASCII"), std::string::npos);
    auto kvs{OpenStorage(2U, OutDir())};
    ASSERT_NE(kvs, nullptr);
    EXPECT_EQ(std::get<std::int32_t>(kvs->GetValue(key_32).value().GetValue()), 1);
    const auto keys{kvs->GetAllKeys()};
    ASSERT_TRUE(keys.has_value());
    EXPECT_EQ(keys.value().size(), 1U);
    CloseKvs(kvs, 2U);
}

TEST_F(kvs_tool_files, default_files_are_read_only_and_storage_files_keep_flush_permissions)
{
    RecordProperty("PartiallyVerifies",
                   "comp_req__kvs__default_storage_permissions, comp_req__kvs__storage_file_permissions");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty("Description", "Check that default storage files are 0440 and storage files 0640.");
    ASSERT_TRUE(Run("1\n1\nout\nkey\ni32\n1\nexit\n")) << errors_.str();
    ASSERT_TRUE(Run("2\n1\nout\nkey\ni32\n1\nexit\n")) << errors_.str();

    EXPECT_EQ(FilePermissions(OutDir() / std::string{"kvs_1_default.json"}), kDefaultFilePermissions);
    EXPECT_EQ(FilePermissions(OutDir() / std::string{"kvs_1_default.hash"}), kDefaultFilePermissions);
    EXPECT_EQ(FilePermissions(OutDir() / std::string{"kvs_1_0.json"}), kStorageFilePermissions);
    EXPECT_EQ(FilePermissions(OutDir() / std::string{"kvs_1_0.hash"}), kStorageFilePermissions);
}

TEST_F(kvs_tool_files, overwrites_existing_read_only_default_files)
{
    RecordProperty("PartiallyVerifies",
                   "comp_req__kvs__default_value_cfg_tool, comp_req__kvs__default_storage_permissions");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check that read-only default storage files are replaced and stay read-only.");
    ASSERT_TRUE(Run("1\n4\nout\nold.key\ni32\n1\nexit\n")) << errors_.str();
    ASSERT_EQ(FilePermissions(OutDir() / std::string{"kvs_4_default.json"}), kDefaultFilePermissions);
    ASSERT_TRUE(Run("1\n4\nout\nnew.key\ni32\n2\nexit\n")) << errors_.str();

    EXPECT_EQ(FilePermissions(OutDir() / std::string{"kvs_4_default.json"}), kDefaultFilePermissions);
    EXPECT_EQ(FilePermissions(OutDir() / std::string{"kvs_4_default.hash"}), kDefaultFilePermissions);
    auto kvs{OpenDefaults(4U, OutDir())};
    ASSERT_NE(kvs, nullptr);
    EXPECT_FALSE(kvs->GetDefaultValue("old.key").has_value());
    EXPECT_EQ(std::get<std::int32_t>(kvs->GetDefaultValue("new.key").value().GetValue()), 2);
    CloseKvs(kvs, 4U);
}

TEST_F(kvs_tool_files, storage_file_kind_writes_current_data_loadable_by_kvs)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__storage_tool");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty("Description", "Check that storage files load as current data through score::kvs.");
    ASSERT_TRUE(Run("2\n6\nout\napp.count\nu64\n9\nexit\n")) << errors_.str();

    EXPECT_TRUE(FileExists(OutDir() / std::string{"kvs_6_0.json"}));
    EXPECT_TRUE(FileExists(OutDir() / std::string{"kvs_6_0.hash"}));
    EXPECT_FALSE(FileExists(OutDir() / std::string{"kvs_6_default.json"}));

    auto kvs{OpenStorage(6U, OutDir())};
    ASSERT_NE(kvs, nullptr);
    EXPECT_EQ(std::get<std::uint64_t>(kvs->GetValue("app.count").value().GetValue()), 9U);
    CloseKvs(kvs, 6U);
}

TEST_F(kvs_tool_files, nested_arrays_and_objects_round_trip)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool, comp_req__kvs__storage_tool");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that arrays in objects and objects in arrays load back unchanged.");
    const std::string script{
        "2\n7\nout\n"
        "config\n"   // top-level key
        "obj\n"      // object
        "ports\n"    //   member key
        "arr\n"      //   array
        "u32\n"      //     element type
        "80\n"       //     value
        "u32\n"      //     element type
        "443\n"      //     value
        "end\n"      //   closes array
        "name\n"     //   member key
        "str\n"      //   type
        "web\n"      //   value
        "end\n"      // closes object
        "servers\n"  // top-level key
        "arr\n"      // array
        "obj\n"      //   element: object
        "host\n"     //     member key
        "str\n"      //     type
        "a.local\n"  //     value
        "enabled\n"  //     member key
        "bool\n"     //     type
        "true\n"     //     value
        "end\n"      //   closes object
        "f64\n"      //   element type
        "1.5\n"      //   value
        "end\n"      // closes array
        "exit\n"};

    ASSERT_TRUE(Run(script)) << errors_.str();

    auto kvs{OpenStorage(7U, OutDir())};
    ASSERT_NE(kvs, nullptr);

    const auto config{kvs->GetValue("config")};
    ASSERT_TRUE(config.has_value());
    ASSERT_EQ(config.value().GetType(), KvsValue::Type::kObject);
    const auto& ports{std::get<KvsValue::Array>(Member(config.value(), "ports").GetValue())};
    ASSERT_EQ(ports.size(), 2U);
    EXPECT_EQ(std::get<std::uint32_t>(ports[0].GetValue()), 80U);
    EXPECT_EQ(std::get<std::uint32_t>(ports[1].GetValue()), 443U);
    EXPECT_EQ(std::get<std::string>(Member(config.value(), "name").GetValue()), "web");

    const auto servers{kvs->GetValue("servers")};
    ASSERT_TRUE(servers.has_value());
    const auto& server_list{std::get<KvsValue::Array>(servers.value().GetValue())};
    ASSERT_EQ(server_list.size(), 2U);
    EXPECT_EQ(std::get<std::string>(Member(server_list[0], "host").GetValue()), "a.local");
    EXPECT_TRUE(std::get<bool>(Member(server_list[0], "enabled").GetValue()));
    EXPECT_DOUBLE_EQ(std::get<double>(server_list[1].GetValue()), 1.5);
    CloseKvs(kvs, 7U);
}

TEST_F(kvs_tool_files, nested_prompts_are_indented_and_invalid_input_reprompts_at_same_level)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check nested prompt indentation and re-prompts for invalid nested input.");
    const std::string script{
        "2\n8\nout\n"
        "settings\n"
        "obj\n"
        "level\n"  // member key
        "nope\n"   // invalid type
        "i32\n"    // type
        "x\n"      // invalid value
        "1\n"      // value
        "level\n"  // duplicate member key
        " pad\n"   // whitespace member key
        "exit\n"   // "exit" is an ordinary member key inside an object
        "arr\n"    // array
        "end\n"    // empty array
        "end\n"    // closes object
        "exit\n"};

    ASSERT_TRUE(Run(script)) << errors_.str();

    EXPECT_NE(output_.str().find("Type [u8|u16|u32|u64|i8|i16|i32|i64|f32|f64|bool|str|null|arr|obj]: "),
              std::string::npos);
    EXPECT_NE(output_.str().find("  Member key ('end' to close object): "), std::string::npos);
    EXPECT_NE(
        output_.str().find("    Element type [u8|u16|u32|u64|i8|i16|i32|i64|f32|f64|bool|str|null|arr|obj|end]: "),
        std::string::npos);
    EXPECT_NE(errors_.str().find("  Invalid type 'nope'."), std::string::npos);
    EXPECT_NE(errors_.str().find("  Invalid value 'x' for the selected type."), std::string::npos);
    EXPECT_NE(errors_.str().find("  Invalid key: key 'level' was already entered."), std::string::npos);

    auto kvs{OpenStorage(8U, OutDir())};
    ASSERT_NE(kvs, nullptr);
    const auto settings{kvs->GetValue("settings")};
    ASSERT_TRUE(settings.has_value());
    const auto& members{std::get<KvsValue::Object>(settings.value().GetValue())};
    ASSERT_EQ(members.size(), 2U);
    EXPECT_EQ(std::get<std::int32_t>(Member(settings.value(), "level").GetValue()), 1);
    EXPECT_TRUE(std::get<KvsValue::Array>(Member(settings.value(), "exit").GetValue()).empty());
    CloseKvs(kvs, 8U);
}

TEST_F(kvs_tool_files, every_type_round_trips)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool, comp_req__kvs__storage_tool");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that a value of every KVS type loads back with its type and value.");
    const std::string script{
        "2\n5\nout\n"
        "v.u8\nu8\n200\n"
        "v.u16\nu16\n60000\n"
        "v.u32\nu32\n4000000000\n"
        "v.u64\nu64\n18446744073709551615\n"
        "v.i8\ni8\n-100\n"
        "v.i16\ni16\n-30000\n"
        "v.i32\ni32\n-2000000000\n"
        "v.i64\ni64\n-9223372036854775808\n"
        "v.f32\nf32\n1.5\n"
        "v.f64\nf64\n-2.25\n"
        "v.bool\nbool\nfalse\n"
        "v.str\nstr\ntext\n"
        "v.null\nnull\n"  // no value prompt for null
        "v.arr\narr\nnull\ni8\n-1\nend\n"
        "v.obj\nobj\nnothing\nnull\nsmall\nu16\n7\nend\n"
        "exit\n"};

    ASSERT_TRUE(Run(script)) << errors_.str();
    EXPECT_EQ(errors_.str().find("Invalid"), std::string::npos) << errors_.str();

    auto kvs{OpenStorage(5U, OutDir())};
    ASSERT_NE(kvs, nullptr);
    const auto value_of{[&kvs](const std::string& key, const KvsValue::Type type) {
        auto value{kvs->GetValue(key)};
        EXPECT_TRUE(value.has_value()) << key;
        EXPECT_EQ(value.value().GetType(), type) << key;
        return value.value();
    }};
    EXPECT_EQ(std::get<std::uint8_t>(value_of("v.u8", KvsValue::Type::kU8).GetValue()), 200U);
    EXPECT_EQ(std::get<std::uint16_t>(value_of("v.u16", KvsValue::Type::kU16).GetValue()), 60000U);
    EXPECT_EQ(std::get<std::uint32_t>(value_of("v.u32", KvsValue::Type::kU32).GetValue()), 4000000000U);
    EXPECT_EQ(std::get<std::uint64_t>(value_of("v.u64", KvsValue::Type::kU64).GetValue()),
              std::numeric_limits<std::uint64_t>::max());
    EXPECT_EQ(std::get<std::int8_t>(value_of("v.i8", KvsValue::Type::kI8).GetValue()), -100);
    EXPECT_EQ(std::get<std::int16_t>(value_of("v.i16", KvsValue::Type::kI16).GetValue()), -30000);
    EXPECT_EQ(std::get<std::int32_t>(value_of("v.i32", KvsValue::Type::kI32).GetValue()), -2000000000);
    EXPECT_EQ(std::get<std::int64_t>(value_of("v.i64", KvsValue::Type::kI64).GetValue()),
              std::numeric_limits<std::int64_t>::min());
    EXPECT_FLOAT_EQ(std::get<float>(value_of("v.f32", KvsValue::Type::kF32).GetValue()), 1.5F);
    EXPECT_DOUBLE_EQ(std::get<double>(value_of("v.f64", KvsValue::Type::kF64).GetValue()), -2.25);
    EXPECT_FALSE(std::get<bool>(value_of("v.bool", KvsValue::Type::kBoolean).GetValue()));
    EXPECT_EQ(std::get<std::string>(value_of("v.str", KvsValue::Type::kString).GetValue()), "text");
    EXPECT_TRUE(std::holds_alternative<std::nullptr_t>(value_of("v.null", KvsValue::Type::kNull).GetValue()));

    const KvsValue array{value_of("v.arr", KvsValue::Type::kArray)};
    const auto& elements{std::get<KvsValue::Array>(array.GetValue())};
    ASSERT_EQ(elements.size(), 2U);
    EXPECT_EQ(elements[0].GetType(), KvsValue::Type::kNull);
    EXPECT_EQ(elements[1].GetType(), KvsValue::Type::kI8);
    EXPECT_EQ(std::get<std::int8_t>(elements[1].GetValue()), -1);

    const KvsValue object{value_of("v.obj", KvsValue::Type::kObject)};
    EXPECT_EQ(Member(object, "nothing").GetType(), KvsValue::Type::kNull);
    EXPECT_EQ(Member(object, "small").GetType(), KvsValue::Type::kU16);
    EXPECT_EQ(std::get<std::uint16_t>(Member(object, "small").GetValue()), 7U);
    CloseKvs(kvs, 5U);
}

TEST_F(kvs_tool_files, null_has_no_value_prompt)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that selecting null asks for the next key without a value prompt.");
    ASSERT_TRUE(Run("2\n5\nout\nnothing\nnull\nexit\n")) << errors_.str();

    EXPECT_EQ(output_.str().find("Value: "), std::string::npos);
    auto kvs{OpenStorage(5U, OutDir())};
    ASSERT_NE(kvs, nullptr);
    EXPECT_EQ(kvs->GetValue("nothing").value().GetType(), KvsValue::Type::kNull);
    CloseKvs(kvs, 5U);
}

TEST_F(kvs_tool_files, empty_array_and_object_are_stored)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__storage_tool");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that empty arrays and objects are stored and load back empty.");
    ASSERT_TRUE(Run("2\n9\nout\nlist\narr\nend\nmap\nobj\nend\nexit\n")) << errors_.str();

    auto kvs{OpenStorage(9U, OutDir())};
    ASSERT_NE(kvs, nullptr);
    const auto list{kvs->GetValue("list")};
    ASSERT_TRUE(list.has_value());
    EXPECT_TRUE(std::get<KvsValue::Array>(list.value().GetValue()).empty());
    const auto map{kvs->GetValue("map")};
    ASSERT_TRUE(map.has_value());
    EXPECT_TRUE(std::get<KvsValue::Object>(map.value().GetValue()).empty());
    CloseKvs(kvs, 9U);
}

TEST_F(kvs_tool_files, end_of_input_before_exit_writes_nothing)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check that ending the input before 'exit' writes no files.");
    EXPECT_FALSE(Run("1\n5\nout\nsome.key\ni32\n1\n"));

    EXPECT_NE(errors_.str().find("nothing written"), std::string::npos);
    EXPECT_FALSE(FileExists(OutDir() / std::string{"kvs_5_default.json"}));
    EXPECT_FALSE(FileExists(OutDir() / std::string{"kvs_5_default.hash"}));
}

TEST_F(kvs_tool_files, end_of_input_inside_nested_value_writes_nothing)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check that ending the input inside an array or object writes no files.");
    EXPECT_FALSE(Run("1\n5\nout\nouter\nobj\ninner\narr\ni32\n1\n"));

    EXPECT_FALSE(FileExists(OutDir() / std::string{"kvs_5_default.json"}));
    EXPECT_FALSE(FileExists(OutDir() / std::string{"kvs_5_default.hash"}));
}

TEST_F(kvs_tool_files, unwritable_output_dir_fails_and_keeps_existing_files)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check that an unwritable output directory fails without changing existing files.");
    const std::vector<Entry> old_entries{{"key", KvsValue{std::int32_t{1}}}};
    ASSERT_TRUE(WriteFiles(FileKind::kStorage, 3U, OutDir(), old_entries, errors_)) << errors_.str();
    const std::string old_json{FileContent(OutDir() / std::string{"kvs_3_0.json"})};
    const std::string old_hash{FileContent(OutDir() / std::string{"kvs_3_0.hash"})};
    ASSERT_TRUE(
        filesystem_.Permissions(OutDir(), Perms::kReadUser | Perms::kExecUser, score::filesystem::PermOptions::kReplace)
            .has_value());

    const std::vector<Entry> new_entries{{"key", KvsValue{std::int32_t{2}}}};
    EXPECT_FALSE(WriteFiles(FileKind::kStorage, 3U, OutDir(), new_entries, errors_));

    EXPECT_NE(errors_.str().find("cannot create a temporary directory"), std::string::npos);
    EXPECT_FALSE(HasTemporaryDir(OutDir()));
    EXPECT_EQ(FileContent(OutDir() / std::string{"kvs_3_0.json"}), old_json);
    EXPECT_EQ(FileContent(OutDir() / std::string{"kvs_3_0.hash"}), old_hash);
}

TEST_F(kvs_tool_files, json_target_is_directory_fails_and_keeps_hash)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check that a failing .json rename leaves the existing .hash and no temp dir.");
    ASSERT_TRUE(
        filesystem_.CreateDirectories(OutDir() / std::string{"kvs_3_default.json"} / std::string{"x"}).has_value());
    {
        std::ofstream hash{(OutDir() / std::string{"kvs_3_default.hash"}).Native(), std::ios::binary};
        hash << "old";
    }

    const std::vector<Entry> entries{{"key", KvsValue{true}}};
    EXPECT_FALSE(WriteFiles(FileKind::kDefault, 3U, OutDir(), entries, errors_));

    EXPECT_NE(errors_.str().find("cannot move"), std::string::npos);
    EXPECT_FALSE(HasTemporaryDir(OutDir()));
    EXPECT_EQ(FileContent(OutDir() / std::string{"kvs_3_default.hash"}), "old");
}

TEST_F(kvs_tool_files, hash_target_is_directory_reports_inconsistent_pair)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_value_cfg_tool");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check that a failing .hash rename is reported as an inconsistent pair.");
    ASSERT_TRUE(
        filesystem_.CreateDirectories(OutDir() / std::string{"kvs_3_default.hash"} / std::string{"x"}).has_value());

    const std::vector<Entry> entries{{"key", KvsValue{true}}};
    EXPECT_FALSE(WriteFiles(FileKind::kDefault, 3U, OutDir(), entries, errors_));

    EXPECT_NE(errors_.str().find("inconsistent and must be regenerated"), std::string::npos);
    EXPECT_FALSE(HasTemporaryDir(OutDir()));
}

}  // namespace
}  // namespace score::kvs::tool
