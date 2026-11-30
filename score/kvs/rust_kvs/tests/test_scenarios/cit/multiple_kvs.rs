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
use crate::helpers::kvs_instance::kvs_instance;
use crate::helpers::kvs_parameters::KvsParameters;
use rust_kvs::prelude::KvsApi;
use serde_json::Value;
use std::fs;
use std::path::Path;
use std::thread;
use std::time::{Duration, Instant};
use test_scenarios_rust::scenario::{Scenario, ScenarioGroup, ScenarioGroupImpl};
use tracing::info;

struct MultipleInstanceIds;

impl Scenario for MultipleInstanceIds {
    fn name(&self) -> &str {
        "multiple_instance_ids"
    }

    fn run(&self, input: &str) -> Result<(), String> {
        // Values.
        let keyname = "number".to_string();
        let value1 = 111.1;
        let value2 = 222.2;

        // Parameters.
        let v: Value = serde_json::from_str(input).expect("Failed to parse input string");
        let params1 = KvsParameters::from_value(&v["kvs_parameters_1"]).expect("Failed to parse parameters");
        let params2 = KvsParameters::from_value(&v["kvs_parameters_2"]).expect("Failed to parse parameters");
        {
            // Create first KVS instance.
            let kvs1 = kvs_instance(params1.clone()).expect("Failed to create KVS instance");

            // Create second KVS instance.
            let kvs2 = kvs_instance(params2.clone()).expect("Failed to create KVS instance");

            // Set values to both KVS instances.
            kvs1.set_value(&keyname, value1).expect("Failed to set value");
            kvs2.set_value(&keyname, value2).expect("Failed to set value");

            // Flush KVS.
            kvs1.flush().expect("Failed to flush first instance");
            kvs2.flush().expect("Failed to flush second instance");
        }

        {
            // Second KVS run.
            let kvs1 = kvs_instance(params1).expect("Failed to create KVS instance");
            let kvs2 = kvs_instance(params2).expect("Failed to create KVS instance");

            let value1 = kvs1.get_value_as::<f64>(&keyname).expect("Failed to read value");
            info!(instance = "kvs1", key = keyname, value = value1);
            let value2 = kvs2.get_value_as::<f64>(&keyname).expect("Failed to read value");
            info!(instance = "kvs2", key = keyname, value = value2);
        }

        Ok(())
    }
}

struct SameInstanceIdSameValue;

impl Scenario for SameInstanceIdSameValue {
    fn name(&self) -> &str {
        "same_instance_id_same_value"
    }

    fn run(&self, input: &str) -> Result<(), String> {
        // Values.
        let keyname = "number".to_string();
        let value = 111.1;

        // Parameters.
        let params = KvsParameters::from_json(input).expect("Failed to parse parameters");
        {
            // Create first KVS instance.
            let kvs1 = kvs_instance(params.clone()).expect("Failed to create KVS instance");

            // Create seconds KVS instance.
            let kvs2 = kvs_instance(params.clone()).expect("Failed to create KVS instance");

            // Set values to both KVS instances.
            kvs1.set_value(&keyname, value).expect("Failed to set value");
            kvs2.set_value(&keyname, value).expect("Failed to set value");

            // Flush KVS.
            kvs1.flush().expect("Failed to flush first instance");
            kvs2.flush().expect("Failed to flush second instance");
        }

        {
            // Second KVS run.
            let kvs1 = kvs_instance(params.clone()).expect("Failed to create KVS instance");
            let kvs2 = kvs_instance(params).expect("Failed to create KVS instance");

            let value1 = kvs1.get_value_as::<f64>(&keyname).expect("Failed to read value");
            info!(instance = "kvs1", key = keyname, value = value1);
            let value2 = kvs2.get_value_as::<f64>(&keyname).expect("Failed to read value");
            info!(instance = "kvs2", key = keyname, value = value2);
        }

        Ok(())
    }
}

struct SameInstanceIdDifferentValue;

impl Scenario for SameInstanceIdDifferentValue {
    fn name(&self) -> &str {
        "same_instance_id_diff_value"
    }

