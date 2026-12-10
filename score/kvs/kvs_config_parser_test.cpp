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

// Unit tests for the configuration-by-file parser. Every test goes through the public
// KvsConfigParserImpl::ParseConfigs(): KVS_CONFIG_PATH discovery and the working-directory fallback, document parsing
// and validation (including every invalid document of the error table below), and instance lookup.

#include "score/filesystem/filesystem.h"
#include "score/kvs/internal/kvs_config_parser_impl.h"
#include "score/kvs/kvs_config_general_test.h"

#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <fstream>
#include <optional>
#include <string>

using namespace score::kvs;

namespace
{

// Whether the fallback configuration `etc/<config file>` exists in the current working directory, in which case
// ParseConfigs() would read it when KVS_CONFIG_PATH is unset. Tests that need "no configuration file" skip instead of
// failing on such a machine.
bool FallbackConfigExists()
{
    const auto fs{score::filesystem::FilesystemFactory{}.CreateInstance()};
    const auto exists{fs.standard->Exists(score::filesystem::Path{"etc"} / std::string{kKvsConfigFileName})};
    return exists.has_value() && exists.value();
}

// Changes the working directory for the lifetime of the object.
class ScopedWorkingDirectory
{
  public:
    explicit ScopedWorkingDirectory(const std::string& dir)
    {
        std::array<char, 4096U> buffer{};
        if (::getcwd(buffer.data(), buffer.size()) != nullptr)
        {
            previous_ = buffer.data();
        }
        EXPECT_EQ(::chdir(dir.c_str()), 0);
    }
    ~ScopedWorkingDirectory()
    {
        if (!previous_.empty())
        {
            static_cast<void>(::chdir(previous_.c_str()));
        }
    }
    ScopedWorkingDirectory(const ScopedWorkingDirectory&) = delete;
    ScopedWorkingDirectory& operator=(const ScopedWorkingDirectory&) = delete;

  private:
    std::string previous_;
};

// Open parameters with non-default values everywhere, so that tests can tell a field set by the file from a field
// the file leaves untouched.
KvsOpenParameters BaseParams(const std::size_t instance_id)
{
    KvsOpenParameters params{instance_id};
    params.snapshot_id = 2U;
    params.current_load_policy = KvsLoad::kIgnored;
    params.default_load_policy = KvsDefaults::kIgnored;
    params.working_dir = "./base_dir/";
    params.storage_quota = 777U;
    params.snapshot_count_limit = 2U;
    return params;
}

// Expects every member of actual except instance_id to equal the one of expected.
void ExpectSameOptions(const KvsOpenParameters& actual, const KvsOpenParameters& expected)
{
    EXPECT_EQ(actual.snapshot_id, expected.snapshot_id);
    EXPECT_EQ(actual.current_load_policy, expected.current_load_policy);
    EXPECT_EQ(actual.default_load_policy, expected.default_load_policy);
    EXPECT_EQ(actual.working_dir, expected.working_dir);
    EXPECT_EQ(actual.storage_quota, expected.storage_quota);
    EXPECT_EQ(actual.snapshot_count_limit, expected.snapshot_count_limit);
}

// Loads the configuration entry of kTestInstanceId and expects it to be found and to set working_dir to marker.
void ExpectTestInstanceLoadedWithWorkingDir(const std::string& marker)
{
    KvsOpenParameters params{BaseParams(kTestInstanceId)};
    KvsOpenParameters expected{params};
    expected.working_dir = marker;

    auto res{KvsConfigParserImpl{}.ParseConfigs(params)};
    ASSERT_TRUE(res);
    EXPECT_EQ(res.value(), ConfigEntryStatus::kApplied);
    EXPECT_EQ(params.instance_id, kTestInstanceId);
    ExpectSameOptions(params, expected);
}

// Loads the configuration entry of kTestInstanceId and expects the given error with params left unchanged.
void ExpectTestInstanceLoadFails(const ErrorCode expected_code)
{
    KvsOpenParameters params{BaseParams(kTestInstanceId)};

    auto res{KvsConfigParserImpl{}.ParseConfigs(params)};
    ASSERT_FALSE(res);
    EXPECT_EQ(CodeOf(res), expected_code);
    EXPECT_EQ(params.instance_id, kTestInstanceId);
    ExpectSameOptions(params, BaseParams(kTestInstanceId));
}

// Loads the configuration entry of kTestInstanceId and expects that no entry applies, with params left unchanged.
void ExpectTestInstanceNotConfigured()
{
    KvsOpenParameters params{BaseParams(kTestInstanceId)};

    auto res{KvsConfigParserImpl{}.ParseConfigs(params)};
    ASSERT_TRUE(res);
    EXPECT_EQ(res.value(), ConfigEntryStatus::kNotFound);
    EXPECT_EQ(params.instance_id, kTestInstanceId);
    ExpectSameOptions(params, BaseParams(kTestInstanceId));
}

using kvs_config_discovery = KvsConfigTest;
using kvs_config_parse = KvsConfigTest;
using kvs_config_lookup = KvsConfigTest;

}  // namespace

