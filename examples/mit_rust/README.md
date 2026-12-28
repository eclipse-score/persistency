<!-- ----------------------------------------------------------------------------
  Copyright (c) 2026 Contributors to the Eclipse Foundation

  See the NOTICE file(s) distributed with this work for additional
  information regarding copyright ownership.

  This program and the accompanying materials are made available under the
  terms of the Apache License Version 2.0 which is available at
  https://www.apache.org/licenses/LICENSE-2.0

  SPDX-License-Identifier: Apache-2.0
----------------------------------------------------------------------------- -->

# Rust-only Persistency consumer

This independent Bazel root consumes Persistency's public Rust KVS library without declaring the C++ KVS target or `score_crates`. It selects the Ferrocene Rust toolchain and the packaged GCC 12.2.0 toolchain for Linux x86_64. Rust-only refers to the API consumed, not the absence of C/C++ tooling. See the [examples guide](../README.md) for common setup and the C++ consumer.

The Rust compile and link actions use the packaged toolchains, but the complete build is not yet host-toolchain independent: `rules_rust` bootstraps `cargo-bazel` during repository setup outside those Bazel actions, and its linker used the host GCC in the tested environment.

```sh
bazel test //:kvs_rust_smoke_test
bazel run //:kvs_rust_example
bazel mod graph
bazel mod explain rules_cc
bazel mod explain rules_python
bazel cquery 'deps(@score_persistency//score/kvs/rust_kvs:rust_kvs)'
```

The module graph describes all resolved modules, not the libraries linked into the example. The configured target graph includes build tools and platform dependencies as well as product dependencies. On the 2026-12-10 baseline, the Rust KVS target directly depends on Baselibs' Rust logging library and the `adler32` and `tinyjson` aliases from `score_crates`; the selected versions are recorded in [MODULE.bazel.lock](MODULE.bazel.lock).

The following commands generate full rule, Rust-rule and alias, and direct-dependency graphs of this root's configured smoke-test dependencies. Filtered views omit non-Rust rules, file targets and their edges; they may contain disconnected nodes and are not complete build or link graphs. The direct view stops one level after Rust KVS, with three edges from the smoke test because it uses the example binary as its crate.

Generate the DOT and SVG graphs with Bazel and Graphviz:

```sh
bazel cquery --output=graph --nograph:factored --output_file=kvs_rust_smoke_test_deps.dot 'kind(".* rule", deps(//:kvs_rust_smoke_test))'
sfdp -Tsvg kvs_rust_smoke_test_deps.dot -o kvs_rust_smoke_test_deps.svg
bazel cquery --noimplicit_deps --output=graph --nograph:factored --output_file=kvs_rust_smoke_test_rust_deps.dot 'kind("rust_.* rule|alias rule", deps(//:kvs_rust_smoke_test))'
dot -Tsvg kvs_rust_smoke_test_rust_deps.dot -o kvs_rust_smoke_test_rust_deps.svg
bazel cquery --noimplicit_deps --output=graph --nograph:factored --output_file=kvs_rust_smoke_test_direct_deps.dot 'kind("rust_.* rule|alias rule", deps(//:kvs_rust_smoke_test, 3))'
dot -Tsvg kvs_rust_smoke_test_direct_deps.dot -o kvs_rust_smoke_test_direct_deps.svg
```
