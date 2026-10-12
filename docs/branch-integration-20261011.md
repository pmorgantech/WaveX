# Branch integration record — 2026-10-11

This record preserves the branch checkpoints, completed local integration and
remaining work at the checkpoint before the RT re-port. Named backups are immutable snapshots; the read-only commands
below show the live branch tips and commit lists.

## Contents

- [Integration decision and completed work](#integration-decision-and-completed-work)
- [Validation and open storage failures](#validation-and-open-storage-failures)
- [Preserved backup references](#preserved-backup-references)
- [Remaining integration plan](#remaining-integration-plan)
- [Read-only inspection](#read-only-inspection)
- [Related](#related)

## Integration decision and completed work

The first conflict-free staged `feature/voice-preset` merge was aborted at the
user's request to fix HIL first. Later on **2026-10-11**, the user explicitly
authorized skipping storage for now and proceeding with local merges and
rebases. The storage/full-HIL gate is deferred for **local integration only**;
physical, recovery, capacity and release acceptance remain open. No push is
authorized.

`feature/voice-preset` at `db57262c` was merged into `develop` at `59c6f73d`
with the non-fast-forward merge `980cc239`. Its feature history and cited
hashes are preserved, including screenshot fix `6df164d5` and storage
diagnostics `db57262c`.

On `feat/esp32-p4-core`, the carrier profile `ae21bf76` was rebased onto that
merge as `8baecb54`. Commit `9a73bc36` reconciles the planning intent of
`90528925`. The remaining `b60bff7c` behavior is reimplemented in the current
panel architecture: PCA9956B support uses the existing panel task and logical
LED map; the existing keypad driver gains invalid-data recovery, retained
releases and coherent diagnostics. The old parallel task/controller design is
not restored. Core current calibration and physical acceptance remain open.

At this checkpoint the RT branch remains at its original `ae396957` checkpoint; its twelve RT
ports have not started. The two original Core commits are being moved out of
that history by the Core reimplementation above, not retained in the future RT
commit sequence. Rebase hardware branches **onto updated `develop`**, never
`develop` onto a hardware branch.

Develop fix `3f46f681` tracks the required
`firmware/shared/cmake/rom_waveforms.cmake` helper with a narrow ignore
exception. Existing firmware/host CMake files include it, but the global
`*.cmake` ignore rule left it absent from Git. Tracking the existing helper
makes this required input available to clean checkouts without changing
firmware behavior. Both MCU builds and all three host suites pass. Hardware
branches inherit this common build-input fix before their final validation.

## Validation and open storage failures

Explicit pre-commit checks on merged baseline `980cc239` passed both MCU builds
and all three host test suites. At the Core-port validation checkpoint,
**32 targeted tests, WIFI6 and CORE ESP32 builds, the Daisy build, and all
three host suites passed**. The required explicit post-rebase range check
remains open. These results do not establish Core boot, current calibration,
panel timing or audio acceptance on that carrier.

Selected console/ROM HIL and repeated screenshot captures pass, but both
storage probes still fail at rename with `FR_NO_FILE (4)`. The last full run
was **142 passed, 24 failed, 3 skipped, 1 deselected in 28:22**: 23 storage
failures and one screenshot failure, whose selected retest subsequently
passed. There has been no green full-suite rerun since those fixes, so 23 is
the unresolved storage failure count from that run, not a newly measured
full-suite result. Read-only card inspection and persistence recovery remain
open.

## Preserved backup references

These references record different points in the session: the original four
backups precede integration, while the supplemental develop/Voice backups
include the later branch note and HIL fixes. Preserve all of them unchanged.

| Backup branch | Exact commit |
|---|---|
| `backup/develop-pre-merge-20261011` | `228b7aad75b65bef5a89b91aa5c92239979cc521` |
| `backup/voice-preset-pre-merge-20261011` | `dec08e2f044ff3e5b8ad266e3ac05cffbdae853a` |
| `backup/esp32-p4-core-pre-rebase-20261011` | `ae21bf766b5757c75be4a6b99af917b4513c3931` |
| `backup/rt1176-backend-pre-rebase-20261011` | `ae396957906cc0bcf97adda33a4c71a2db204f05` |
| `backup/develop-pre-integration-20261011` | `59c6f73da4fdcf0a7458dece17f3556e4d6bbb26` |
| `backup/voice-preset-pre-integration-20261011` | `db57262ccd963bae38ef7c150f401978e9511ff5` |
| `backup/esp32-p4-core-post-port-20261011` | `7174ee47b5d9eab1e5fb22df1fb9e29f5cf6fe74` |

The additional Core checkpoint preserves the validated panel port and its
initial rebased history before updating its final develop base. It supplements
the original Core backup and keeps the intermediate cited hashes reachable.

## Remaining integration plan

1. Update the Core branch onto this develop base and complete its explicit
   post-rebase range check. The validated post-port backup and common build
   fix are recorded above. Keep WIFI6 as the bench profile; Core hardware
   remains unverified.
2. Re-port only the twelve RT commits onto updated develop, one at a time:
   `96aaf737 73d43c36 bc491f37 5bda7532 73700117 2bdbab5c c78512cc 9f1bfa0b
   47641809 625ac7c4 f35e638f ae396957`. The last is changelog cleanup. Adapt
   boundaries to current Voice/Preset code. Retain the SoMLabs VisionSOM-RT1176
   plus VisionCB-RT1176-STD target and reconcile migration/bring-up documentation.
3. Verify both MCU builds and shared, Daisy and ESP32 host tests in the
   devcontainer. Check both WIFI6/CORE profiles on the Core branch, and run
   `firmware/rt1176/check_build.sh` plus `check_engine_boundary.py` on the RT
   branch. Run explicit post-rebase pre-commit checks; rebases skip commit hooks.
4. Resume storage diagnosis, restore green full HIL and complete the open
   physical gates; local integration does not satisfy those checks.

No push is authorized. Ask before any push, including the eventual Core force-push.

## Read-only inspection

The record above is a checkpoint. Use these commands for current references
and each hardware branch's commits beyond its current develop base:

```bash
git for-each-ref --format='%(refname:short) %(objectname)' 'refs/heads/backup/*20261011'
git log --graph --decorate --oneline develop feature/voice-preset feat/esp32-p4-core feat/rt1176-backend
git log --reverse --format='%h %s' develop..feat/esp32-p4-core
git log --reverse --format='%h %s' develop..feat/rt1176-backend
git show feat/esp32-p4-core:docs/features/esp32-p4-core.md
git rev-list --left-right --count develop...feat/esp32-p4-core
git rev-list --left-right --count develop...feat/rt1176-backend
```

## Related

See [roadmap](roadmap.md), [hardware validation](hardware-validation.md) and
[backend migration](rt1170-migration.md). Core carrier notes live at
`docs/features/esp32-p4-core.md` on `feat/esp32-p4-core`; the `git show` command
above reads that branch-owned document without checking it out. HV-001 and
HV-021 preserve the failed storage runs, screenshot retests and tested image
identities.