// Discovery: KVS_CONFIG_PATH resolution and the working-directory fallback.

TEST_F(kvs_config_discovery, unset_environment_without_fallback_file_leaves_params_unchanged)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check no configuration applies without KVS_CONFIG_PATH and without fallback file.");
    if (FallbackConfigExists())
    {
        GTEST_SKIP() << "fallback configuration exists in the working directory on this machine";
    }
    ExpectTestInstanceNotConfigured();
}

TEST_F(kvs_config_discovery, empty_environment_value_is_treated_as_unset)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check an empty KVS_CONFIG_PATH is treated as unset.");
    if (FallbackConfigExists())
    {
        GTEST_SKIP() << "fallback configuration exists in the working directory on this machine";
    }
    SetConfigEnv("");
    ExpectTestInstanceNotConfigured();
}

TEST_F(kvs_config_discovery, fallback_file_in_working_directory_is_loaded)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description",
                   "Check etc/<config file> in the working directory is loaded without KVS_CONFIG_PATH.");
    WriteFile("etc/" + std::string{kKvsConfigFileName}, TestInstanceDoc(R"("working_dir": "./from_fallback")"));
    const ScopedWorkingDirectory cwd{PathOf("")};

    ExpectTestInstanceLoadedWithWorkingDir("./from_fallback");
}

TEST_F(kvs_config_discovery, directory_containing_config_file_is_loaded)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check a KVS_CONFIG_PATH directory loads the configuration file inside it.");
    const std::string dir{SubDir("cfg_dir")};
    WriteFile("cfg_dir/" + std::string{kKvsConfigFileName}, TestInstanceDoc(R"("working_dir": "./from_dir")"));
    SetConfigEnv(dir);

    ExpectTestInstanceLoadedWithWorkingDir("./from_dir");
}

TEST_F(kvs_config_discovery, directory_with_trailing_slash_is_loaded)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check a KVS_CONFIG_PATH directory with a trailing slash is loaded.");
    const std::string dir{SubDir("cfg_dir_slash")};
    WriteFile("cfg_dir_slash/" + std::string{kKvsConfigFileName},
              TestInstanceDoc(R"("working_dir": "./from_dir_slash")"));
    SetConfigEnv(dir + "/");

    ExpectTestInstanceLoadedWithWorkingDir("./from_dir_slash");
}

TEST_F(kvs_config_discovery, directory_without_config_file_is_file_not_found)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description",
                   "Check a KVS_CONFIG_PATH directory without configuration file is reported as missing.");
    SetConfigEnv(SubDir("empty_cfg_dir"));

    ExpectTestInstanceLoadFails(ErrorCode::kFileNotFound);
}

TEST_F(kvs_config_discovery, file_target_with_any_name_is_loaded)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check a KVS_CONFIG_PATH file is loaded regardless of its name.");
    SetConfigEnv(WriteFile("custom/any_name.json", TestInstanceDoc(R"("working_dir": "./from_file")")));

    ExpectTestInstanceLoadedWithWorkingDir("./from_file");
}

