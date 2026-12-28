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

#include "score/filesystem/filesystem.h"
#include "score/kvs_tool_cpp/kvs_tool.h"
#include "score/os/stdlib.h"
#include <cstdlib>
#include <iostream>

namespace
{

int Run()
{
    const score::os::Stdlib& stdlib{score::os::Stdlib::instance()};

    // A KVS configuration file would override the tool's temporary working directory.
    static_cast<void>(stdlib.unsetenv("KVS_CONFIG_PATH"));

    // Under `bazel run` the process runs in the runfiles tree; relative paths refer to the user's directory.
    score::filesystem::Path base_dir{};
    const char* const build_working_dir{stdlib.getenv("BUILD_WORKING_DIRECTORY")};
    if (build_working_dir != nullptr)
    {
        base_dir = score::filesystem::Path{build_working_dir};
    }
    else
    {
        const auto current_path{score::filesystem::IStandardFilesystem::instance().CurrentPath()};
        if (!current_path.has_value())
        {
            std::cerr << "Error: cannot determine the current directory.\n";
            return EXIT_FAILURE;
        }
        base_dir = current_path.value();
    }

    const bool written{score::kvs::tool::RunInteractive(std::cin, std::cout, std::cerr, base_dir)};
    return written ? EXIT_SUCCESS : EXIT_FAILURE;
}

}  // namespace

int main()
{
    // Exceptions (e.g. std::bad_alloc) must not escape main.
    try
    {
        return Run();
    }
    catch (...)
    {
        return EXIT_FAILURE;
    }
}
