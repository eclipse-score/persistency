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
use crate::error_code::ErrorCode;
use crate::kvs_api::{is_key_valid, InstanceId, KvsApi, KvsDefaults, KvsLoad, SnapshotId};
use crate::kvs_backend::KvsBackend;
use crate::kvs_builder::KvsData;
use crate::kvs_value::{KvsMap, KvsValue};
use crate::log::{error, warn, ScoreDebug};
use std::sync::{Arc, Mutex};

/// KVS instance parameters.
#[derive(ScoreDebug)]
pub struct KvsParameters {
    /// Instance ID.
    pub instance_id: InstanceId,

    /// Snapshot ID selected during instance initialization.
    pub snapshot_id: SnapshotId,

    /// Defaults handling mode.
    pub defaults: KvsDefaults,

    /// KVS load mode.
    pub kvs_load: KvsLoad,

    /// Backend.
    pub backend: Box<dyn KvsBackend>,
}

/// Key-value-storage data
pub struct Kvs {
    /// KVS instance data.
    data: Arc<Mutex<KvsData>>,

    /// KVS instance parameters.
    parameters: Arc<KvsParameters>,
}

impl Kvs {
    pub(crate) fn new(data: Arc<Mutex<KvsData>>, parameters: Arc<KvsParameters>) -> Self {
        Self { data, parameters }
    }

    /// KVS instance parameters.
    pub fn parameters(&self) -> &KvsParameters {
        &self.parameters
    }
}

impl KvsApi for Kvs {
    /// Resets a key-value-storage to its initial state
    ///
    /// # Return Values
    ///   * Ok: Reset of the KVS was successful
    ///   * `ErrorCode::MutexLockFailed`: Mutex locking failed
    fn reset(&self) -> Result<(), ErrorCode> {
        let mut data = self.data.lock()?;
        data.kvs_map = KvsMap::new();
        Ok(())
    }

    /// Sets a specified key to its default value.
    ///
    /// # Parameters
    ///    * 'key': The key to be set to its default value.
    ///
    /// # Return Values
    ///    * Ok: Set to a default value was successful
    ///    * `ErrorCode::MutexLockFailed`: Mutex locking failed
    ///    * `ErrorCode::KeyNotFound`: Key has no default value
    fn set_value_to_default(&self, key: &str) -> Result<(), ErrorCode> {
        // Validate key.
        if !is_key_valid(key) {
            error!("Provided key is not valid: {}", key);
            return Err(ErrorCode::InvalidKey);
        }

        // Get a default value.
        let mut data = self.data.lock()?;
        let default_value = match data.defaults_map.get(key) {
            Some(value) => value.clone(),
            None => {
                error!("Setting a default value to a key without a default value: {}", key);
                return Err(ErrorCode::KeyNotFound);
            },
        };

        // Set value.
        data.kvs_map.insert(key.to_string(), default_value);
        Ok(())
    }

    /// Get list of all keys
    ///
    /// # Return Values
    ///   * Ok: List of all keys
    ///   * `ErrorCode::MutexLockFailed`: Mutex locking failed
    fn get_all_keys(&self) -> Result<Vec<String>, ErrorCode> {
        let data = self.data.lock()?;
        Ok(data.kvs_map.keys().map(|x| x.to_string()).collect())
    }

    /// Check if a key exists
    ///
    /// # Parameters
    ///   * `key`: Key to check for existence
    ///
    /// # Return Values
    ///   * Ok(`true`): Key exists
    ///   * Ok(`false`): Key doesn't exist
    ///   * `ErrorCode::MutexLockFailed`: Mutex locking failed
    fn key_exists(&self, key: &str) -> Result<bool, ErrorCode> {
        let data = self.data.lock()?;
        Ok(data.kvs_map.contains_key(key))
    }

    /// Get the assigned value for a given key
    ///
    /// # Parameters
    ///   * `key`: Key to retrieve the value from
    ///
    /// # Return Value
    ///   * Ok: Type specific value if key was found
    ///   * `ErrorCode::MutexLockFailed`: Mutex locking failed
    ///   * `ErrorCode::KeyNotFound`: Key wasn't found in KVS nor in defaults
    fn get_value(&self, key: &str) -> Result<KvsValue, ErrorCode> {
        let data = self.data.lock()?;
        if let Some(value) = data.kvs_map.get(key) {
            Ok(value.clone())
        } else {
            error!("Key not found: {}", key);
            Err(ErrorCode::KeyNotFound)
        }
    }