TEST_F(kvs_config_discovery, missing_file_target_is_file_not_found)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check a KVS_CONFIG_PATH naming a missing file is reported as missing.");
    SetConfigEnv(PathOf("does_not_exist.json"));

    ExpectTestInstanceLoadFails(ErrorCode::kFileNotFound);
}

TEST_F(kvs_config_discovery, missing_directory_target_is_file_not_found)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check a KVS_CONFIG_PATH naming a missing directory is reported as missing.");
    SetConfigEnv(PathOf("no_such_dir"));

    ExpectTestInstanceLoadFails(ErrorCode::kFileNotFound);
}

// Parsing: valid documents.

TEST_F(kvs_config_parse, full_entry_and_partial_entry_parse_all_fields)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints, comp_req__kvs__constraints_priority");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check full and partial entries set exactly the fields they contain.");
    SetConfigEnv(WriteConfig(Doc(R"([
        {"instance_id": 2, "working_dir": "./data", "default_load_policy": "required", "current_load_policy": "optional",
         "snapshot_count_limit": 0, "storage_quota": 4096},
        {"instance_id": 1, "working_dir": "./data_2"}
    ])")));

    KvsOpenParameters full{BaseParams(2U)};
    auto full_res{KvsConfigParserImpl{}.ParseConfigs(full)};
    ASSERT_TRUE(full_res);
    EXPECT_EQ(full_res.value(), ConfigEntryStatus::kApplied);
    EXPECT_EQ(full.instance_id, 2U);
    EXPECT_EQ(full.working_dir, "./data");
    EXPECT_EQ(full.default_load_policy, KvsDefaults::kRequired);
    EXPECT_EQ(full.current_load_policy, KvsLoad::kOptional);
    EXPECT_EQ(full.snapshot_count_limit, 0U);
    EXPECT_EQ(full.storage_quota, std::optional<std::size_t>{4096U});
    EXPECT_EQ(full.snapshot_id, BaseParams(2U).snapshot_id);

    KvsOpenParameters partial{BaseParams(1U)};
    KvsOpenParameters expected_partial{partial};
    expected_partial.working_dir = "./data_2";
    auto partial_res{KvsConfigParserImpl{}.ParseConfigs(partial)};
    ASSERT_TRUE(partial_res);
    EXPECT_EQ(partial_res.value(), ConfigEntryStatus::kApplied);
    EXPECT_EQ(partial.instance_id, 1U);
    ExpectSameOptions(partial, expected_partial);
}

TEST_F(kvs_config_parse, minimal_entry_leaves_all_options_unchanged)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints, comp_req__kvs__constraints_priority");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check an entry with only instance_id leaves all options unchanged.");
    SetConfigEnv(WriteConfig(Doc(R"([{"instance_id": 0}])")));
    KvsOpenParameters params{BaseParams(0U)};

    auto res{KvsConfigParserImpl{}.ParseConfigs(params)};
    ASSERT_TRUE(res);
    EXPECT_EQ(res.value(), ConfigEntryStatus::kApplied);
    EXPECT_EQ(params.instance_id, 0U);
    ExpectSameOptions(params, BaseParams(0U));
}

TEST_F(kvs_config_parse, empty_list_is_valid)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check an empty key_value_storage_list is valid and configures no instance.");
    SetConfigEnv(WriteConfig(Doc("[]")));

    ExpectTestInstanceNotConfigured();
}

TEST_F(kvs_config_parse, boundary_values_are_accepted)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints, comp_req__kvs__snapshot_max_num_cfg");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check the boundary values of instance_id, snapshot_count_limit and storage_quota.");
    // snapshot_count_limit 0 and 3, instance_id 0 and storage_quota 1 are all in range.
    SetConfigEnv(WriteConfig(Doc(R"([
        {"instance_id": 0, "snapshot_count_limit": 3, "storage_quota": 1},
        {"instance_id": 1, "snapshot_count_limit": 0}
    ])")));

    KvsOpenParameters upper{BaseParams(0U)};
    auto upper_res{KvsConfigParserImpl{}.ParseConfigs(upper)};
    ASSERT_TRUE(upper_res);
    EXPECT_EQ(upper_res.value(), ConfigEntryStatus::kApplied);
    EXPECT_EQ(upper.snapshot_count_limit, kMaxSnapshotsUpperBound);
    EXPECT_EQ(upper.storage_quota, std::optional<std::size_t>{1U});

    KvsOpenParameters lower{BaseParams(1U)};
    auto lower_res{KvsConfigParserImpl{}.ParseConfigs(lower)};
    ASSERT_TRUE(lower_res);
    EXPECT_EQ(lower_res.value(), ConfigEntryStatus::kApplied);
    EXPECT_EQ(lower.snapshot_count_limit, 0U);
}

