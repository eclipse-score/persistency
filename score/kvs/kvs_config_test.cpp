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

// Tests for the configuration-by-file merge applied by KvsBuilder::Build() with the production parser:
// precedence file entry > builder setter > built-in default, storage limit and the error paths.
// Parser tests live in kvs_config_parser_test.cpp.

#include "score/kvs/kvs.h"
#include "score/kvs/kvs_builder.h"
#include "score/kvs/kvs_config_general_test.h"
#include "score/kvs/kvs_value.h"

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

using namespace score::kvs;

namespace
{

// Test double: records the working directory it receives and either fails, applies no entry (empty working_dir), or
// applies an entry that sets the given working directory.
class FakeConfigParser final : public KvsConfigParser
{
  public:
    explicit FakeConfigParser(std::optional<ErrorCode> error, std::string working_dir = {})
        : error_{error}, working_dir_{std::move(working_dir)}
    {
    }

    score::Result<ConfigEntryStatus> ParseConfigs(KvsOpenParameters& params) noexcept override
    {
        ++call_count_;
        received_working_dir_ = params.working_dir;
        if (error_.has_value())
        {
            return score::MakeUnexpected(*error_);
        }
        if (working_dir_.empty())
        {
            return ConfigEntryStatus::kNotFound;
        }
        params.working_dir = working_dir_;
        return ConfigEntryStatus::kApplied;
    }

    [[nodiscard]] std::size_t CallCount() const noexcept
    {
        return call_count_;
    }

    [[nodiscard]] const std::string& ReceivedWorkingDir() const noexcept
    {
        return received_working_dir_;
    }

  private:
    std::optional<ErrorCode> error_;
    std::string working_dir_;
    std::size_t call_count_{0U};
    std::string received_working_dir_;
};

// snapshot_count_limit written by file entries; differs from the built-in default.
constexpr std::size_t kFileSnapshotMaxCount{1U};

// `"working_dir": "<dir>"` member of a configuration entry.
std::string StoragePath(const std::string& dir)
{
    return R"("working_dir": ")" + dir + R"(")";
}

// Name of the current KVS file of `kTestInstanceId`.
std::string TestInstanceKvsFileName()
{
    return "kvs_" + std::to_string(kTestInstanceId) + "_0.json";
}

// Full path of the current KVS file of an opened instance.
std::string CurrentKvsFile(const Kvs& kvs)
{
    const auto path{kvs.KvsFilePath(SnapshotId{0U})};
    return path.has_value() ? std::string{path.value().Native()} : std::string{};
}

bool IsInside(const std::string& file, const std::string& dir)
{
    return file.rfind(dir + "/", 0U) == 0U;
}

using kvs_config_builder = KvsConfigTest;

}  // namespace

TEST_F(kvs_config_builder, no_entry_for_instance_keeps_builder_settings)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints_priority");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check a file without an entry for the instance keeps the builder settings.");
    // The configuration only names another instance, so the code configuration applies unchanged.
    SetConfigEnv(WriteConfig(Doc(R"([{"instance_id": 9, "snapshot_count_limit": 0}])")));
    const std::string dir{SubDir("data")};

    auto kvs{KvsBuilder{kTestInstanceId}.WorkingDir(dir).SnapshotMaxCount(1U).Build()};
    ASSERT_TRUE(kvs);
    EXPECT_EQ(kvs.value()->SnapshotMaxCount(), 1U);
    EXPECT_TRUE(kvs.value()->SetValue("k", KvsValue{"v"}));
    EXPECT_TRUE(kvs.value()->Flush());
    EXPECT_TRUE(IsInside(CurrentKvsFile(*kvs.value()), dir));
}

TEST_F(kvs_config_builder, no_entry_without_settings_uses_built_in_defaults)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints_priority");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description",
                   "Check an instance without file entry or builder settings uses the built-in defaults.");
    SetConfigEnv(WriteConfig(Doc(R"([{"instance_id": 9}])")));
    const std::string dir{SubDir("data")};

    auto kvs{KvsBuilder{kTestInstanceId}.WorkingDir(dir).Build()};
    ASSERT_TRUE(kvs);
    EXPECT_EQ(kvs.value()->SnapshotMaxCount(), kDefaultMaxSnapshots);
    EXPECT_TRUE(kvs.value()->SetValue("k", KvsValue{"v"}));
    EXPECT_TRUE(kvs.value()->Flush());
}

