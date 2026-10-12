# Branch integration plan — 2026-10-11

Preserved references and remaining integration work.

## Contents

- [Current state and prerequisites](#current-state-and-prerequisites)
- [Preserved backup references](#preserved-backup-references)
- [Remaining integration plan](#remaining-integration-plan)
- [Read-only inspection](#read-only-inspection)
- [Related](#related)

## Current state and prerequisites

The first conflict-free staged `feature/voice-preset` merge was aborted at the
user's request to fix HIL first. Later on **2026-10-11**, the user explicitly
authorized skipping storage for now and proceeding with local merges and
rebases. The storage/full-HIL gate is deferred for **local integration only**;
the bug and green full-suite run remain work to complete. Physical, recovery,
capacity and release acceptance remain open. No push is authorized.

This change intends to merge `feature/voice-preset` at `db57262c` into
`develop` at `59c6f73d` with `--no-ff`. The Core and RT branches remain
`ae21bf76` and `ae396957`; neither has been rebased yet. The feature branch
contains screenshot fix `6df164d5` and storage diagnostics `db57262c`.
Selected console/ROM HIL passes, but both storage probes still fail at rename
with `FR_NO_FILE (4)`. The last full run was 142 passed, 24 failed,
3 skipped, 1 deselected in 28:22: 23 storage failures and one screenshot
failure, whose selected retest subsequently passed. Read-only card inspection
and a green full-suite rerun remain open.

## Preserved backup references

| Backup branch | Exact commit |
|---|---|
| `backup/develop-pre-merge-20261011` | `228b7aad75b65bef5a89b91aa5c92239979cc521` |
| `backup/voice-preset-pre-merge-20261011` | `dec08e2f044ff3e5b8ad266e3ac05cffbdae853a` |
| `backup/esp32-p4-core-pre-rebase-20261011` | `ae21bf766b5757c75be4a6b99af917b4513c3931` |
| `backup/rt1176-backend-pre-rebase-20261011` | `ae396957906cc0bcf97adda33a4c71a2db204f05` |
| `backup/develop-pre-integration-20261011` | `59c6f73da4fdcf0a7458dece17f3556e4d6bbb26` |
| `backup/voice-preset-pre-integration-20261011` | `db57262ccd963bae38ef7c150f401978e9511ff5` |

Preserve the original four backups and the two supplemental pre-integration
backups above as immutable references.

## Remaining integration plan

1. Complete the intended `feature/voice-preset` merge into `develop` with
   `--no-ff`, preserving its original history and cited hashes. Rebase the
   hardware branches **onto the
   merged `develop`**, never `develop` onto the hardware branches.
2. Retain the Core carrier profile from `ae21bf76`. Move the unique behavior
   from `90528925` and `b60bff7c` out of the RT branch by reimplementing it in
   `firmware/esp32/main/panel/`: PCA9956B support, missing TCA8418
   recovery/diagnostics and Core board checks. Do not restore a
   second panel task or a TCA8418 controller in the UI component.
3. Re-port only the twelve RT commits, one at a time in this order:
   `96aaf737 73d43c36 bc491f37 5bda7532 73700117 2bdbab5c c78512cc 9f1bfa0b
   47641809 625ac7c4 f35e638f ae396957`. The last is changelog cleanup. Adapt
   boundaries to current Voice/Preset code. Retain the SoMLabs VisionSOM-RT1176
   plus VisionCB-RT1176-STD target and reconcile migration/bring-up documentation.
4. Verify both MCU builds and shared, Daisy and ESP32 host tests in the
   devcontainer. Check both WIFI6/CORE profiles on the Core branch, and run
   `firmware/rt1176/check_build.sh` plus `check_engine_boundary.py` on the RT
   branch. Run explicit post-rebase pre-commit checks; rebases skip commit hooks.
5. Resume storage diagnosis, restore green full HIL and complete the open
   physical gates; local integration does not satisfy those checks.

No push is authorized. Ask before any push, including the eventual Core force-push.

## Read-only inspection

```bash
git for-each-ref --format='%(refname:short) %(objectname)' 'refs/heads/backup/*20261011'
git log --graph --decorate --oneline develop feature/voice-preset feat/esp32-p4-core feat/rt1176-backend
git rev-list --left-right --count develop...feat/esp32-p4-core
git rev-list --left-right --count develop...feat/rt1176-backend
```

## Related

See [roadmap](roadmap.md), [hardware validation](hardware-validation.md) and
[backend migration](rt1170-migration.md). HV-001 and HV-021 preserve the failed
storage runs, screenshot retests and tested image identities.