TEST_F(kvs_config_parse, need_mode_values_map_to_expected_modes)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description",
                   "Check default_load_policy and current_load_policy values map to the expected load modes.");
    SetConfigEnv(
        WriteConfig(TestInstanceDoc(R"("default_load_policy": "optional", "current_load_policy": "required")")));
    KvsOpenParameters params{BaseParams(kTestInstanceId)};

    auto res{KvsConfigParserImpl{}.ParseConfigs(params)};
    ASSERT_TRUE(res);
    EXPECT_EQ(res.value(), ConfigEntryStatus::kApplied);
    EXPECT_EQ(params.default_load_policy, KvsDefaults::kOptional);
    EXPECT_EQ(params.current_load_policy, KvsLoad::kRequired);
}

TEST_F(kvs_config_parse, need_mode_ignored_value_maps_to_expected_modes)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description",
                   "Check default_load_policy and current_load_policy accept \"ignored\" and map to kIgnored.");
    SetConfigEnv(WriteConfig(TestInstanceDoc(R"("default_load_policy": "ignored", "current_load_policy": "ignored")")));
    KvsOpenParameters params{BaseParams(kTestInstanceId)};
    // BaseParams() already defaults both fields to kIgnored; set them away from kIgnored here so the
    // assertions below prove the file's "ignored" value is actually applied, not just left untouched.
    params.default_load_policy = KvsDefaults::kRequired;
    params.current_load_policy = KvsLoad::kRequired;

    auto res{KvsConfigParserImpl{}.ParseConfigs(params)};
    ASSERT_TRUE(res);
    EXPECT_EQ(res.value(), ConfigEntryStatus::kApplied);
    EXPECT_EQ(params.default_load_policy, KvsDefaults::kIgnored);
    EXPECT_EQ(params.current_load_policy, KvsLoad::kIgnored);
}

TEST_F(kvs_config_parse, unreadable_file_is_kvs_file_read_error)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check an unreadable configuration file is reported as a read error.");
    const std::string path{WriteConfig(TestInstanceDoc())};
    ASSERT_EQ(::chmod(path.c_str(), 0U), 0);
    if (std::ifstream{path}.is_open())
    {
        GTEST_SKIP() << "file permissions are not enforced for this user (e.g. root)";
    }
    SetConfigEnv(path);

    ExpectTestInstanceLoadFails(ErrorCode::kKvsFileReadError);
}

TEST_F(kvs_config_parse, default_storage_dir_string_is_applied)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_storage_dir");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check a string default_storage_dir is applied to the open parameters.");
    // comp_req__kvs__default_storage_dir: the file entry may name the directory of the defaults file.
    SetConfigEnv(WriteConfig(TestInstanceDoc(R"("default_storage_dir": "./defaults")")));
    KvsOpenParameters params{BaseParams(kTestInstanceId)};

    auto res{KvsConfigParserImpl{}.ParseConfigs(params)};
    ASSERT_TRUE(res);
    EXPECT_EQ(res.value(), ConfigEntryStatus::kApplied);
    EXPECT_EQ(params.instance_id, kTestInstanceId);
    EXPECT_EQ(params.default_storage_dir, "./defaults");
    ExpectSameOptions(params, BaseParams(kTestInstanceId));
}