TEST_F(kvs_config_builder, file_entry_overrides_every_builder_setting_it_specifies)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints_priority");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description",
                   "Check every field set in the file entry overrides the corresponding builder setting.");
    const std::string code_dir{SubDir("code_dir")};
    const std::string file_dir{SubDir("file_dir")};
    SetConfigEnv(WriteConfig(TestInstanceDoc(StoragePath(file_dir) + R"(, "snapshot_count_limit": 2)")));

    auto kvs{KvsBuilder{kTestInstanceId}.WorkingDir(code_dir).SnapshotMaxCount(1U).Build()};
    ASSERT_TRUE(kvs);
    EXPECT_EQ(kvs.value()->SnapshotMaxCount(), 2U);
    EXPECT_TRUE(kvs.value()->SetValue("k", KvsValue{"v"}));
    EXPECT_TRUE(kvs.value()->Flush());
    EXPECT_TRUE(Exists(file_dir + "/" + TestInstanceKvsFileName()));
    EXPECT_TRUE(ListDir(code_dir).empty());
}

TEST_F(kvs_config_builder, absent_file_fields_keep_builder_settings)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints_priority");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check builder settings are kept for fields that the file entry does not set.");
    const std::string code_dir{SubDir("code_dir")};
    const std::string file_dir{SubDir("file_dir")};
    SetConfigEnv(WriteConfig(TestInstanceDoc(StoragePath(file_dir))));

    auto kvs{KvsBuilder{kTestInstanceId}.WorkingDir(code_dir).SnapshotMaxCount(2U).Build()};
    ASSERT_TRUE(kvs);
    EXPECT_EQ(kvs.value()->SnapshotMaxCount(), 2U);
    ASSERT_TRUE(kvs.value()->SetValue("k", KvsValue{"v"}));
    ASSERT_TRUE(kvs.value()->Flush());
    EXPECT_TRUE(IsInside(CurrentKvsFile(*kvs.value()), file_dir));
    EXPECT_TRUE(ListDir(code_dir).empty());
}

TEST_F(kvs_config_builder, file_need_defaults_optional_overrides_builder_required)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints_priority, comp_req__kvs__default_value_cfg");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description",
                   "Check default_load_policy optional in the file overrides a required builder setting.");
    SetConfigEnv(WriteConfig(TestInstanceDoc(StoragePath(SubDir("data")) + R"(, "default_load_policy": "optional")")));

    EXPECT_TRUE(KvsBuilder{kTestInstanceId}.Defaults(KvsDefaults::kRequired).Build());
}

TEST_F(kvs_config_builder, file_need_defaults_required_overrides_builder_optional)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints_priority, comp_req__kvs__default_value_cfg");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description",
                   "Check default_load_policy required in the file overrides an optional builder setting.");
    SetConfigEnv(WriteConfig(TestInstanceDoc(StoragePath(SubDir("data")) + R"(, "default_load_policy": "required")")));

    auto kvs{KvsBuilder{kTestInstanceId}.Defaults(KvsDefaults::kOptional).Build()};
    ASSERT_FALSE(kvs);
    EXPECT_EQ(CodeOf(kvs), ErrorCode::kKvsFileReadError);
}

TEST_F(kvs_config_builder, file_need_kvs_required_fails_without_kvs_file)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints_priority, comp_req__kvs__open_need_kvs_behavior");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description",
                   "Check current_load_policy required in the file fails the build when the KVS file is missing.");
    SetConfigEnv(WriteConfig(TestInstanceDoc(StoragePath(SubDir("data")) + R"(, "current_load_policy": "required")")));

    auto kvs{KvsBuilder{kTestInstanceId}.Build()};
    ASSERT_FALSE(kvs);
    EXPECT_EQ(CodeOf(kvs), ErrorCode::kKvsFileReadError);
}

