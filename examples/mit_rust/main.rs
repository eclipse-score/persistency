// *******************************************************************************
// Copyright (c) 2026 Contributors to the Eclipse Foundation
//
// See the NOTICE file(s) distributed with this work for additional
// information regarding copyright ownership.
//
// This program and the accompanying materials are made available under the
// terms of the Apache License Version 2.0 which is available at
// <https://www.apache.org/licenses/LICENSE-2.0>
//
// SPDX-License-Identifier: Apache-2.0
// *******************************************************************************

use rust_kvs::prelude::{ErrorCode, InstanceId, KvsApi, KvsBuilder, KvsDefaults, KvsLoad};

fn main() -> Result<(), ErrorCode> {
    let kvs = KvsBuilder::new(InstanceId(0))
        .defaults(KvsDefaults::Ignored)
        .kvs_load(KvsLoad::Ignored)
        .build()?;

    kvs.set_value("username", "alice")?;
    let username = kvs.get_value_as::<String>("username")?;
    assert_eq!(username, "alice", "KVS returned an unexpected value");
    println!("username: {username}");
    Ok(())
}

#[test]
fn writes_and_reads_value() -> Result<(), ErrorCode> {
    main()
}
