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

Persistency Maintainer Manual
=============================

Releasing Persistency
---------------------

Use the `release workflow <https://github.com/eclipse-score/persistency/blob/main/.github/workflows/release.yml>`_ on upstream ``main``. It verifies the module and creates a **draft**, not a published release. This guide covers the repository-specific steps; the release management guideline (:need:`gd_guidl__rel_management`) still applies.

1. Prepare and merge the release note
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

- Compare upstream ``main`` with the last published tag. Choose the version using semantic versioning (Surface any exception explicitly!):

  - backward-compatible fixes are patch changes
  - backward-compatible features are minor changes
  - incompatible API or behavior changes are major changes.

- Update the :doc:`release note <../release/release_note>`: target/origin tags, release date, actual changes, compatibility, upgrade instructions, verification and current known issues/vulnerabilities. Write as the intended release; do not create its tag yet.
- Validate the note against the module release note template (:need:`gd_temp__rel_mod_rel_note`, including its referenced module template) and work product (:need:`wp__module_sw_release_note`) in the Process Description version pinned by `MODULE.bazel <https://github.com/eclipse-score/persistency/blob/main/MODULE.bazel>`_. The links show ``main`` and may differ from the pinned version. Resolve gaps or document the responsible role's disposition before approval.
- Claim changed coverage or behavior supported by the diff. Check open issues and Dependabot alerts before dating those statements; mark unavailable evidence with ``TODO``.
- Open a focused PR, pass its checks, obtain project-lead approval, and merge it.

2. Create the draft (optional dry run)
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Run from any directory with ``gh`` authenticated. Confirm the approved release note is merged on ``main``, names the target tag, and the tag does not already exist.

.. code-block:: bash

   TAG=vX.Y.Z
   gh workflow run release.yml --repo eclipse-score/persistency --ref main \
     -f tag="$TAG" -f dry_run=false

Use the returned run URL/ID to monitor the run:

.. code-block:: bash

   gh run watch RUN_ID --repo eclipse-score/persistency --exit-status
   gh run view RUN_ID --repo eclipse-score/persistency --log-failed

The workflow verifies the dispatched commit before creating an annotated tag, draft release and assets. Optionally use ``dry_run=true`` to run verification without creating a tag or release. If you run both, monitor their separate run IDs; the real run repeats verification even if ``main`` changed.

3. Review and publish
~~~~~~~~~~~~~~~~~~~~~

Review the draft notes, upgrade guidance and assets (documentation/verification results, coverage, SBOM and checksums). Never publish test releases, including pre-releases: bazel registry polling includes them.

If a real run fails after creating a tag or draft, inspect that state before retrying; an existing tag fails precheck. Do not delete or move release tags automatically.

4. Verify distribution and announce
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

The release workflow packages documentation as a release asset; it does not publish the tagged website. Publishing the `release <https://github.com/eclipse-score/persistency/releases>`_ triggers `docs.yml <https://github.com/eclipse-score/persistency/blob/main/.github/workflows/docs.yml>`_ to rerun component integration tests and build documentation from the tag. After that succeeds, `docs-publish.yml <https://github.com/eclipse-score/persistency/blob/main/.github/workflows/docs-publish.yml>`_ deploys it to GitHub Pages under ``/<tag>/``. Availability is asynchronous and depends on build/deployment queues; wait for both workflows and check the release's documentation link before announcing.

.. code-block:: bash

   gh run list --repo eclipse-score/persistency --workflow docs.yml --limit 5
   gh run list --repo eclipse-score/persistency --workflow docs-publish.yml --limit 5

The registry's `Check for Module Updates <https://github.com/eclipse-score/bazel_registry/actions/workflows/check_new_releases.yml>`_ workflow polls for changes. It normally commits the update directly.

Check:

.. code-block:: bash

   gh run list --repo eclipse-score/bazel_registry \
     --workflow "Check for Module Updates" --limit 5
   gh api "repos/eclipse-score/bazel_registry/contents/modules/score_persistency/${TAG#v}"

If polling misses the release or a prompt update is needed, dispatch the workflow by its ID from ``gh workflow list --repo eclipse-score/bazel_registry``, with ``--ref main -f module=score_persistency``; monitor the returned run. A subsequent **push** run is the registry commit's follow-up, not another module release.

After verifying availability, prepare a short Slack announcement: release link, key features, implementation-specific upgrade warning, documentation link and thanks.
