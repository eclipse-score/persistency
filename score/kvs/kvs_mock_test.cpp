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
#include "score/kvs/kvs_mock.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace score::kvs;

TEST(kvs_mock, calls_through_interface_reach_mock)
{
    KvsMock mock;
    EXPECT_CALL(mock, GetValue(std::string_view{"key"}))
        .WillOnce(::testing::Return(score::Result<KvsValue>{score::MakeUnexpected(ErrorCode::kKeyNotFound)}));
    EXPECT_CALL(mock, Flush()).WillOnce(::testing::Return(score::Result<void>{}));

    Kvs& kvs{mock};
    EXPECT_EQ(kvs.GetValue("key").error(), ErrorCode::kKeyNotFound);
    EXPECT_TRUE(kvs.Flush());
}