TEST_F(kvs_config_builder, file_need_kvs_optional_overrides_builder_required)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints_priority, comp_req__kvs__open_need_kvs_behavior");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description",
                   "Check current_load_policy optional in the file overrides a required builder setting.");
    SetConfigEnv(WriteConfig(TestInstanceDoc(StoragePath(SubDir("data")) + R"(, "current_load_policy": "optional")")));

    EXPECT_TRUE(KvsBuilder{kTestInstanceId}.KvsLoad(KvsLoad::kRequired).Build());
}

TEST_F(kvs_config_builder, invalid_file_fails_build_and_writes_nothing)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check an invalid configuration file fails the build without writing storage files.");
    const std::string dir{SubDir("data")};
    SetConfigEnv(WriteConfig(TestInstanceDoc(R"("snapshot_count_limit": 4)")));

    auto kvs{KvsBuilder{kTestInstanceId}.WorkingDir(dir).Build()};
    ASSERT_FALSE(kvs);
    EXPECT_EQ(CodeOf(kvs), ErrorCode::kInvalidConfiguration);
    EXPECT_TRUE(ListDir(dir).empty());
}

TEST_F(kvs_config_builder, malformed_json_fails_build)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check a configuration file that is not valid JSON fails the build.");
    SetConfigEnv(WriteConfig("[1,"));

    auto kvs{KvsBuilder{kTestInstanceId}.Build()};
    ASSERT_FALSE(kvs);
    EXPECT_EQ(CodeOf(kvs), ErrorCode::kJsonParserError);
}

TEST_F(kvs_config_builder, set_but_missing_target_fails_build_with_file_not_found)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check a KVS_CONFIG_PATH naming a missing target fails the build.");
    SetConfigEnv(PathOf("missing.json"));

    auto kvs{KvsBuilder{kTestInstanceId}.Build()};
    ASSERT_FALSE(kvs);
    EXPECT_EQ(CodeOf(kvs), ErrorCode::kFileNotFound);
}

TEST_F(kvs_config_builder, failed_build_does_not_register_instance)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints, comp_req__kvs__multi_instance");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description",
                   "Check a configuration error registers nothing, so a later valid build opens the instance.");
    // A configuration error is reported before the registry is touched, so a later build with a valid
    // configuration opens the instance with the parameters of that configuration.
    const std::string dir{SubDir("data")};
    SetConfigEnv(WriteConfig(TestInstanceDoc(R"("snapshot_count_limit": 4)")));
    ASSERT_FALSE(KvsBuilder{kTestInstanceId}.WorkingDir(dir).Build());

    SetConfigEnv(WriteConfig(TestInstanceDoc(R"("snapshot_count_limit": 2)")));
    auto kvs{KvsBuilder{kTestInstanceId}.WorkingDir(dir).Build()};
    ASSERT_TRUE(kvs);
    EXPECT_EQ(kvs.value()->SnapshotMaxCount(), 2U);
}

TEST_F(kvs_config_builder, build_twice_on_same_builder_keeps_file_directory_override)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints_priority");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty("Description",
                   "Check a second build of the same builder applies the file entry again and reuses the instance.");
    const std::string code_dir{SubDir("code_dir")};
    const std::string file_dir{SubDir("file_dir")};
    SetConfigEnv(WriteConfig(TestInstanceDoc(StoragePath(file_dir))));

    KvsBuilder builder{kTestInstanceId};
    builder.WorkingDir(code_dir);

    auto first{builder.Build()};
    ASSERT_TRUE(first);
    ASSERT_TRUE(first.value()->SetValue("k", KvsValue{"v"}));
    ASSERT_TRUE(first.value()->Flush());

    // The second build applies the same file entry, so it matches the registered parameters.
    auto second{builder.Build()};
    ASSERT_TRUE(second);
    EXPECT_EQ(second.value(), first.value());
    EXPECT_TRUE(IsInside(CurrentKvsFile(*second.value()), file_dir));
    EXPECT_TRUE(ListDir(code_dir).empty());
}

