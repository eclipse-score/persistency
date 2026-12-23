<!-- ----------------------------------------------------------------------------
  Copyright (c) 2026 Contributors to the Eclipse Foundation

  See the NOTICE file(s) distributed with this work for additional
  information regarding copyright ownership.

  This program and the accompanying materials are made available under the
  terms of the Apache License Version 2.0 which is available at
  https://www.apache.org/licenses/LICENSE-2.0

  SPDX-License-Identifier: Apache-2.0
----------------------------------------------------------------------------- -->

# C++-only Persistency consumer

This directory is an independent Bazel root that consumes only Persistency's public C++ KVS target. It adds no Rust rules or toolchain and does not add dependencies on Persistency's behalf. See the [examples guide](../README.md) for the corresponding Rust consumer and common setup.

The consumer uses the packaged GCC 15.3.0 toolchain.

Run the C++ smoke test from this directory:

```sh
bazel test //:kvs_smoke_test
```

Inspect the resolved module graph and the configured target dependency graph separately:

```sh
bazel mod graph
bazel mod explain rules_python
bazel mod explain rules_rust
bazel cquery 'deps(@score_persistency//score/kvs:kvs)'
```

The module graph describes modules selected for the whole root and its transitive module dependencies. It can include rules and tools that the KVS library does not use. The `cquery` result is the configured dependency closure of the KVS target; it includes selected C++ toolchain/platform targets and need not include every module in the module graph.

The graph views below include both `deps` and `implementation_deps` without distinguishing them: moving a dependency between those attributes alone does not remove it from the configured dependency graph.

The full graph visualizes the configured rule dependencies of the smoke test, including implicit toolchain and platform rules. File targets and their edges are omitted. Generate it with Bazel and Graphviz:

```sh
bazel cquery --output=graph --nograph:factored --output_file=kvs_smoke_test_deps.dot 'kind(".* rule", deps(//:kvs_smoke_test))'
dot -Tsvg kvs_smoke_test_deps.dot -o kvs_smoke_test_deps.svg
```

The C++ graph is a smaller view of C++ library and test rules, excluding implicit dependencies and `rules_cc` infrastructure. It omits file targets, toolchains, platforms, non-C++ rules and their edges, so it is not a complete build or link graph. Generate it with:

```sh
bazel cquery --noimplicit_deps --output=graph --nograph:factored --output_file=kvs_smoke_test_cpp_deps.dot 'kind("cc_(library|test) rule", deps(//:kvs_smoke_test)) except filter("rules_cc", deps(//:kvs_smoke_test))'
dot -Tsvg kvs_smoke_test_cpp_deps.dot -o kvs_smoke_test_cpp_deps.svg
```

The direct-dependency graph limits that view to the smoke test, KVS and its direct C++ dependencies. Edges among the included dependencies are also shown. Generate it with:

```sh
bazel cquery --noimplicit_deps --output=graph --nograph:factored --output_file=kvs_smoke_test_direct_deps.dot 'kind("cc_(library|test) rule", deps(//:kvs_smoke_test, 2)) except filter("rules_cc", deps(//:kvs_smoke_test, 2))'
dot -Tsvg kvs_smoke_test_direct_deps.dot -o kvs_smoke_test_direct_deps.svg
```

`MODULE.bazel.lock` records the selected module versions, and the local path override keeps this comparison tied to the checkout. Re-run the commands above after dependency changes; do not infer linked libraries from `bazel mod graph`.