    /// Get the assigned value for a given key
    ///
    /// See [Variants](https://docs.rs/tinyjson/latest/tinyjson/enum.JsonValue.html#variants) for
    /// supported value types.
    ///
    /// # Parameters
    ///   * `key`: Key to retrieve the value from
    ///
    /// # Return Value
    ///   * Ok: Type specific value if key was found
    ///   * `ErrorCode::MutexLockFailed`: Mutex locking failed
    ///   * `ErrorCode::ConversionFailed`: Type conversion failed
    ///   * `ErrorCode::KeyNotFound`: Key wasn't found in KVS nor in defaults
    fn get_value_as<T>(&self, key: &str) -> Result<T, ErrorCode>
    where
        for<'a> T: TryFrom<&'a KvsValue>,
        for<'a> <T as TryFrom<&'a KvsValue>>::Error: ScoreDebug,
    {
        let data = self.data.lock()?;
        if let Some(value) = data.kvs_map.get(key) {
            match T::try_from(value) {
                Ok(value) => Ok(value),
                Err(err) => {
                    error!("Failed to convert KVS value: {:#?}", err);
                    Err(ErrorCode::ConversionFailed)
                },
            }
        } else {
            error!("Key not found: {}", key);
            Err(ErrorCode::KeyNotFound)
        }
    }

    /// Get default value for a given key
    ///
    /// # Features
    ///   * `FEAT_REQ__KVS__default_values`
    ///   * `FEAT_REQ__KVS__default_value_retrieval`
    ///
    /// # Parameters
    ///   * `key`: Key to get the default for
    ///
    /// # Return Values
    ///   * Ok: `KvsValue` for the key
    ///   * `ErrorCode::KeyNotFound`: Key not found in defaults
    fn get_default_value(&self, key: &str) -> Result<KvsValue, ErrorCode> {
        let data = self.data.lock()?;
        if let Some(value) = data.defaults_map.get(key) {
            Ok(value.clone())
        } else {
            error!("Key not found: {}", key);
            Err(ErrorCode::KeyNotFound)
        }
    }

    /// Return if the value wasn't set yet and uses its default value
    ///
    /// # Features
    ///   * `FEAT_REQ__KVS__default_values`
    ///
    /// # Parameters
    ///   * `key`: Key to check if a default exists
    ///
    /// # Return Values
    ///   * Ok(true): Key currently returns the default value
    ///   * Ok(false): Key returns the set value
    ///   * `ErrorCode::MutexLockFailed`: Mutex locking failed
    ///   * `ErrorCode::KeyNotFound`: Key wasn't found
    fn is_value_default(&self, key: &str) -> Result<bool, ErrorCode> {
        let data = self.data.lock()?;
        if data.kvs_map.contains_key(key) {
            Ok(false)
        } else if data.defaults_map.contains_key(key) {
            Ok(true)
        } else {
            error!("Key not found: {}", key);
            Err(ErrorCode::KeyNotFound)
        }
    }

    /// Assign a value to a given key
    ///
    /// # Parameters
    ///   * `key`: Key to set value
    ///   * `value`: Value to be set
    ///
    /// # Return Values
    ///   * Ok: Value was assigned to key
    ///   * `ErrorCode::MutexLockFailed`: Mutex locking failed
    ///   * `ErrorCode::InvalidKey`: Key is not valid
    fn set_value<S: Into<String>, V: Into<KvsValue>>(&self, key: S, value: V) -> Result<(), ErrorCode> {
        // Validate key.
        let key = key.into();
        if !is_key_valid(&key) {
            error!("Provided key is not valid: {}", key);
            return Err(ErrorCode::InvalidKey);
        }

        let mut data = self.data.lock()?;
        data.kvs_map.insert(key, value.into());
        Ok(())
    }

    /// Remove a key
    ///
    /// # Parameters
    ///   * `key`: Key to remove
    ///
    /// # Return Values
    ///   * Ok: Key removed successfully
    ///   * `ErrorCode::MutexLockFailed`: Mutex locking failed
    ///   * `ErrorCode::KeyNotFound`: Key not found
    fn remove_key(&self, key: &str) -> Result<(), ErrorCode> {
        let mut data = self.data.lock()?;
        if data.kvs_map.remove(key).is_some() {
            Ok(())
        } else {
            error!("Key not found: {}", key);
            Err(ErrorCode::KeyNotFound)
        }
    }

