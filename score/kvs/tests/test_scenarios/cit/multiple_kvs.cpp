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

#include "cit/multiple_kvs.h"

#include "helpers/kvs_instance.h"
#include "helpers/kvs_parameters.h"
#include "score/kvs/kvs_builder.h"
#include <tracing.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

using namespace score::kvs;
using namespace score::json;

namespace
{
const std::string kTargetName{"cpp_test_scenarios::multiple_kvs"};

// Time between checks for the release file.
constexpr std::chrono::milliseconds kHoldPoll{10};

void InfoLog(const std::string& instance, const std::string& keyname, double value)
{
    TRACING_INFO(kTargetName,
                 std::pair{std::string{"instance"}, instance},
                 std::pair{std::string{"key"}, keyname},
                 std::pair{std::string{"value"}, value});
}

/// @brief Creates the input file "create_field", then waits until the input file "wait_field" exists.
///
/// Checks for the file every "poll" and waits at most "timeout_ms" milliseconds, then throws.
void CreateAndWait(const Object& obj,
                   const std::string& create_field,
                   const std::string& wait_field,
                   std::chrono::milliseconds poll)
{
    const std::string create_file{obj.at(create_field).As<std::string>().value().get()};
    const std::string wait_file{obj.at(wait_field).As<std::string>().value().get()};
    const std::chrono::milliseconds timeout{obj.at("timeout_ms").As<std::int32_t>().value()};

    if (!std::ofstream{create_file})
    {
        throw std::runtime_error{"Failed to create file: " + create_file};
    }

    const auto deadline{std::chrono::steady_clock::now() + timeout};
    while (!std::filesystem::exists(wait_file))
    {
        if (std::chrono::steady_clock::now() > deadline)
        {
            throw std::runtime_error{"File did not appear in time: " + wait_file};
        }
        std::this_thread::sleep_for(poll);
    }
}
}  // namespace

class MultipleInstanceIds final : public Scenario
{
  public:
    ~MultipleInstanceIds() final = default;

    std::string name() const final
    {
        return "multiple_instance_ids";
    }

    void run(const std::string& input) const final
    {
        // Values.
        const std::string keyname{"number"};
        const double value1{111.1};
        const double value2{222.2};

        // Parameters.
        JsonParser parser;
        auto any_result{parser.FromBuffer(input)};
        if (!any_result)
        {
            throw std::runtime_error{"Failed to parse input JSON"};
        }
        auto& obj{any_result.value().As<Object>().value().get()};

        auto params1{KvsParameters::FromValue(obj.at("kvs_parameters_1").As<Object>().value().get())};
        auto params2{KvsParameters::FromValue(obj.at("kvs_parameters_2").As<Object>().value().get())};
        {
            // Create first KVS instance.
            auto kvs1_handle{KvsInstance(params1)};
            auto& kvs1{*kvs1_handle};

            // Create second KVS instance.
            auto kvs2_handle{KvsInstance(params2)};
            auto& kvs2{*kvs2_handle};

            // Set value to both KVS instances.
            auto set_result_1{kvs1.SetValue(keyname, KvsValue{value1})};
            if (!set_result_1)
            {
                throw std::runtime_error{"Failed to set value"};
            }
            auto set_result_2{kvs2.SetValue(keyname, KvsValue{value2})};
            if (!set_result_2)
            {
                throw std::runtime_error{"Failed to set value"};
            }

            // Flush KVS.
            auto flush_result_1{kvs1.Flush()};
            if (!flush_result_1)
            {
                throw std::runtime_error{"Failed to flush first instance"};
            }
            auto flush_result_2{kvs2.Flush()};
            if (!flush_result_2)
            {
                throw std::runtime_error{"Failed to flush second instance"};
            }

            kvs1_handle = nullptr;
            kvs2_handle = nullptr;
            auto unregister_result_1{Unregister(params1.instance_id)};
            if (!unregister_result_1)
            {
                throw std::runtime_error{"Failed to unregister first instance"};
            }
            auto unregister_result_2{Unregister(params2.instance_id)};
            if (!unregister_result_2)
            {
                throw std::runtime_error{"Failed to unregister second instance"};
            }
        }

        // Reopen the instances to read the flushed files.
        {
            // Second KVS run.
            auto kvs1_handle{KvsInstance(params1)};
            auto& kvs1{*kvs1_handle};
            auto kvs2_handle{KvsInstance(params2)};
            auto& kvs2{*kvs2_handle};

            auto kvs1_value{kvs1.GetValue(keyname)};
            if (!kvs1_value)
            {
                throw std::runtime_error{"Failed to read value"};
            }
            InfoLog("kvs1", keyname, std::get<double>(kvs1_value->GetValue()));

            auto kvs2_value{kvs2.GetValue(keyname)};
            if (!kvs2_value)
            {
                throw std::runtime_error{"Failed to read value"};
            }
            InfoLog("kvs2", keyname, std::get<double>(kvs2_value->GetValue()));
        }
    }
};