TEST_F(kvs_config_builder, file_max_storage_size_bytes_is_enforced_by_opened_kvs)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty("Description", "Check storage_quota from the file limits the storage size of the opened instance.");
    constexpr std::size_t kFileLimitBytes{512U};
    SetConfigEnv(WriteConfig(
        TestInstanceDoc(StoragePath(SubDir("data")) + R"(, "storage_quota": )" + std::to_string(kFileLimitBytes))));

    auto kvs{KvsBuilder{kTestInstanceId}.Build()};
    ASSERT_TRUE(kvs);

    ASSERT_TRUE(kvs.value()->SetValue("small", KvsValue{"v"}));
    EXPECT_TRUE(kvs.value()->CalculatePotentialSize());

    ASSERT_TRUE(kvs.value()->SetValue("big", KvsValue{std::string(2U * kFileLimitBytes, 'x')}));
    auto size_result{kvs.value()->CalculatePotentialSize()};
    ASSERT_FALSE(size_result);
    EXPECT_EQ(CodeOf(size_result), ErrorCode::kOutOfStorageSpace);
    auto flush_result{kvs.value()->Flush()};
    ASSERT_FALSE(flush_result);
    EXPECT_EQ(CodeOf(flush_result), ErrorCode::kOutOfStorageSpace);
}

TEST_F(kvs_config_builder, file_max_storage_size_bytes_does_not_leak_to_other_instances)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints, comp_req__kvs__multi_instance");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty("Description", "Check the storage limit of one file entry does not apply to other instances.");
    // Control for the test above: an instance without a file entry has no storage limit.
    constexpr std::size_t kFileLimitBytes{512U};
    const std::string dir{SubDir("data")};
    SetConfigEnv(
        WriteConfig(TestInstanceDoc(StoragePath(dir) + R"(, "storage_quota": )" + std::to_string(kFileLimitBytes))));

    auto kvs{KvsBuilder{kTestInstanceId + 1U}.WorkingDir(dir).Build()};
    ASSERT_TRUE(kvs);

    ASSERT_TRUE(kvs.value()->SetValue("big", KvsValue{std::string(2U * kFileLimitBytes, 'x')}));
    EXPECT_TRUE(kvs.value()->CalculatePotentialSize());
}

TEST_F(kvs_config_builder, directory_env_var_drives_build_end_to_end)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints, comp_req__kvs__constraints_priority");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty("Description",
                   "Check a configuration directory drives the build and data persists across reopening.");
    // KVS_CONFIG_PATH names a directory: the document inside it must be discovered by Build().
    const std::string cfg_home{SubDir("cfg_home")};
    const std::string file_dir{SubDir("file_dir")};
    const std::string code_dir{SubDir("code_dir")};
    WriteFile("cfg_home/" + std::string{kKvsConfigFileName},
              TestInstanceDoc(StoragePath(file_dir) + R"(, "snapshot_count_limit": )" +
                              std::to_string(kFileSnapshotMaxCount)));
    SetConfigEnv(cfg_home);

    auto kvs{KvsBuilder{kTestInstanceId}.WorkingDir(code_dir).Build()};
    ASSERT_TRUE(kvs);
    EXPECT_EQ(kvs.value()->SnapshotMaxCount(), kFileSnapshotMaxCount);
    ASSERT_TRUE(kvs.value()->SetValue("k", KvsValue{"v"}));
    ASSERT_TRUE(kvs.value()->Flush());
    EXPECT_TRUE(IsInside(CurrentKvsFile(*kvs.value()), file_dir));
    EXPECT_TRUE(ListDir(code_dir).empty());

    // Data written through the file configuration is read back by a fresh instance with the same configuration.
    kvs.value().reset();
    ASSERT_TRUE(Unregister(kTestInstanceId));
    auto reopened{KvsBuilder{kTestInstanceId}.Build()};
    ASSERT_TRUE(reopened);
    auto value{reopened.value()->GetValue("k")};
    ASSERT_TRUE(value);
    EXPECT_EQ(std::get<std::string>(value.value().GetValue()), "v");
}

