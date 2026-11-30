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

#include "score/kvs/kvs_config_general_test.h"

#include "score/filesystem/filesystem.h"
#include "score/kvs/internal/kvs_instance_registry.h"

#include <dirent.h>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <mutex>

using namespace score::kvs;

namespace
{

score::filesystem::Filesystem RealFilesystem()
{
    return score::filesystem::FilesystemFactory{}.CreateInstance();
}

std::string ParentOf(const std::string& path)
{
    const auto slash{path.find_last_of('/')};
    return (slash == std::string::npos) ? std::string{"."} : path.substr(0U, slash);
}

// kKvsConfigPathEnvVar is a string_view over a string literal, so data() is NUL-terminated.
const char* const kEnvVarName{kKvsConfigPathEnvVar.data()};

}  // namespace

std::string Doc(const std::string& list)
{
    return R"({"format_version": 1, "key_value_storage_list": )" + list + "}";
}

std::string TestInstanceDoc(const std::string& fields)
{
    return Doc("[{\"instance_id\": " + std::to_string(kTestInstanceId) + (fields.empty() ? "" : ", " + fields) + "}]");
}

namespace
{

// Destroys every registered instance, also those still held by a test.
void ResetRegistry()
{
    auto& registry{KvsInstanceRegistry::GetInstance()};
    const std::lock_guard<std::mutex> lock{registry.mutex};
    registry.array.fill(nullptr);
}

}  // namespace

void KvsConfigTest::SetUp()
{
    ResetRegistry();

    const char* const previous{std::getenv(kEnvVarName)};
    had_previous_env_ = (previous != nullptr);
    if (had_previous_env_)
    {
        previous_env_ = previous;
    }
    ASSERT_EQ(::unsetenv(kEnvVarName), 0);

    const char* const test_tmpdir{std::getenv("TEST_TMPDIR")};
    const std::string root{((test_tmpdir != nullptr) && (*test_tmpdir != '\0')) ? test_tmpdir : "."};
    std::string dir_template{root + "/kvs_cfg_test_XXXXXX"};
    ASSERT_NE(::mkdtemp(&dir_template[0]), nullptr);
    base_dir_ = dir_template;
}

void KvsConfigTest::TearDown()
{
    ResetRegistry();

    if (had_previous_env_)
    {
        EXPECT_EQ(::setenv(kEnvVarName, previous_env_.c_str(), 1), 0);
    }
    else
    {
        EXPECT_EQ(::unsetenv(kEnvVarName), 0);
    }
    if (!base_dir_.empty())
    {
        EXPECT_TRUE(RealFilesystem().standard->RemoveAll(score::filesystem::Path{base_dir_}).has_value());
    }
}

void KvsConfigTest::SetConfigEnv(const std::string& value) const
{
    ASSERT_EQ(::setenv(kEnvVarName, value.c_str(), 1), 0);
}

std::string KvsConfigTest::SubDir(const std::string& name) const
{
    const std::string dir{PathOf(name)};
    EXPECT_TRUE(RealFilesystem().standard->CreateDirectories(score::filesystem::Path{dir}).has_value());
    return dir;
}

std::string KvsConfigTest::WriteFile(const std::string& relative, const std::string& content) const
{
    const std::string path{PathOf(relative)};
    EXPECT_TRUE(RealFilesystem().standard->CreateDirectories(score::filesystem::Path{ParentOf(path)}).has_value());
    std::ofstream out{path, std::ios::binary | std::ios::trunc};
    out << content;
    EXPECT_TRUE(out.good());
    return path;
}

std::string KvsConfigTest::WriteConfig(const std::string& content, const std::string& relative) const
{
    return WriteFile(relative, content);
}

std::string KvsConfigTest::PathOf(const std::string& relative) const
{
    return base_dir_ + "/" + relative;
}

std::vector<std::string> KvsConfigTest::ListDir(const std::string& dir)
{
    std::vector<std::string> names{};
    DIR* const handle{::opendir(dir.c_str())};
    if (handle == nullptr)
    {
        return names;
    }
    for (const dirent* entry{::readdir(handle)}; entry != nullptr; entry = ::readdir(handle))
    {
        const std::string name{entry->d_name};
        if ((name != ".") && (name != ".."))
        {
            names.push_back(name);
        }
    }
    static_cast<void>(::closedir(handle));
    std::sort(names.begin(), names.end());
    return names;
}

bool KvsConfigTest::Exists(const std::string& path)
{
    const auto result{RealFilesystem().standard->Exists(score::filesystem::Path{path})};
    return result.has_value() && result.value();
}