    /// Flush the in-memory key-value-storage to the persistent storage
    ///
    /// # Features
    ///   * `FEAT_REQ__KVS__snapshots`
    ///   * `FEAT_REQ__KVS__persistency`
    ///   * `FEAT_REQ__KVS__integrity_check`
    ///
    /// # Return Values
    ///   * Ok: Flush successful
    ///   * `ErrorCode::MutexLockFailed`: Mutex locking failed
    ///   * `ErrorCode::JsonGeneratorError`: Failed to serialize to JSON
    ///   * `ErrorCode::ConversionFailed`: JSON could not serialize into String
    ///   * `ErrorCode::PhysicalStorageFailure`: Writing or renaming files in storage failed
    ///   * `ErrorCode::IntegrityCorrupted`: KVS or hash file of a snapshot is missing
    fn flush(&self) -> Result<(), ErrorCode> {
        if self.snapshot_max_count() == 0 {
            warn!("snapshot_max_count == 0, flush ignored");
            return Ok(());
        }

        let data = self.data.lock()?;
        self.parameters
            .backend
            .flush(self.parameters.instance_id, &data.kvs_map)
    }

    /// Get the count of snapshots
    ///
    /// # Return Values
    ///   * usize: Count of found snapshots
    fn snapshot_count(&self) -> usize {
        self.parameters.backend.snapshot_count(self.parameters.instance_id)
    }

    /// Return maximum number of snapshots to store.
    ///
    /// # Return Values
    ///   * usize: Maximum count of snapshots
    fn snapshot_max_count(&self) -> usize {
        self.parameters.backend.snapshot_max_count()
    }

    /// Recover key-value-storage from snapshot
    ///
    /// Restore a previously created KVS snapshot.
    ///
    /// # Features
    ///   * `FEAT_REQ__KVS__snapshots`
    ///
    /// # Parameters
    ///   * `id`: Snapshot ID
    ///
    /// # Return Values
    ///   * `Ok`: Snapshot restored
    ///   * `ErrorCode::InvalidSnapshotId`: Invalid snapshot ID
    ///   * `ErrorCode::ValidationFailed`: KVS hash validation failed
    ///   * `ErrorCode::JsonParserError`: JSON parser error
    ///   * `ErrorCode::KvsFileReadError`: KVS file read error
    ///   * `ErrorCode::KvsHashFileReadError`: KVS hash file read error
    ///   * `ErrorCode::UnmappedError`: Generic error
    fn snapshot_restore(&self, snapshot_id: SnapshotId) -> Result<(), ErrorCode> {
        let mut data = self.data.lock()?;
        data.kvs_map = self
            .parameters
            .backend
            .snapshot_restore(self.parameters.instance_id, snapshot_id)?;
        Ok(())
    }
}

#[cfg(test)]
mod kvs_tests {
    use crate::error_code::ErrorCode;
    use crate::json_backend::JsonBackendBuilder;
    use crate::kvs::{Kvs, KvsParameters};
    use crate::kvs_api::{InstanceId, KvsApi, KvsDefaults, KvsLoad, SnapshotId, MAX_KEY_LENGTH_BYTES};
    use crate::kvs_backend::KvsBackend;
    use crate::kvs_builder::KvsData;
    use crate::kvs_value::{KvsMap, KvsValue};
    use crate::log::ScoreDebug;
    use crate::test_utils::tempdir;
    use std::sync::{Arc, Mutex};

    /// Most tests can be performed with mocked backend.
    /// Only those with file handling must use concrete implementation.
    #[derive(PartialEq, Debug, ScoreDebug)]
    struct MockBackend;

    impl KvsBackend for MockBackend {
        fn load_kvs(&self, _instance_id: InstanceId, _snapshot_id: SnapshotId) -> Result<KvsMap, ErrorCode> {
            unimplemented!()
        }

        fn load_defaults(&self, _instance_id: InstanceId) -> Result<KvsMap, ErrorCode> {
            unimplemented!()
        }

        fn flush(&self, _instance_id: InstanceId, _kvs_map: &KvsMap) -> Result<(), ErrorCode> {
            unimplemented!()
        }

        fn snapshot_count(&self, _instance_id: InstanceId) -> usize {
            unimplemented!()
        }

        fn snapshot_max_count(&self) -> usize {
            unimplemented!()
        }

        fn snapshot_restore(&self, _instance_id: InstanceId, _snapshot_id: SnapshotId) -> Result<KvsMap, ErrorCode> {
            unimplemented!()
        }
    }

    fn get_kvs(backend: Box<dyn KvsBackend>, kvs_map: KvsMap, defaults_map: KvsMap) -> Kvs {
        let instance_id = InstanceId(1);
        let data = Arc::new(Mutex::new(KvsData { kvs_map, defaults_map }));
        let parameters = Arc::new(KvsParameters {
            instance_id,
            snapshot_id: SnapshotId(0),
            defaults: KvsDefaults::Optional,
            kvs_load: KvsLoad::Optional,
            backend,
        });
        Kvs::new(data, parameters)
    }

    #[test]
    fn test_new_ok() {
        // Check only if panic happens.
        get_kvs(Box::new(MockBackend), KvsMap::new(), KvsMap::new());
    }

