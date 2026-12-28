<!-- ----------------------------------------------------------------------------
  Copyright (c) 2026 Contributors to the Eclipse Foundation

  See the NOTICE file(s) distributed with this work for additional
  information regarding copyright ownership.

  This program and the accompanying materials are made available under the
  terms of the Apache License Version 2.0 which is available at
  https://www.apache.org/licenses/LICENSE-2.0

  SPDX-License-Identifier: Apache-2.0
----------------------------------------------------------------------------- -->

# kvs_tool — generate KVS default storage and storage files

Interactive host tool that writes one of two file pairs of a KVS instance:

| Menu choice | Files | Meaning | Permissions | Place in |
| --- | --- | --- | --- | --- |
| `1` default storage file | `kvs_<instance_id>_default.json` / `.hash` | default values | `0440` | `default_storage_dir` |
| `2` storage file | `kvs_<instance_id>_0.json` / `.hash` | current stored values (slot 0) | `0640` | `working_dir` |

The files are produced by `score::kvs` itself: the tool opens a fresh instance in a uniquely named temporary
directory (`.kvs_tool_tmp_XXXXXX`) inside the output directory, calls `SetValue` for every entry and `Flush`,
and renames the resulting files into place unchanged. Their format and Adler-32 `.hash` therefore always
match what `score::kvs` expects when loading them. Default storage files are made read-only (`0440`) before
the rename, so they never appear with other permissions; storage files keep the `0640` written by `Flush`.
Existing files of the chosen kind are overwritten, including read-only default storage files. The temporary
directory is removed on every exit path.

The `.json` is renamed before the `.hash`. If writing fails before the `.json` rename, the existing files are
left unchanged. If only the `.hash` rename fails, the tool reports that the pair is inconsistent; rerun it to
regenerate both files.

## Usage

Run from `persistency/`:

```sh
bazel run --config=score-linux-x86_64 //score/kvs_tool_cpp:kvs_tool
```

The tool asks, in this order:

1. **File kind**: `1` = default storage file, `2` = storage file.
1. **Instance id**: `0`–`9` (`kMaxInstanceCount`). It must match the `instance_id` the application opens the
   storage with.
1. **Output directory**: created if missing. A relative path is resolved against the directory `bazel run`
   was started from (or the current directory when the binary is run directly).
1. Then, repeated for each key:
   - **Key**: non-empty, at most 32 bytes (`kMaxKeyLengthBytes`), printable ASCII only (as `score::kvs`
     requires), no leading/trailing whitespace, not entered before.
   - **Type**: one of the `score::kvs` file type tags `u8`, `u16`, `u32`, `u64`, `i8`, `i16`, `i32`, `i64`,
     `f32`, `f64`, `bool`, `str`, `null`, `arr`, `obj`.
   - **Value**: parsed strictly for the type:
     - Integers (`u8` ... `i64`) must be fully consumed decimal numbers within the range of the type, e.g.
       `u8` 0..255, `i8` -128..127, `u16` 0..65535, `i16` -32768..32767.
     - `f32` and `f64` must be finite decimal numbers (no leading `+` or whitespace, no hexadecimal form)
       within the range of the type. Subnormal values are accepted; values that overflow (e.g. `3.5e38` for
       `f32`) or underflow to zero (e.g. `1e-50` for `f32`, `1e-400` for `f64`) are rejected.
     - `bool` is `true`/`false`, and `str` is taken verbatim.
     - `null` has no `Value:` prompt; the key is stored as a KVS `null` value.

For `arr` and `obj` there is no `Value:` prompt; the tool asks for the contents one level deeper, indented by
two spaces per nesting level, and arrays and objects can be nested to any depth:

- `arr`: repeatedly asks for an **Element type** followed by its value; the element type `end` closes the
  array.
- `obj`: repeatedly asks for a **Member key**, its **Type** and value; the member key `end` closes the
  object. Member keys must be non-empty, have no leading/trailing whitespace and be unique within their
  object. The KVS length and character limits apply to top-level keys only, as `score::kvs` validates only
  those.

Empty arrays and objects are allowed, and `null` can also be used as an element or member type. `end` is
reserved only inside arrays and objects, and `exit` only at the top level (a member key `exit` is an ordinary
key).

Entering the top-level key `exit` writes the files and quits. Invalid input prints an error on stderr and
asks again at the same level; prompts and the final summary go to stdout. If input ends before `exit`, also
in the middle of an array or object, nothing is written and the exit code is non-zero.

`KVS_CONFIG_PATH` is ignored. `score::kvs` still falls back to `./etc/kvs_config.json` relative to the
working directory, so do not run the binary directly from a directory containing `etc/kvs_config.json`: an
entry for the chosen instance id would override the tool's temporary directory.

## Example

```text
File kind (1 = default storage file, 2 = storage file): 1
Instance id (0-9): 1
Output directory: config
Key ('exit' to save and quit): default_age
Type [u8|u16|u32|u64|i8|i16|i32|i64|f32|f64|bool|str|null|arr|obj]: i32
Value: 33
Key ('exit' to save and quit): server
Type [u8|u16|u32|u64|i8|i16|i32|i64|f32|f64|bool|str|null|arr|obj]: obj
  Member key ('end' to close object): host
  Type [u8|u16|u32|u64|i8|i16|i32|i64|f32|f64|bool|str|null|arr|obj]: str
  Value: localhost
  Member key ('end' to close object): ports
  Type [u8|u16|u32|u64|i8|i16|i32|i64|f32|f64|bool|str|null|arr|obj]: arr
    Element type [u8|u16|u32|u64|i8|i16|i32|i64|f32|f64|bool|str|null|arr|obj|end]: u32
    Value: 80
    Element type [u8|u16|u32|u64|i8|i16|i32|i64|f32|f64|bool|str|null|arr|obj|end]: u32
    Value: 443
    Element type [u8|u16|u32|u64|i8|i16|i32|i64|f32|f64|bool|str|null|arr|obj|end]: end
  Member key ('end' to close object): end
Key ('exit' to save and quit): exit
Wrote 2 key(s) to .../config/kvs_1_default.json and .../config/kvs_1_default.hash.
```

For a default storage file, ship both files in the application's `default_storage_dir`. A storage file
(choice `2`) belongs in the instance's `working_dir`, for example to preset the current data for a test or a
first start.

The `.json` is the `Flush` output as-is and has no trailing newline, so repository end-of-file checks may
flag committed files. Do not edit either `.json` afterwards: any byte change, including whitespace or a final
newline, invalidates the `.hash`. Rerun the tool instead, or exclude the files from such checks.
