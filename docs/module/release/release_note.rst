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
| **Release Tag:** v1.1.0
| **Origin Release Tag:** v1.0.0
| **Release Date:** 2026-12-15

Overview
^^^^^^^^

Compared with v1.0.0, this release adds explicit snapshot-slot management and support for reading default values from a separate directory. The persisted KVS data format is unchanged.

Disclaimer
----------

This release note does not "release for production", as it does not come with a safety argumentation and a performed safety assessment. The work products compiled in the safety package are created with care according to a process satisfying standards, but the project, being a non-profit and open source organization, can not take over any liability for its content.

Changes to the Module
^^^^^^^^^^^^^^^^^^^^^

For the complete changelog and comparison, see the `v1.1.0 release page <https://github.com/eclipse-score/persistency/releases/tag/v1.1.0>`_.

New Features
------------

- **Snapshot-slot management:** Added ``SnapshotExist``, ``SnapshotCreate`` and ``SnapshotDelete`` APIs. See `kvs.h <https://github.com/eclipse-score/persistency/blob/v1.1.0/score/kvs/kvs.h>`_.
- **Separate defaults directory:** ``KvsBuilder::DefaultStorageDir`` selects where the read-only default values file is read from. See `kvs_builder.h <https://github.com/eclipse-score/persistency/blob/v1.1.0/score/kvs/kvs_builder.h>`_.

Improvements
------------

- **Snapshot slots:** Snapshot operations now use explicit one-based slots, support gaps between occupied slots, and account for snapshot storage when checking the configured quota.
- **Developer checks:** Added an opt-in C++ direct/unused dependency check (DWYU); it is not enforced in CI. See the `development support documentation <https://github.com/eclipse-score/persistency/blob/v1.1.0/README.md#development-support>`_.
- **Verification:** Expanded C++ unit tests for snapshot and default-directory behavior, and updated component-integration tests for snapshot behavior in both C++ and Rust.

Breaking Changes
----------------

- **Snapshot handling:** ``Flush()`` no longer automatically rotates the current storage into a snapshot. Create snapshots explicitly with ``SnapshotCreate``. Snapshot IDs now identify one-based slots, and ``SnapshotRestore`` updates in-memory values only; call ``Flush()`` to persist the restored values.

Other changes by Label
----------------------

- **Build and CI:** Moved Linux jobs to the shared Bazel workflow and refreshed build dependencies.

Compatibility
^^^^^^^^^^^^^

- **C++ API:** New snapshot and defaults-directory APIs are additive; no public C++ API signatures were removed.
- **Snapshots:** Use one-based slot indices in the range ``1..SnapshotMaxCount()``. A slot must contain both its KVS and hash files to be considered occupied. ``SnapshotRestore`` changes in-memory values only; call ``Flush()`` to write them to current storage.
- **Defaults:** ``DefaultStorageDir`` is read-only and defaults to the working directory when unset or empty.
- **Storage:** The persisted KVS data format is unchanged; no data migration is required.
- **Dependencies:** See ``MODULE.bazel`` at v1.1.0 and the SBOM (``//:sbom_*``).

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

- No open Dependabot alerts as of 2026-12-15; this is not a security assessment.

Upgrade Instructions
^^^^^^^^^^^^^^^^^^^^

1. Back up stores, defaults and snapshots before upgrading.
2. Replace any reliance on automatic snapshot rotation during ``Flush()`` with explicit calls to ``SnapshotCreate``. Use one-based slot indices and ensure the selected slot exists before loading or restoring it.
3. Call ``Flush()`` after ``SnapshotRestore`` when the restored values must be persisted.
4. Configure ``DefaultStorageDir`` if default values are stored outside the working directory; unset or empty values continue to use the working directory.
5. No persisted-data migration is required. Continue to flush before unregistering (:need:`aou_req__kvs__flush_before_unregister`); otherwise pending changes are lost.
6. Configure QNX package authentication when building for QNX: `QNX SDK access <https://github.com/eclipse-score/persistency/blob/v1.1.0/README.md#qnx-sdk-access>`_.

For any questions or support, please contact the *Project lead* or raise an issue/discussion.

.. _eclipse-score/persistency#204: https://github.com/eclipse-score/persistency/issues/204
.. _eclipse-score/persistency#494: https://github.com/eclipse-score/persistency/issues/494
.. _eclipse-score/persistency#515: https://github.com/eclipse-score/persistency/issues/515