    fn run(&self, input: &str) -> Result<(), String> {
        // Values.
        let keyname = "number".to_string();
        let value1 = 111.1;
        let value2 = 222.2;

        // Parameters.
        let params = KvsParameters::from_json(input).expect("Failed to parse parameters");
        {
            // Create first KVS instance.
            let kvs1 = kvs_instance(params.clone()).expect("Failed to create KVS instance");

            // Create seconds KVS instance.
            let kvs2 = kvs_instance(params.clone()).expect("Failed to create KVS instance");

            // Set values to both KVS instances.
            kvs1.set_value(&keyname, value1).expect("Failed to set value");
            kvs2.set_value(&keyname, value2).expect("Failed to set value");

            // Both handles share one in-memory state, so the first sees the second's write before any flush.
            let shared_value = kvs1.get_value_as::<f64>(&keyname).expect("Failed to read value");
            info!(instance = "kvs1_before_flush", key = keyname, value = shared_value);

            // Flush KVS.
            kvs1.flush().expect("Failed to flush first instance");
            kvs2.flush().expect("Failed to flush second instance");
        }

        {
            // Second KVS run.
            let kvs1 = kvs_instance(params.clone()).expect("Failed to create KVS instance");
            let kvs2 = kvs_instance(params).expect("Failed to create KVS instance");

            let value1 = kvs1.get_value_as::<f64>(&keyname).expect("Failed to read value");
            info!(instance = "kvs1", key = keyname, value = value1);
            let value2 = kvs2.get_value_as::<f64>(&keyname).expect("Failed to read value");
            info!(instance = "kvs2", key = keyname, value = value2);
        }

        Ok(())
    }
}

/// Open the KVS and keep it open until the input file "release_file" exists.
///
/// Create the input file "ready_file" when the KVS is open.
/// Wait for the release file at most "timeout_ms" milliseconds.
/// Panic if the open fails or the release file does not appear in time.
/// Log nothing.
struct HoldInstance;

impl Scenario for HoldInstance {
    fn name(&self) -> &str {
        "hold_instance"
    }

    fn run(&self, input: &str) -> Result<(), String> {
        let v: Value = serde_json::from_str(input).expect("Failed to parse input string");
        let ready_file = v["ready_file"].as_str().expect("Failed to parse \"ready_file\" field");
        let release_file = v["release_file"]
            .as_str()
            .expect("Failed to parse \"release_file\" field");
        let timeout = Duration::from_millis(v["timeout_ms"].as_u64().expect("Failed to parse \"timeout_ms\" field"));
        let params = KvsParameters::from_value(&v).expect("Failed to parse parameters");

        // Keep the KVS open until the scenario ends.
        let _kvs = kvs_instance(params).expect("Failed to create KVS instance");
        fs::File::create(ready_file).expect("Failed to create ready file");

        let deadline = Instant::now() + timeout;
        while !Path::new(release_file).exists() {
            assert!(
                Instant::now() <= deadline,
                "Release file did not appear in time: {release_file}"
            );
            thread::sleep(Duration::from_millis(10));
        }

        Ok(())
    }
}

/// Open the KVS and log the result with "instance_id".
///
/// Log "opened" = true if the open succeeds.
/// Log "opened" = false and the error as "open_error" if the open fails.
struct OpenInstance;

impl Scenario for OpenInstance {
    fn name(&self) -> &str {
        "open_instance"
    }

    fn run(&self, input: &str) -> Result<(), String> {
        let params = KvsParameters::from_json(input).expect("Failed to parse parameters");
        let instance_id = usize::from(params.instance_id);
        match kvs_instance(params) {
            Ok(_) => info!(instance_id, opened = true),
            Err(e) => info!(instance_id, opened = false, open_error = format!("{e:?}")),
        }

        Ok(())
    }
}

pub fn multiple_kvs_group() -> Box<dyn ScenarioGroup> {
    Box::new(ScenarioGroupImpl::new(
        "multiple_kvs",
        vec![
            Box::new(MultipleInstanceIds),
            Box::new(SameInstanceIdSameValue),
            Box::new(SameInstanceIdDifferentValue),
            Box::new(HoldInstance),
            Box::new(OpenInstance),
        ],
        vec![],
    ))
}
