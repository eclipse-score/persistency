..
   # *******************************************************************************
   # Copyright (c) 2026 Contributors to the Eclipse Foundation
   #
   # See the NOTICE file(s) distributed with this work for additional
   # information regarding copyright ownership.
   #
   # This program and the accompanying materials are made available under the
   # terms of the Apache License Version 2.0 which is available at
   # https://www.apache.org/licenses/LICENSE-2.0
   #
   # SPDX-License-Identifier: Apache-2.0
   # *******************************************************************************

Persistency Release Note
========================

.. note:: Document header

.. document:: Persistency Release Note
   :id: doc__persistency_release_note
   :status: valid
   :version: 1
   :safety: ASIL_B
   :security: YES
   :realizes: wp__module_sw_release_note[version==1]
   :tags: persistency


| **Module Name:** Persistency
| **Release Tag:** v1.0.0
| **Origin Release Tag:** v0.6.0
| **Release Date:** 2026-12-04

Overview
^^^^^^^^

Compared with v0.6.0, this major release adds deployment-time configuration by file and removes deprecated C++, Rust and Bazel compatibility APIs. The persisted KVS data format is unchanged.

Disclaimer
----------

This release note does not "release for production", as it does not come with a safety argumentation and a performed safety assessment. The work products compiled in the safety package are created with care according to a process satisfying standards, but the project, being a non-profit and open source organization, can not take over any liability for its content.

Changes to the Module
^^^^^^^^^^^^^^^^^^^^^

For the complete changelog and comparison, see the `v1.0.0 release page <https://github.com/eclipse-score/persistency/releases/tag/v1.0.0>`_.

New Features
------------

- **Deployment configuration:** See the C++ API documentation for ``KvsBuilder`` in `kvs_builder.h <https://github.com/eclipse-score/persistency/blob/v1.0.0/score/kvs/kvs_builder.h>`_.

Improvements
------------

- **API stability:** added a non-blocking C++ API surface check for Linux x86-64.
- **Rust logging:** removed the forced dependency on QM-only logging from the Rust JSON backend.
- **Verification:** expanded C++ and Rust integration coverage for configuration constraints, permissions, storage files, snapshots and storage-tool operations.

Breaking Changes
----------------

- **C++ API:** removed deprecated snake_case forwarders, unprefixed enum values, legacy constants and open-option types, the ``score::mw::per::kvs`` namespace alias, and deprecated ``.hpp`` forwarding headers.
- **Rust API:** removed ``KVS_MAX_KEY_LENGTH_BYTES`` and its prelude re-export.
- **Bazel interface:** removed deprecated ``kvs_cpp`` aliases, test-scenario alias packages, the ``//score/kvs/tests/test_cases:cit`` target and the ``per-*`` build configurations.

Other changes by Label
----------------------

- **Verification:** added CIT coverage for constraint configuration, including the changes in `eclipse-score/persistency#811 <https://github.com/eclipse-score/persistency/pull/811>`_.
- **Build and CI:** aligned CI with shared Bazel workflows, enabled repository-scoped strict C++ warnings and refreshed build dependencies.

Compatibility
^^^^^^^^^^^^^

- **C++ and Rust:** source code using the removed deprecated APIs, constants, enum values or forwarding headers must be migrated to the supported public API.
- **Bazel:** update consumers of the removed aliases and ``per-*`` configurations to the current targets and ``score-*`` configuration names. The integration test suite is available as ``//:cit_tests``.
- **Configuration:** a discovered configuration-file entry overrides the corresponding builder option. An invalid or unreadable configured file causes ``Build()`` to fail.
- **Storage:** the persisted data format is unchanged from v0.6.0; this release does not require a data migration.
- **Dependencies:** see ``MODULE.bazel`` at v1.0.0 and the SBOM (``//:sbom_*``).

Performed Verification
^^^^^^^^^^^^^^^^^^^^^^

Verification is documented in :need:`mod_vrep__persistency__report`. QNX boundary-test exclusions remain as noted below.

Known Issues
------------

- **Non-atomic data/hash writes** (`eclipse-score/persistency#515`_): interrupted writes can cause checksum mismatches (:need:`comp_req__kvs__atomic_store`, :need:`comp_req__kvs__pers_data_csum_vrfy`).
- **Rust 64-bit integers** (`eclipse-score/persistency#204`_): JSON can round integers outside the exact IEEE 754 double range.
- **Multi-process access** (`eclipse-score/persistency#494`_): users must ensure exclusive access (:need:`comp_req__kvs__single_process_access`).
- **QNX double parsing** (`eclipse-score/baselibs#894 <https://github.com/eclipse-score/baselibs/issues/894>`_): boundary values can fail to parse or lose precision. Affected checks remain excluded on QNX, not Linux; the SDP update is not a confirmed fix.
- **Signed zero:** C++/Rust behavior differs; see :need:`doc__persistency_user_manual`.

Known Vulnerabilities
---------------------

- No open Dependabot alerts as of 2026-12-04; this is not a security assessment.

Upgrade Instructions
^^^^^^^^^^^^^^^^^^^^

1. Back up stores, defaults and snapshots before upgrading.
2. Migrate source references to removed deprecated C++/Rust APIs, enum values, constants and forwarding headers.
3. Replace removed Bazel aliases and ``per-*`` configurations with current targets and ``score-*`` configuration names.
4. Review ``KVS_CONFIG_PATH`` and the ``etc/kvs_config.json`` fallback relative to the application's working directory. Check each file entry's instance ID and the effective options, since file values override builder options.
5. No persisted-data migration is required. Continue to flush before unregistering (:need:`aou_req__kvs__flush_before_unregister`); otherwise pending changes are lost.
6. Configure QNX package authentication when building for QNX: `QNX SDK access <https://github.com/eclipse-score/persistency/blob/main/README.md#qnx-sdk-access>`_.

For any questions or support, please contact the *Project lead* or raise an issue/discussion.

.. _eclipse-score/persistency#204: https://github.com/eclipse-score/persistency/issues/204
.. _eclipse-score/persistency#494: https://github.com/eclipse-score/persistency/issues/494
.. _eclipse-score/persistency#515: https://github.com/eclipse-score/persistency/issues/515
