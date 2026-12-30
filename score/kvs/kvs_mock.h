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
#ifndef SCORE_KVS_KVS_MOCK_H
#define SCORE_KVS_KVS_MOCK_H

#include "score/kvs/kvs.h"
#include <gmock/gmock.h>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace score::kvs
{

/// @brief GoogleMock implementation of the Kvs interface for tests of code that uses a KVS.
class KvsMock : public Kvs
{
  public:
    MOCK_METHOD(score::Result<void>, Reset, (), (noexcept, override));
    MOCK_METHOD(score::Result<std::vector<std::string>>, GetAllKeys, (), (const, noexcept, override));
    MOCK_METHOD(score::Result<bool>, KeyExists, (std::string_view key), (const, noexcept, override));
    MOCK_METHOD(score::Result<KvsValue>, GetValue, (std::string_view key), (const, noexcept, override));
    MOCK_METHOD(score::Result<KvsValue>, GetDefaultValue, (std::string_view key), (const, noexcept, override));
    MOCK_METHOD(score::Result<void>, SetValueToDefault, (std::string_view key), (noexcept, override));
    MOCK_METHOD(score::Result<bool>, IsValueDefault, (std::string_view key), (const, noexcept, override));
    MOCK_METHOD(score::Result<void>, SetValue, (std::string_view key, const KvsValue& value), (noexcept, override));
    MOCK_METHOD(score::Result<void>, RemoveKey, (std::string_view key), (noexcept, override));
    MOCK_METHOD(score::Result<void>, RemoveAllKeys, (), (noexcept, override));
    MOCK_METHOD(score::Result<void>, DiscardPendingChanges, (), (noexcept, override));
    MOCK_METHOD(score::Result<void>, Flush, (), (noexcept, override));
    MOCK_METHOD(score::Result<size_t>, SnapshotCount, (), (const, noexcept, override));
    MOCK_METHOD(size_t, SnapshotMaxCount, (), (const, noexcept, override));
    MOCK_METHOD(score::Result<void>, SnapshotRestore, (const SnapshotId& snapshot_id), (noexcept, override));
    MOCK_METHOD(score::Result<bool>, SnapshotExist, (const SnapshotId& snapshot_id), (const, noexcept, override));
    MOCK_METHOD(score::Result<void>, SnapshotCreate, (const SnapshotId& snapshot_id), (noexcept, override));
    MOCK_METHOD(score::Result<void>, SnapshotDelete, (const SnapshotId& snapshot_id), (noexcept, override));
    MOCK_METHOD(score::Result<score::filesystem::Path>,
                KvsFilePath,
                (const SnapshotId& snapshot_id),
                (const, noexcept, override));
    MOCK_METHOD(score::Result<score::filesystem::Path>,
                HashFilePath,
                (const SnapshotId& snapshot_id),
                (const, noexcept, override));
    MOCK_METHOD(score::Result<size_t>, GetStorageFileSize, (), (const, noexcept, override));
    MOCK_METHOD(score::Result<size_t>, CalculatePotentialSize, (), (const, noexcept, override));
};

}  // namespace score::kvs

#endif  // SCORE_KVS_KVS_MOCK_H
