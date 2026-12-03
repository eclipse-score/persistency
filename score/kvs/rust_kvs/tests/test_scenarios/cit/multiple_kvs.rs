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

/// Time between checks for the release file.
const HOLD_POLL: Duration = Duration::from_millis(10);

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

/// Create the input file "create_field", then wait until the input file "wait_field" exists.
///
/// Check for the file every "poll" and panic after "timeout_ms" milliseconds.
fn create_and_wait(v: &Value, create_field: &str, wait_field: &str, poll: Duration) {
    let create_file = v[create_field]
        .as_str()
        .unwrap_or_else(|| panic!("Failed to parse \"{create_field}\" field"));
    let wait_file = v[wait_field]
        .as_str()
        .unwrap_or_else(|| panic!("Failed to parse \"{wait_field}\" field"));
    let timeout = Duration::from_millis(v["timeout_ms"].as_u64().expect("Failed to parse \"timeout_ms\" field"));

    fs::File::create(create_file).expect("Failed to create file");

    let deadline = Instant::now() + timeout;
    while !Path::new(wait_file).exists() {
        assert!(Instant::now() <= deadline, "File did not appear in time: {wait_file}");
        thread::sleep(poll);
    }
}

/// Open the KVS and keep it open until the input file "release_file" exists.
///
/// Create the input file "ready_file" when the KVS is open.
/// Wait for the release file at most "timeout_ms" milliseconds.
/// Panic if the open fails or the release file does not appear in time.
/// With the input "closed_file", close the KVS after the open and create the closed file instead of the ready file.
/// Log nothing.
struct HoldInstance;

impl Scenario for HoldInstance {
    fn name(&self) -> &str {
        "hold_instance"
    }

    fn run(&self, input: &str) -> Result<(), String> {
        let v: Value = serde_json::from_str(input).expect("Failed to parse input string");
        let params = KvsParameters::from_value(&v).expect("Failed to parse parameters");

        let kvs = kvs_instance(params).expect("Failed to create KVS instance");
        if v.get("closed_file").is_some() {
            // Close the KVS, but keep the process running.
            drop(kvs);
            create_and_wait(&v, "closed_file", "release_file", HOLD_POLL);
        } else {
            // Keep the KVS open until the scenario ends.
            create_and_wait(&v, "ready_file", "release_file", HOLD_POLL);
        }

        Ok(())
    }
}

/// Open the KVS and log the result with "instance_id".
///
/// Log "opened" = true if the open succeeds.
/// Log "opened" = false and the error as "open_error" if the open fails.
/// With the input "start_file", create the input file "waiting_file" and wait for the start file before the open.
/// With the input "release_file", keep a successful open like "hold_instance".
struct OpenInstance;

impl Scenario for OpenInstance {
    fn name(&self) -> &str {
        "open_instance"
    }

    fn run(&self, input: &str) -> Result<(), String> {
        let v: Value = serde_json::from_str(input).expect("Failed to parse input string");
        let params = KvsParameters::from_value(&v).expect("Failed to parse parameters");
        let instance_id = usize::from(params.instance_id);
        if v.get("start_file").is_some() {
            // Short checks, so processes at the same start file open close together.
            create_and_wait(&v, "waiting_file", "start_file", Duration::from_millis(1));
        }
        match kvs_instance(params) {
            Ok(_kvs) => {
                info!(instance_id, opened = true);
                if v.get("release_file").is_some() {
                    create_and_wait(&v, "ready_file", "release_file", HOLD_POLL);
                }
            },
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