class SameInstanceIdSameValue final : public Scenario
{
  public:
    ~SameInstanceIdSameValue() final = default;

    std::string name() const final
    {
        return "same_instance_id_same_value";
    }

    void run(const std::string& input) const final
    {
        // Values.
        const std::string keyname{"number"};
        const double value{111.1};

        // Parameters.
        auto params{KvsParameters::FromJson(input)};
        {
            // Create first KVS instance.
            auto kvs1_handle{KvsInstance(params)};
            auto& kvs1{*kvs1_handle};

            // Create second KVS instance.
            auto kvs2_handle{KvsInstance(params)};
            auto& kvs2{*kvs2_handle};

            // Set value to both KVS instances.
            auto set_result_1{kvs1.SetValue(keyname, KvsValue{value})};
            if (!set_result_1)
            {
                throw std::runtime_error{"Failed to set value"};
            }
            auto set_result_2{kvs2.SetValue(keyname, KvsValue{value})};
            if (!set_result_2)
            {
                throw std::runtime_error{"Failed to set value"};
            }

            // Flush KVS.
            auto flush_result_1{kvs1.Flush()};
            if (!flush_result_1)
            {
                throw std::runtime_error{"Failed to flush first instance"};
            }
            auto flush_result_2{kvs2.Flush()};
            if (!flush_result_2)
            {
                throw std::runtime_error{"Failed to flush second instance"};
            }

            kvs1_handle = nullptr;
            kvs2_handle = nullptr;
            auto unregister_result{Unregister(params.instance_id)};
            if (!unregister_result)
            {
                throw std::runtime_error{"Failed to unregister instance"};
            }
        }

        // Reopen the instance to read the flushed files.
        {
            // Second KVS run.
            auto kvs1_handle{KvsInstance(params)};
            auto& kvs1{*kvs1_handle};
            auto kvs2_handle{KvsInstance(params)};
            auto& kvs2{*kvs2_handle};

            auto value1{kvs1.GetValue(keyname)};
            if (!value1)
            {
                throw std::runtime_error{"Failed to read value"};
            }
            InfoLog("kvs1", keyname, std::get<double>(value1->GetValue()));

            auto value2{kvs2.GetValue(keyname)};
            if (!value2)
            {
                throw std::runtime_error{"Failed to read value"};
            }
            InfoLog("kvs2", keyname, std::get<double>(value2->GetValue()));
        }
    }
};

class SameInstanceIdDifferentValue final : public Scenario
{
  public:
    ~SameInstanceIdDifferentValue() final = default;

    std::string name() const final
    {
        return "same_instance_id_diff_value";
    }

    void run(const std::string& input) const final
    {
        // Values.
        const std::string keyname{"number"};
        const double value1{111.1};
        const double value2{222.2};

        // Parameters.
        auto params{KvsParameters::FromJson(input)};
        {
            // Create first KVS instance.
            auto kvs1_handle{KvsInstance(params)};
            auto& kvs1{*kvs1_handle};

            // Create second KVS instance.
            auto kvs2_handle{KvsInstance(params)};
            auto& kvs2{*kvs2_handle};

            // Set value to both KVS instances.
            auto set_result_1{kvs1.SetValue(keyname, KvsValue{value1})};
            if (!set_result_1)
            {
                throw std::runtime_error{"Failed to set value"};
            }
            auto set_result_2{kvs2.SetValue(keyname, KvsValue{value2})};
            if (!set_result_2)
            {
                throw std::runtime_error{"Failed to set value"};
            }

            // Both handles share one in-memory state, so the first sees the second's write before any flush.
            auto shared_value{kvs1.GetValue(keyname)};
            if (!shared_value)
            {
                throw std::runtime_error{"Failed to read value"};
            }
            InfoLog("kvs1_before_flush", keyname, std::get<double>(shared_value->GetValue()));

            // Flush KVS.
            auto flush_result_1{kvs1.Flush()};
            if (!flush_result_1)
            {
                throw std::runtime_error{"Failed to flush first instance"};
            }
            auto flush_result_2{kvs2.Flush()};
            if (!flush_result_2)
            {
                throw std::runtime_error{"Failed to flush second instance"};
            }

            kvs1_handle = nullptr;
            kvs2_handle = nullptr;
            auto unregister_result{Unregister(params.instance_id)};
            if (!unregister_result)
            {
                throw std::runtime_error{"Failed to unregister instance"};
            }
        }

        // Reopen the instance to read the flushed files.
        {
            // Second KVS run.
            auto kvs1_handle{KvsInstance(params)};
            auto& kvs1{*kvs1_handle};
            auto kvs2_handle{KvsInstance(params)};
            auto& kvs2{*kvs2_handle};

            auto kvs1_value{kvs1.GetValue(keyname)};
            if (!kvs1_value)
            {
                throw std::runtime_error{"Failed to read value"};
            }
            InfoLog("kvs1", keyname, std::get<double>(kvs1_value->GetValue()));

            auto kvs2_value{kvs2.GetValue(keyname)};
            if (!kvs2_value)
            {
                throw std::runtime_error{"Failed to read value"};
            }
            InfoLog("kvs2", keyname, std::get<double>(kvs2_value->GetValue()));
        }
    }
};