TEST_F(kvs_config_builder, injected_parser_error_is_propagated_and_registers_nothing)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check an injected parser error is returned by the build and nothing is registered.");
    const auto parser{std::make_shared<FakeConfigParser>(ErrorCode::kInvalidConfiguration)};
    const std::string dir{SubDir("data")};

    auto kvs{KvsBuilder(InstanceId{kTestInstanceId}, parser).WorkingDir(dir).Build()};
    ASSERT_FALSE(kvs);
    EXPECT_EQ(static_cast<ErrorCode>(*kvs.error()), ErrorCode::kInvalidConfiguration);
    EXPECT_EQ(parser->CallCount(), 1U);
    EXPECT_TRUE(ListDir(dir).empty());
    EXPECT_FALSE(Unregister(kTestInstanceId));
}

TEST_F(kvs_config_builder, injected_parser_entry_is_applied_to_opened_kvs)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints_priority");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty("Description", "Check the entry applied by an injected parser takes effect on the opened instance.");
    const std::string code_dir{SubDir("code")};
    const std::string file_dir{SubDir("file")};
    const auto parser{std::make_shared<FakeConfigParser>(std::nullopt, file_dir)};

    auto kvs{KvsBuilder(InstanceId{kTestInstanceId}, parser).WorkingDir(code_dir).Build()};
    ASSERT_TRUE(kvs);
    EXPECT_EQ(parser->CallCount(), 1U);
    EXPECT_TRUE(kvs.value()->SetValue("k", KvsValue{"v"}));
    EXPECT_TRUE(kvs.value()->Flush());
    EXPECT_TRUE(IsInside(CurrentKvsFile(*kvs.value()), file_dir));
    EXPECT_TRUE(ListDir(code_dir).empty());
}

TEST_F(kvs_config_builder, injected_parser_overrides_a_copy_and_keeps_builder_settings)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints_priority");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty("Description",
                   "Check every build passes the builder's own settings to the parser, not a previous result.");
    const std::string code_dir{SubDir("code")};
    const auto parser{std::make_shared<FakeConfigParser>(std::nullopt, SubDir("file"))};
    KvsBuilder builder{InstanceId{kTestInstanceId}, parser};
    builder.WorkingDir(code_dir);

    // Each Build() hands the builder's own settings to the parser, even after an earlier entry was applied.
    auto first{builder.Build()};
    ASSERT_TRUE(first);
    EXPECT_EQ(parser->ReceivedWorkingDir(), code_dir);
    auto second{builder.Build()};
    ASSERT_TRUE(second);
    EXPECT_EQ(parser->CallCount(), 2U);
    EXPECT_EQ(parser->ReceivedWorkingDir(), code_dir);
}

TEST_F(kvs_config_builder, out_of_range_instance_id_is_reported_before_parsing)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__multi_instance");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check an out-of-range instance ID is rejected before the configuration is parsed.");
    const auto parser{std::make_shared<FakeConfigParser>(std::nullopt)};

    auto kvs{KvsBuilder(InstanceId{kMaxInstanceCount}, parser).Build()};
    ASSERT_FALSE(kvs);
    EXPECT_EQ(static_cast<ErrorCode>(*kvs.error()), ErrorCode::kInvalidInstanceId);
    EXPECT_EQ(parser->CallCount(), 0U);
}

TEST_F(kvs_config_builder, null_injected_parser_falls_back_to_default_parser)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty("Description", "Check a null injected parser falls back to the default configuration file parser.");
    // The default parser reads KVS_CONFIG_PATH, so its entry for the instance is applied.
    const std::string code_dir{SubDir("code")};
    const std::string file_dir{SubDir("file")};
    SetConfigEnv(WriteConfig(TestInstanceDoc(StoragePath(file_dir))));

    auto kvs{KvsBuilder(InstanceId{kTestInstanceId}, nullptr).WorkingDir(code_dir).Build()};
    ASSERT_TRUE(kvs);
    EXPECT_TRUE(kvs.value()->SetValue("k", KvsValue{"v"}));
    EXPECT_TRUE(kvs.value()->Flush());
    EXPECT_TRUE(IsInside(CurrentKvsFile(*kvs.value()), file_dir));
}