    #[test]
    fn test_parameters_ok() {
        let kvs = get_kvs(Box::new(MockBackend), KvsMap::new(), KvsMap::new());
        assert_eq!(kvs.parameters().instance_id, InstanceId(1));
        assert_eq!(kvs.parameters().defaults, KvsDefaults::Optional);
        assert_eq!(kvs.parameters().kvs_load, KvsLoad::Optional);
        assert!(kvs.parameters().backend.dyn_eq(&MockBackend));
    }

    #[test]
    fn test_reset() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([
                ("example1".to_string(), KvsValue::from("explicit_value")),
                ("example2".to_string(), KvsValue::from(true)),
            ]),
            KvsMap::from([("example1".to_string(), KvsValue::from("default_value"))]),
        );

        kvs.reset().unwrap();
        assert_eq!(kvs.get_all_keys().unwrap().len(), 0);
        assert!(kvs
            .get_value_as::<String>("example1")
            .is_err_and(|e| e == ErrorCode::KeyNotFound));
        assert!(kvs
            .get_value_as::<bool>("example2")
            .is_err_and(|e| e == ErrorCode::KeyNotFound));
    }

    #[cfg_attr(miri, ignore)]
    #[test]
    fn test_set_value_to_default() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([
                ("example1".to_string(), KvsValue::from("explicit_value")),
                ("example2".to_string(), KvsValue::from(true)),
            ]),
            KvsMap::from([
                ("example1".to_string(), KvsValue::from("default_value")),
                ("example3".to_string(), KvsValue::from(123.4)),
            ]),
        );

        // Written key with a default value - default value is written.
        kvs.set_value_to_default("example1").unwrap();
        assert_eq!(kvs.get_value_as::<String>("example1").unwrap(), "default_value");
        assert!(!kvs.is_value_default("example1").unwrap());

        // Not written key with a default value - default value is written.
        kvs.set_value_to_default("example3").unwrap();
        assert_eq!(kvs.get_value_as::<f64>("example3").unwrap(), 123.4);
        assert!(!kvs.is_value_default("example3").unwrap());

        // Key without a default value - explicit value is kept.
        assert!(kvs
            .set_value_to_default("example2")
            .is_err_and(|e| e == ErrorCode::KeyNotFound));
        assert!(kvs.get_value_as::<bool>("example2").unwrap());
    }

    #[test]
    fn test_set_value_to_default_invalid_key() {
        let defaults_map = KvsMap::from_iter(
            invalid_keys()
                .into_iter()
                .map(|key| (key, KvsValue::from("default_value"))),
        );
        let kvs = get_kvs(Box::new(MockBackend), KvsMap::new(), defaults_map);

        // Keys are validated before the default value lookup.
        for key in invalid_keys() {
            assert!(
                kvs.set_value_to_default(&key)
                    .is_err_and(|e| e == ErrorCode::InvalidKey),
                "key: {key:?}"
            );
        }
        assert!(kvs.get_all_keys().unwrap().is_empty());
    }

    #[test]
    fn test_get_all_keys_some() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([
                ("example1".to_string(), KvsValue::from("value")),
                ("example2".to_string(), KvsValue::from(true)),
            ]),
            KvsMap::new(),
        );

        let mut keys = kvs.get_all_keys().unwrap();
        keys.sort();
        assert_eq!(keys, vec!["example1", "example2"]);
    }

    #[test]
    fn test_get_all_keys_empty() {
        let kvs = get_kvs(Box::new(MockBackend), KvsMap::new(), KvsMap::new());

        let keys = kvs.get_all_keys().unwrap();
        assert_eq!(keys.len(), 0);
    }

    #[test]
    fn test_key_exists_found() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([
                ("example1".to_string(), KvsValue::from("value")),
                ("example2".to_string(), KvsValue::from(true)),
            ]),
            KvsMap::new(),
        );

        assert!(kvs.key_exists("example1").unwrap());
        assert!(kvs.key_exists("example2").unwrap());
    }

    #[test]
    fn test_key_exists_not_found() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([
                ("example1".to_string(), KvsValue::from("value")),
                ("example2".to_string(), KvsValue::from(true)),
            ]),
            KvsMap::new(),
        );

        assert!(!kvs.key_exists("invalid_key").unwrap());
    }

    #[test]
    fn test_get_value_found() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([
                ("example1".to_string(), KvsValue::from("value")),
                ("example2".to_string(), KvsValue::from(true)),
            ]),
            KvsMap::new(),
        );

        let value = kvs.get_value("example1").unwrap();
        assert_eq!(value, KvsValue::String("value".to_string()));
    }

    #[test]
    fn test_get_value_available_default() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([("example2".to_string(), KvsValue::from(true))]),
            KvsMap::from([("example1".to_string(), KvsValue::from("default_value"))]),
        );

        assert!(kvs.get_value("example1").is_err_and(|e| e == ErrorCode::KeyNotFound));
    }

    #[test]
    fn test_get_value_not_found() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([("example2".to_string(), KvsValue::from(true))]),
            KvsMap::from([("example1".to_string(), KvsValue::from("default_value"))]),
        );

        assert!(kvs.get_value("invalid_key").is_err_and(|e| e == ErrorCode::KeyNotFound));
    }

    #[test]
    fn test_get_value_as_found() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([
                ("example1".to_string(), KvsValue::from("value")),
                ("example2".to_string(), KvsValue::from(true)),
            ]),
            KvsMap::new(),
        );

        let value = kvs.get_value_as::<String>("example1").unwrap();
        assert_eq!(value, "value");
    }

    #[test]
    fn test_get_value_as_available_default() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([("example2".to_string(), KvsValue::from(true))]),
            KvsMap::from([("example1".to_string(), KvsValue::from("default_value"))]),
        );

        assert!(kvs
            .get_value_as::<String>("example1")
            .is_err_and(|e| e == ErrorCode::KeyNotFound));
    }

    #[test]
    fn test_get_value_as_not_found() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([("example2".to_string(), KvsValue::from(true))]),
            KvsMap::from([("example1".to_string(), KvsValue::from("default_value"))]),
        );

        assert!(kvs
            .get_value_as::<String>("invalid_key")
            .is_err_and(|e| e == ErrorCode::KeyNotFound));
    }

    #[test]
    fn test_get_value_as_invalid_type() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([
                ("example1".to_string(), KvsValue::from("value")),
                ("example2".to_string(), KvsValue::from(true)),
            ]),
            KvsMap::new(),
        );

        assert!(kvs
            .get_value_as::<f64>("example1")
            .is_err_and(|e| e == ErrorCode::ConversionFailed));
    }

    #[test]
    fn test_get_value_as_default_invalid_type() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([("example2".to_string(), KvsValue::from(true))]),
            KvsMap::from([("example1".to_string(), KvsValue::from("default_value"))]),
        );

        assert!(kvs
            .get_value_as::<f64>("example1")
            .is_err_and(|e| e == ErrorCode::KeyNotFound));
    }

    /// comp_req__kvs__key_naming: keys that must be rejected because they contain
    /// characters outside printable ASCII (0x20 - 0x7E) (length is within limits).
    fn invalid_character_keys() -> Vec<String> {
        vec![
            // Characters just outside the allowed range.
            "\x1f".to_string(),
            "\x7f".to_string(),
            // Control characters inside a key.
            "tab\tkey".to_string(),
            "new\nline".to_string(),
            "nul\0key".to_string(),
            // Valid UTF-8, but not ASCII.
            "ąę".to_string(),
            "greek ημα".to_string(),
            "emoji ✅".to_string(),
            "\u{80}".to_string(),
        ]
    }

    /// Keys that must be rejected - empty, too long or with invalid content.
    fn invalid_keys() -> Vec<String> {
        let mut keys = vec![String::new(), "k".repeat(MAX_KEY_LENGTH_BYTES + 1)];
        keys.extend(invalid_character_keys());
        keys
    }

    #[test]
    fn test_get_value_invalid_key() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([("example1".to_string(), KvsValue::from("value"))]),
            KvsMap::new(),
        );

        // Keys are validated only when set - a key that is not valid is reported as missing.
        for key in invalid_keys() {
            assert!(
                kvs.get_value(&key).is_err_and(|e| e == ErrorCode::KeyNotFound),
                "key: {key:?}"
            );
        }
    }

    #[test]
    fn test_get_value_as_invalid_key() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([("example1".to_string(), KvsValue::from("value"))]),
            KvsMap::new(),
        );

        // Keys are validated only when set - a key that is not valid is reported as missing.
        for key in invalid_keys() {
            assert!(
                kvs.get_value_as::<String>(&key)
                    .is_err_and(|e| e == ErrorCode::KeyNotFound),
                "key: {key:?}"
            );
        }
    }

    #[test]
    fn test_get_default_value_found() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([
                ("example1".to_string(), KvsValue::from("value")),
                ("example2".to_string(), KvsValue::from(true)),
            ]),
            KvsMap::from([("example3".to_string(), KvsValue::from("default"))]),
        );

        let value = kvs.get_default_value("example3").unwrap();
        assert_eq!(value, KvsValue::String("default".to_string()));
    }

    #[test]
    fn test_get_default_value_not_found() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([
                ("example1".to_string(), KvsValue::from("value")),
                ("example2".to_string(), KvsValue::from(true)),
            ]),
            KvsMap::from([("example3".to_string(), KvsValue::from("default"))]),
        );

        assert!(kvs
            .get_default_value("invalid_key")
            .is_err_and(|e| e == ErrorCode::KeyNotFound));
    }

    #[test]
    fn test_is_value_default_false() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([
                ("example1".to_string(), KvsValue::from("value")),
                ("example2".to_string(), KvsValue::from(true)),
            ]),
            KvsMap::from([("example1".to_string(), KvsValue::from("default"))]),
        );

        assert!(!kvs.is_value_default("example1").unwrap());
    }

    #[test]
    fn test_is_value_default_true() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([
                ("example1".to_string(), KvsValue::from("value")),
                ("example2".to_string(), KvsValue::from(true)),
            ]),
            KvsMap::from([("example3".to_string(), KvsValue::from("default"))]),
        );

        assert!(kvs.is_value_default("example3").unwrap());
    }

    #[test]
    fn test_is_value_default_not_found() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([
                ("example1".to_string(), KvsValue::from("value")),
                ("example2".to_string(), KvsValue::from(true)),
            ]),
            KvsMap::from([("example1".to_string(), KvsValue::from("default"))]),
        );

        assert!(kvs
            .is_value_default("invalid_key")
            .is_err_and(|e| e == ErrorCode::KeyNotFound));
    }

    #[test]
    fn test_set_value_new() {
        let kvs = get_kvs(Box::new(MockBackend), KvsMap::new(), KvsMap::new());

        kvs.set_value("key", "value").unwrap();
        assert_eq!(kvs.get_value_as::<String>("key").unwrap(), "value");
    }

    #[test]
    fn test_set_value_exists() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([("key".to_string(), KvsValue::from("old_value"))]),
            KvsMap::new(),
        );

        kvs.set_value("key", "new_value").unwrap();
        assert_eq!(kvs.get_value_as::<String>("key").unwrap(), "new_value");
    }

    #[test]
    fn test_set_value_valid_keys() {
        let kvs = get_kvs(Box::new(MockBackend), KvsMap::new(), KvsMap::new());

        // comp_req__kvs__key_naming: any key consisting of printable ASCII characters is accepted.
        // comp_req__kvs__key_length: key of `MAX_KEY_LENGTH_BYTES` is accepted.
        let mut valid_keys = vec![
            "a".to_string(),
            "Z".to_string(),
            "0".to_string(),
            "-".to_string(),
            "_".to_string(),
            "snake_case".to_string(),
            "kebab-case".to_string(),
            "Mixed_09-key".to_string(),
            "with space".to_string(),
            "dot.key".to_string(),
            "slash/key".to_string(),
            // Boundaries of the allowed range.
            " ".to_string(),
            "~".to_string(),
            "k".repeat(MAX_KEY_LENGTH_BYTES),
        ];
        // Every allowed character on its own.
        valid_keys.extend((0x20u8..=0x7E).map(|b| char::from(b).to_string()));
        for key in valid_keys {
            assert!(kvs.set_value(key.clone(), 123.4).is_ok(), "key: {key:?}");
            assert!(kvs.key_exists(&key).unwrap(), "key: {key:?}");
        }
    }

    #[test]
    fn test_set_value_empty_key() {
        let kvs = get_kvs(Box::new(MockBackend), KvsMap::new(), KvsMap::new());

        // comp_req__kvs__key_length: an empty key is rejected.
        assert!(kvs.set_value("", 123.4).is_err_and(|e| e == ErrorCode::InvalidKey));
        assert!(kvs.get_all_keys().unwrap().is_empty());
    }

    #[test]
    fn test_set_value_key_too_long() {
        let kvs = get_kvs(Box::new(MockBackend), KvsMap::new(), KvsMap::new());

        // comp_req__kvs__key_length: a key of `MAX_KEY_LENGTH_BYTES + 1` bytes is rejected.
        let key = "k".repeat(MAX_KEY_LENGTH_BYTES + 1);
        assert!(kvs.set_value(key, 123.4).is_err_and(|e| e == ErrorCode::InvalidKey));
        assert!(kvs.get_all_keys().unwrap().is_empty());
    }

    #[test]
    fn test_set_value_invalid_characters() {
        let kvs = get_kvs(Box::new(MockBackend), KvsMap::new(), KvsMap::new());

        for key in invalid_character_keys() {
            assert!(
                kvs.set_value(key.clone(), 123.4)
                    .is_err_and(|e| e == ErrorCode::InvalidKey),
                "key: {key:?}"
            );
        }
        assert!(kvs.get_all_keys().unwrap().is_empty());
    }

    #[test]
    fn test_remove_key_found() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([
                ("example1".to_string(), KvsValue::from("value")),
                ("example2".to_string(), KvsValue::from(true)),
            ]),
            KvsMap::new(),
        );

        kvs.remove_key("example1").unwrap();
        assert!(!kvs.key_exists("example1").unwrap());
    }

    #[test]
    fn test_remove_key_not_found() {
        let kvs = get_kvs(
            Box::new(MockBackend),
            KvsMap::from([
                ("example1".to_string(), KvsValue::from("value")),
                ("example2".to_string(), KvsValue::from(true)),
            ]),
            KvsMap::new(),
        );

        assert!(kvs
            .remove_key("invalid_key")
            .is_err_and(|e| e == ErrorCode::KeyNotFound));
    }

    #[test]
    fn test_flush() {
        let dir = tempdir().unwrap();
        let dir_path = dir.path().to_path_buf();
        let backend = Box::new(JsonBackendBuilder::new().working_dir(dir_path).build());
        let kvs = get_kvs(
            backend.clone(),
            KvsMap::from([("key".to_string(), KvsValue::from("value"))]),
            KvsMap::new(),
        );

        kvs.flush().unwrap();

        // Functions below check if file exist.
        let instance_id = kvs.parameters().instance_id;
        let snapshot_id = SnapshotId(0);
        assert!(backend.kvs_file_path(instance_id, snapshot_id).exists());
        assert!(backend.hash_file_path(instance_id, snapshot_id).exists());
    }

    #[test]
    fn test_set_value_t_v_keys_flush_and_load() {
        let dir = tempdir().unwrap();
        let dir_path = dir.path().to_path_buf();
        let backend = Box::new(JsonBackendBuilder::new().working_dir(dir_path).build());
        let kvs = get_kvs(backend.clone(), KvsMap::new(), KvsMap::new());

        // "t" and "v" are valid user keys, also inside nested objects.
        let nested = KvsMap::from([
            ("t".to_string(), KvsValue::from("x")),
            ("v".to_string(), KvsValue::from(7i32)),
        ]);
        kvs.set_value("t", "obj").unwrap();
        kvs.set_value("v", 42i32).unwrap();
        kvs.set_value("nested", nested.clone()).unwrap();
        kvs.flush().unwrap();

        let instance_id = kvs.parameters().instance_id;
        let loaded = backend.load_kvs(instance_id, SnapshotId(0)).unwrap();
        assert_eq!(
            loaded,
            KvsMap::from([
                ("t".to_string(), KvsValue::from("obj")),
                ("v".to_string(), KvsValue::from(42i32)),
                ("nested".to_string(), KvsValue::from(nested)),
            ])
        );
    }

    #[test]
    fn test_flush_snapshot_max_count_zero() {
        let dir = tempdir().unwrap();
        let dir_path = dir.path().to_path_buf();
        const MAX_COUNT: usize = 0;
        let kvs = get_kvs(
            Box::new(
                JsonBackendBuilder::new()
                    .working_dir(dir_path)
                    .snapshot_max_count(MAX_COUNT)
                    .build(),
            ),
            KvsMap::new(),
            KvsMap::new(),
        );

        // Flush several times.
        for _ in 0..MAX_COUNT + 1 {
            kvs.flush().unwrap();
        }

        assert_eq!(kvs.snapshot_count(), MAX_COUNT);
    }

    #[test]
    fn test_flush_snapshot_max_count_one() {
        let dir = tempdir().unwrap();
        let dir_path = dir.path().to_path_buf();
        const MAX_COUNT: usize = 1;
        let kvs = get_kvs(
            Box::new(
                JsonBackendBuilder::new()
                    .working_dir(dir_path)
                    .snapshot_max_count(MAX_COUNT)
                    .build(),
            ),
            KvsMap::new(),
            KvsMap::new(),
        );

        // Flush several times.
        for _ in 0..MAX_COUNT + 1 {
            kvs.flush().unwrap();
        }

        assert_eq!(kvs.snapshot_count(), MAX_COUNT);
    }

    #[test]
    fn test_flush_snapshot_max_count_default() {
        let dir = tempdir().unwrap();
        let dir_path = dir.path().to_path_buf();
        const EXPECTED_MAX_COUNT: usize = 3;
        let kvs = get_kvs(
            Box::new(JsonBackendBuilder::new().working_dir(dir_path).build()),
            KvsMap::new(),
            KvsMap::new(),
        );

        // Flush several times.
        for _ in 0..EXPECTED_MAX_COUNT + 1 {
            kvs.flush().unwrap();
        }

        assert_eq!(kvs.snapshot_count(), EXPECTED_MAX_COUNT);
    }

    #[test]
    fn test_snapshot_count_zero() {
        let dir = tempdir().unwrap();
        let dir_path = dir.path().to_path_buf();
        let kvs = get_kvs(
            Box::new(JsonBackendBuilder::new().working_dir(dir_path).build()),
            KvsMap::new(),
            KvsMap::new(),
        );
        assert_eq!(kvs.snapshot_count(), 0);
    }

    #[test]
    fn test_snapshot_count_to_one() {
        let dir = tempdir().unwrap();
        let dir_path = dir.path().to_path_buf();
        let kvs = get_kvs(
            Box::new(JsonBackendBuilder::new().working_dir(dir_path).build()),
            KvsMap::new(),
            KvsMap::new(),
        );
        kvs.flush().unwrap();
        assert_eq!(kvs.snapshot_count(), 1);
    }

    #[test]
    fn test_snapshot_count_to_max() {
        let dir = tempdir().unwrap();
        let dir_path = dir.path().to_path_buf();
        let kvs = get_kvs(
            Box::new(JsonBackendBuilder::new().working_dir(dir_path).build()),
            KvsMap::new(),
            KvsMap::new(),
        );
        for i in 1..=kvs.snapshot_max_count() {
            kvs.flush().unwrap();
            assert_eq!(kvs.snapshot_count(), i);
        }
        kvs.flush().unwrap();
        kvs.flush().unwrap();
        assert_eq!(kvs.snapshot_count(), kvs.snapshot_max_count());
    }

    #[test]
    fn test_snapshot_max_count() {
        let dir = tempdir().unwrap();
        let dir_path = dir.path().to_path_buf();
        let kvs = get_kvs(
            Box::new(JsonBackendBuilder::new().working_dir(dir_path).build()),
            KvsMap::new(),
            KvsMap::new(),
        );
        assert_eq!(kvs.snapshot_max_count(), 3);
    }

    #[test]
    fn test_snapshot_restore_ok() {
        let dir = tempdir().unwrap();
        let dir_path = dir.path().to_path_buf();
        let kvs = get_kvs(
            Box::new(JsonBackendBuilder::new().working_dir(dir_path).build()),
            KvsMap::new(),
            KvsMap::new(),
        );
        for i in 1..=kvs.snapshot_max_count() {
            kvs.set_value("counter", KvsValue::I32(i as i32)).unwrap();
            kvs.flush().unwrap();
        }

        kvs.snapshot_restore(SnapshotId(1)).unwrap();
        assert_eq!(kvs.get_value_as::<i32>("counter").unwrap(), 2);
    }

    #[test]
    fn test_snapshot_restore_invalid_id() {
        let dir = tempdir().unwrap();
        let dir_path = dir.path().to_path_buf();
        let kvs = get_kvs(
            Box::new(JsonBackendBuilder::new().working_dir(dir_path).build()),
            KvsMap::new(),
            KvsMap::new(),
        );
        for i in 1..=kvs.snapshot_max_count() {
            kvs.set_value("counter", KvsValue::I32(i as i32)).unwrap();
            kvs.flush().unwrap();
        }

        assert!(kvs
            .snapshot_restore(SnapshotId(123))
            .is_err_and(|e| e == ErrorCode::InvalidSnapshotId));
    }

    #[test]
    fn test_snapshot_restore_current_id() {
        let dir = tempdir().unwrap();
        let dir_path = dir.path().to_path_buf();
        let kvs = get_kvs(
            Box::new(JsonBackendBuilder::new().working_dir(dir_path).build()),
            KvsMap::new(),
            KvsMap::new(),
        );
        for i in 1..=kvs.snapshot_max_count() {
            kvs.set_value("counter", KvsValue::I32(i as i32)).unwrap();
            kvs.flush().unwrap();
        }

        assert!(kvs
            .snapshot_restore(SnapshotId(0))
            .is_err_and(|e| e == ErrorCode::InvalidSnapshotId));
    }

    #[test]
    fn test_snapshot_restore_not_available() {
        let dir = tempdir().unwrap();
        let dir_path = dir.path().to_path_buf();
        let kvs = get_kvs(
            Box::new(JsonBackendBuilder::new().working_dir(dir_path).build()),
            KvsMap::new(),
            KvsMap::new(),
        );
        for i in 1..=2 {
            kvs.set_value("counter", KvsValue::I32(i)).unwrap();
            kvs.flush().unwrap();
        }

        assert!(kvs
            .snapshot_restore(SnapshotId(3))
            .is_err_and(|e| e == ErrorCode::InvalidSnapshotId));
    }
}
