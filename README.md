# S-CORE Persistency

## License

```text
Copyright (c) 2025 Contributors to the Eclipse Foundation

See the NOTICE file(s) distributed with this work for additional
information regarding copyright ownership.

This program and the accompanying materials are made available under the
terms of the Apache License Version 2.0 which is available at
https://www.apache.org/licenses/LICENSE-2.0

SPDX-License-Identifier: Apache-2.0
```

## Setup

> [!NOTE]
> This repository offers a [DevContainer](https://containers.dev/).
> For setting this up and enabling code completion read [eclipse-score/devcontainer/README.md#inside-the-container](https://github.com/eclipse-score/devcontainer/blob/main/README.md#inside-the-container).

If you chose not to use the devcontainer you have to setup the following dependencies yourself.

### System dependencies

```bash
sudo apt-get update
sudo apt-get install -y curl build-essential protobuf-compiler libclang-dev
```

### Rust installation

[Install Rust using rustup](https://www.rust-lang.org/tools/install)

```bash
curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh -s -- -y
```

### Bazel installation

[Install Bazel using Bazelisk](https://bazel.build/install/bazelisk)

```bash
curl --proto '=https' -sSfOL https://github.com/bazelbuild/bazelisk/releases/download/v1.26.0/bazelisk-amd64.deb
dpkg -i bazelisk-amd64.deb
rm bazelisk-amd64.deb
```

Correct Bazel version will be installed on first run, based on `bazelversion` file.

## Build

List all targets:

```bash
bazel query //...
```

Build selected target:

```bash
bazel build --config=score-linux-x86_64 -- <TARGET_NAME>
```

Build all targets:

```bash
bazel build --config=score-linux-x86_64 -- //...
```

> Building without an explicit `--config` (e.g. `score-linux-x86_64`, `score-qnx-x86_64`, `score-qnx-aarch64`) is not supported.
> The config `score-linux-aarch64` is supported too.
> Its tests need `qemu-user`.
> The QNX configs need GitHub package download access and a QNX license; see [QNX SDK access](#qnx-sdk-access).
> Run the QNX unit tests with `run-under-qnx-x86_64` or `run-under-qnx-aarch64`.
> These configs run the tests in a QEMU VM and need `qemu-system-x86_64` or `qemu-system-aarch64`.
> The x86_64 VM uses KVM when it is available.

### QNX SDK access

Default SDP packages from version 8.0.5 onward additionally require a GitHub token for downloads; see [QNX package authentication](https://github.com/eclipse-score/bazel_cpp_toolchains/blob/v1.1.0/docs/consumers/qnx_authentication.md#private-github-release-assets) for access and token setup. A valid QNX license is still required.

## C++ API stability

See the [checker documentation](https://github.com/eclipse-score/tooling/tree/main/api_surface) for usage and baseline updates. Persistency's target is `//tools/api_surface:check`; use `--config=score-linux-x86_64`.

## Run

List all runnable targets:

```bash
bazel query 'kind(".*_binary rule", //...)'
```

Run selected target:

```bash
bazel run --config=score-linux-x86_64 <TARGET_NAME>
```

### Run CLI tool

```bash
bazel run --config=score-linux-x86_64 //score/kvs/rust_kvs_tool:kvs_tool -- --help
```

```text
---------------------------------------
KVS Tool - Command Line Interface
---------------------------------------

Version 0.1.0

---------------------------------------

Options:
-h, --help          Show this help message and exit
-o, --operation     Specify the operation to perform (setkey, getkey, removekey,
                    listkeys, reset, snapshotcount, snapshotmaxcount, snapshotrestore,
                    getkvsfilename, gethashfilename, createtestdata)
-k, --key           Specify the key to operate on (for key operations)
-p, --payload       Specify the value to write (for set operations)
-s, --snapshotid    Specify the snapshot ID for Snapshot operations
-d, --directory     Specify the directory of the Key-Files (default is current directory)

---------------------------------------

Usage Examples:

Read a Key and show value:
    kvs_tool -o getkey -k MyKey

Write a Key and use the <payload> as the data source:
    (automatically detects following types: Number, Boolean, String, Null, Object, Array)
    kvs_tool -o setkey  -k MyKey -p 'Hello World'
    kvs_tool -o setkey  -k MyKey -p 'true'
    kvs_tool -o setkey  -k MyKey -p 15
    kvs_tool -o setkey  -k MyKey -p '[456,false,"Second"]'
    kvs_tool -o setkey  -k MyKey -p '{"sub-number":789,"sub-array":[1246,false,"Fourth"]}'

Delete a key:
    kvs_tool -o removekey -k MyKey

List Keys:
    kvs_tool -o listkeys

Reset KVS:
    kvs_tool -o reset

Snapshot Count:
    kvs_tool -o snapshotcount

Snapshot Restore:
    kvs_tool -o snapshotrestore -s 1

Get KVS Filename:
    kvs_tool -o getkvsfilename -s 1

Get Hash Filename:
    kvs_tool -o gethashfilename -s 1

---------------------------------------

Create Test Data:
    kvs_tool -o createtestdata (Creates Data provided by the example code in the KVS API)

---------------------------------------
```

## Test

List all test targets:

```bash
bazel query 'tests(//...)'
```

Run selected test target:

```bash
bazel test --config=score-linux-x86_64 <TARGET_NAME>
```

Run all tests:

```bash
bazel test --config=score-linux-x86_64 //...
```

Run Component Integration Tests (grouped into single Test Suite):

```bash
bazel test --config=score-linux-x86_64 //:cit_tests
bazel test --config=score-qnx-x86_64 //:cit_tests
```

Component Integration Tests run with [ITF](https://github.com/eclipse-score/itf) on a target system:
a Docker container on Linux, a QEMU VM on QNX.
They need a Docker daemon (Linux) or `qemu-system-x86_64` (QNX, KVM makes them much faster).
The devcontainer has no Docker, skip them there with `--test_tag_filters=-integration-test`.

## Lint

Run clang-tidy, Clippy and Ruff, as CI does in `.github/workflows/lint.yml`:

```bash
bazel build --config=lint //...
```

## Development support

[Depend on what you use (DWYU)](https://github.com/martis42/depend_on_what_you_use) checks C++ targets for missing direct and unused dependencies. It is optional and is not run in CI:

```bash
bazel build --config=score-linux-x86_64 --config=dwyu --keep_going //score/kvs/...
```