TEST_F(kvs_config_parse, default_storage_dir_empty_string_overrides_builder_value)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_storage_dir");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check an empty default_storage_dir is accepted and overrides the builder value.");
    // comp_req__kvs__default_storage_dir: "" is valid and means the working directory, so it must reach the params.
    SetConfigEnv(WriteConfig(TestInstanceDoc(R"("default_storage_dir": "")")));
    KvsOpenParameters params{BaseParams(kTestInstanceId)};
    params.default_storage_dir = "./builder_defaults/";

    auto res{KvsConfigParserImpl{}.ParseConfigs(params)};
    ASSERT_TRUE(res);
    EXPECT_EQ(res.value(), ConfigEntryStatus::kApplied);
    EXPECT_TRUE(params.default_storage_dir.empty());
    ExpectSameOptions(params, BaseParams(kTestInstanceId));
}

TEST_F(kvs_config_parse, default_storage_dir_not_string_is_invalid_configuration)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_storage_dir");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check a non-string default_storage_dir is rejected with kInvalidConfiguration.");
    // comp_req__kvs__default_storage_dir: only a string names a directory.
    SetConfigEnv(WriteConfig(TestInstanceDoc(R"("default_storage_dir": 7)")));
    KvsOpenParameters params{BaseParams(kTestInstanceId)};
    params.default_storage_dir = "./builder_defaults/";

    auto res{KvsConfigParserImpl{}.ParseConfigs(params)};
    ASSERT_FALSE(res);
    EXPECT_EQ(CodeOf(res), ErrorCode::kInvalidConfiguration);
    EXPECT_EQ(params.default_storage_dir, "./builder_defaults/");
    ExpectSameOptions(params, BaseParams(kTestInstanceId));
}

TEST_F(kvs_config_parse, absent_default_storage_dir_keeps_builder_value)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__default_storage_dir");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check an entry without default_storage_dir keeps the builder value.");
    // comp_req__kvs__default_storage_dir: the builder value stays when the file entry does not name a directory.
    SetConfigEnv(WriteConfig(TestInstanceDoc()));
    KvsOpenParameters params{BaseParams(kTestInstanceId)};
    params.default_storage_dir = "./builder_defaults/";

    auto res{KvsConfigParserImpl{}.ParseConfigs(params)};
    ASSERT_TRUE(res);
    EXPECT_EQ(res.value(), ConfigEntryStatus::kApplied);
    EXPECT_EQ(params.default_storage_dir, "./builder_defaults/");
    ExpectSameOptions(params, BaseParams(kTestInstanceId));
}

// Parsing: invalid documents and the error code each one is rejected with.

namespace
{

struct BadDocumentCase
{
    std::string name;
    std::string json;
    ErrorCode expected;
};

class kvs_config_parse_invalid : public KvsConfigTest, public ::testing::WithParamInterface<BadDocumentCase>
{
};

}  // namespace

TEST_P(kvs_config_parse_invalid, rejects_document_with_expected_error_code)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints, comp_req__kvs__snapshot_max_num_cfg");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description",
                   "Check every invalid configuration document is rejected with the expected error code.");
    SetConfigEnv(WriteConfig(GetParam().json));

    ExpectTestInstanceLoadFails(GetParam().expected);
}

