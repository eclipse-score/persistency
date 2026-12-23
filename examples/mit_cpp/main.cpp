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

#include "score/kvs/kvs_builder.h"
#include "score/result/result.h"

#include <iostream>
#include <memory>
#include <string>
#include <variant>

int main()
{
    score::Result<std::shared_ptr<score::kvs::Kvs>> opened = score::kvs::KvsBuilder{score::kvs::InstanceId{0U}}
                                                                 .Defaults(score::kvs::KvsDefaults::kIgnored)
                                                                 .KvsLoad(score::kvs::KvsLoad::kIgnored)
                                                                 .Build();
    if (!opened)
    {
        std::cerr << "Failed to open KVS: " << opened.error() << '\n';
        return 1;
    }

    score::kvs::Kvs& kvs = *opened.value();
    const score::Result<void> written = kvs.SetValue("username", score::kvs::KvsValue{"alice"});
    if (!written)
    {
        std::cerr << "Failed to set value: " << written.error() << '\n';
        return 1;
    }

    const score::Result<score::kvs::KvsValue> value = kvs.GetValue("username");
    if (!value)
    {
        std::cerr << "Failed to get value: " << value.error() << '\n';
        return 1;
    }
    const std::string* username = std::get_if<std::string>(&value.value().GetValue());
    if (username == nullptr || *username != "alice")
    {
        std::cerr << "KVS returned an unexpected value\n";
        return 1;
    }

    std::cout << "username: " << *username << '\n';
    return 0;
}