/// @brief Opens the KVS and keeps it open until the input file "release_file" exists.
///
/// Creates the input file "ready_file" when the KVS is open.
/// Waits for the release file at most "timeout_ms" milliseconds.
/// Throws if the open fails or the release file does not appear in time.
/// With the input "closed_file", closes the KVS after the open and creates the closed file instead of the ready file.
/// Logs nothing.
class HoldInstance final : public Scenario
{
  public:
    ~HoldInstance() final = default;

    std::string name() const final
    {
        return "hold_instance";
    }

    void run(const std::string& input) const final
    {
        const JsonParser parser;
        auto any_result{parser.FromBuffer(input)};
        if (!any_result)
        {
            throw std::runtime_error{"Failed to parse input JSON"};
        }
        const auto& obj{any_result.value().As<Object>().value().get()};
        const auto params{KvsParameters::FromValue(obj)};
        auto kvs{KvsInstance(params)};
        if (obj.find("closed_file") != obj.end())
        {
            // Close the KVS: drop the only handle and remove it from the registry, but keep the process running.
            kvs = nullptr;
            if (!Unregister(params.instance_id))
            {
                throw std::runtime_error{"Failed to unregister instance"};
            }
            CreateAndWait(obj, "closed_file", "release_file", kHoldPoll);
            return;
        }
        // Keep the KVS open until the scenario ends.
        CreateAndWait(obj, "ready_file", "release_file", kHoldPoll);
    }
};

/// @brief Opens the KVS and logs the result with "instance_id".
///
/// Logs "opened" = true if the open succeeds.
/// Logs "opened" = false and the error as "open_error" if the open fails.
/// With the input "start_file", creates the input file "waiting_file" and waits for the start file before the open.
/// With the input "release_file", keeps a successful open like "hold_instance".
class OpenInstance final : public Scenario
{
  public:
    ~OpenInstance() final = default;

    std::string name() const final
    {
        return "open_instance";
    }

    void run(const std::string& input) const final
    {
        const JsonParser parser;
        auto any_result{parser.FromBuffer(input)};
        if (!any_result)
        {
            throw std::runtime_error{"Failed to parse input JSON"};
        }
        const auto& obj{any_result.value().As<Object>().value().get()};
        const auto params{KvsParameters::FromValue(obj)};
        const std::pair<std::string, std::size_t> instance_id{"instance_id", params.instance_id.id};
        if (obj.find("start_file") != obj.end())
        {
            // Short checks, so processes at the same start file open close together.
            CreateAndWait(obj, "waiting_file", "start_file", std::chrono::milliseconds{1});
        }
        std::shared_ptr<Kvs> kvs;
        try
        {
            kvs = KvsInstance(params);
        }
        catch (const std::runtime_error& error)
        {
            TRACING_INFO(kTargetName,
                         instance_id,
                         std::pair{std::string{"opened"}, false},
                         std::pair{std::string{"open_error"}, std::string{error.what()}});
            return;
        }
        TRACING_INFO(kTargetName, instance_id, std::pair{std::string{"opened"}, true});

        if (obj.find("release_file") != obj.end())
        {
            CreateAndWait(obj, "ready_file", "release_file", kHoldPoll);
        }
    }
};

ScenarioGroup::Ptr MultipleKvsGroup()
{
    return ScenarioGroup::Ptr{new ScenarioGroupImpl{"multiple_kvs",
                                                    {
                                                        std::make_shared<MultipleInstanceIds>(),
                                                        std::make_shared<SameInstanceIdSameValue>(),
                                                        std::make_shared<SameInstanceIdDifferentValue>(),
                                                        std::make_shared<HoldInstance>(),
                                                        std::make_shared<OpenInstance>(),
                                                    },
                                                    {}}};
}