INSTANTIATE_TEST_SUITE_P(
    error_table,
    kvs_config_parse_invalid,
    ::testing::Values(
        BadDocumentCase{"bad_json_syntax", "{", ErrorCode::kJsonParserError},
        BadDocumentCase{"root_is_array", "[]", ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"format_version_missing",
                        R"({"key_value_storage_list": []})",
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"format_version_two",
                        R"({"format_version": 2, "key_value_storage_list": []})",
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"format_version_zero",
                        R"({"format_version": 0, "key_value_storage_list": []})",
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"format_version_string",
                        R"({"format_version": "1", "key_value_storage_list": []})",
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"list_missing", R"({"format_version": 1})", ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"list_is_object",
                        R"({"format_version": 1, "key_value_storage_list": {}})",
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"unknown_root_key",
                        R"({"format_version": 1, "key_value_storage_list": [], "extra": true})",
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"entry_is_not_object", Doc("[5]"), ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"entry_missing_instance_id",
                        Doc(R"([{"working_dir": "./a"}])"),
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"instance_id_negative", Doc(R"([{"instance_id": -1}])"), ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"instance_id_string", Doc(R"([{"instance_id": "1"}])"), ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"unknown_entry_key_typo",
                        Doc(R"([{"instance_id": 1, "snapshot_max_cnt": 2}])"),
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"storage_path_not_string",
                        Doc(R"([{"instance_id": 1, "working_dir": 7}])"),
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"need_defaults_unknown_value",
                        Doc(R"([{"instance_id": 1, "default_load_policy": "without"}])"),
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"need_defaults_not_string",
                        Doc(R"([{"instance_id": 1, "default_load_policy": true}])"),
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"need_kvs_unknown_value",
                        Doc(R"([{"instance_id": 1, "current_load_policy": "maybe"}])"),
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"access_mode_is_unknown_key",
                        Doc(R"([{"instance_id": 1, "access_mode": "read_write"}])"),
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"snapshot_max_count_above_range",
                        Doc(R"([{"instance_id": 1, "snapshot_count_limit": 4}])"),
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"snapshot_max_count_negative",
                        Doc(R"([{"instance_id": 1, "snapshot_count_limit": -1}])"),
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"snapshot_max_count_string",
                        Doc(R"([{"instance_id": 1, "snapshot_count_limit": "2"}])"),
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"max_storage_size_bytes_zero",
                        Doc(R"([{"instance_id": 1, "storage_quota": 0}])"),
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"max_storage_size_bytes_negative",
                        Doc(R"([{"instance_id": 1, "storage_quota": -1}])"),
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"max_storage_size_bytes_fractional",
                        Doc(R"([{"instance_id": 1, "storage_quota": 1.5}])"),
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"max_storage_size_bytes_string",
                        Doc(R"([{"instance_id": 1, "storage_quota": "10"}])"),
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"duplicate_instance_id",
                        Doc(R"([{"instance_id": 3}, {"instance_id": 3}])"),
                        ErrorCode::kInvalidConfiguration},
        BadDocumentCase{"later_entry_invalid_also_rejects_file",
                        Doc(R"([{"instance_id": 1}, {"instance_id": 2, "snapshot_count_limit": 9}])"),
                        ErrorCode::kInvalidConfiguration}),
    [](const ::testing::TestParamInfo<BadDocumentCase>& param_info) {
        return param_info.param.name;
    });

// Lookup: selecting the entry of the requested instance.

TEST_F(kvs_config_lookup, applies_entry_matching_instance_id)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints_priority");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check the entry matching the requested instance ID is applied.");
    SetConfigEnv(WriteConfig(Doc(R"([{"instance_id": 1, "working_dir": "./one"},
                                     {"instance_id": 7, "working_dir": "./seven"}])")));

    ExpectTestInstanceLoadedWithWorkingDir("./seven");
}

TEST_F(kvs_config_lookup, no_entry_for_instance_id_leaves_params_unchanged)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints_priority");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check the options stay unchanged when no entry matches the instance ID.");
    SetConfigEnv(WriteConfig(Doc(R"([{"instance_id": 1, "working_dir": "./one"}])")));

    ExpectTestInstanceNotConfigured();
}

TEST_F(kvs_config_lookup, invalid_file_fails_and_leaves_params_unchanged)
{
    RecordProperty("PartiallyVerifies", "comp_req__kvs__constraints");
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description",
                   "Check an error in any entry rejects the whole file and leaves the options unchanged.");
    // The whole file is validated, including the entry of instance 2 which is not requested. The valid entry of
    // instance 1 must not be applied either.
    SetConfigEnv(WriteConfig(Doc(R"([{"instance_id": 1, "working_dir": "./one"},
                                     {"instance_id": 2, "snapshot_count_limit": 9}])")));
    KvsOpenParameters params{BaseParams(1U)};

    auto res{KvsConfigParserImpl{}.ParseConfigs(params)};
    ASSERT_FALSE(res);
    EXPECT_EQ(CodeOf(res), ErrorCode::kInvalidConfiguration);
    ExpectSameOptions(params, BaseParams(1U));
}
