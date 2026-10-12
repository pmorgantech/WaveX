# Branch integration plan — 2026-10-11

Preserved references and remaining integration work.

## Current state and prerequisites

The conflict-free staged `feature/voice-preset` merge was aborted at the user's
request: fix HIL first. No feature merge, hardware rebase or push occurred.
Green full HIL remains required before integration.
Physical, recovery, capacity and release gates remain open.

Before this document, `develop` was `228b7aad`; the Core and RT
branches remain `ae21bf76` and `ae396957`. The feature branch now includes
screenshot fix `6df164d5` and storage diagnostics `db57262c`.
Selected console/ROM HIL passes, but both storage probes still fail at rename
with `FR_NO_FILE (4)`. The last full run remains 142 passed, 24 failed,
3 skipped, 1 deselected in 28:22. Read-only card inspection remains open.

## Preserved backup references

| Backup branch | Exact commit |
|---|---|
| `backup/develop-pre-merge-20261011` | `228b7aad75b65bef5a89b91aa5c92239979cc521` |
| `backup/voice-preset-pre-merge-20261011` | `dec08e2f044ff3e5b8ad266e3ac05cffbdae853a` |
| `backup/esp32-p4-core-pre-rebase-20261011` | `ae21bf766b5757c75be4a6b99af917b4513c3931` |
| `backup/rt1176-backend-pre-rebase-20261011` | `ae396957906cc0bcf97adda33a4c71a2db204f05` |

Preserve all four existing backups as immutable pre-integration references.

## Remaining integration plan

1. Obtain green full HIL; retain unrun physical gates.
2. Merge `feature/voice-preset` into `develop` with `--no-ff`, preserving its
   original history and cited hashes. Rebase the hardware branches **onto the
   merged `develop`**, never `develop` onto the hardware branches.
3. Retain the Core carrier profile from `ae21bf76`. Move the unique behavior
   from `90528925` and `b60bff7c` out of the RT branch by reimplementing it in
   `firmware/esp32/main/panel/`: PCA9956B support, missing TCA8418
   recovery/diagnostics and Core board checks. Do not restore a
   second panel task or a TCA8418 controller in the UI component.
4. Re-port only the twelve RT commits, one at a time in this order:
   `96aaf737 73d43c36 bc491f37 5bda7532 73700117 2bdbab5c c78512cc 9f1bfa0b
   47641809 625ac7c4 f35e638f ae396957`. The last is changelog cleanup. Adapt
   boundaries to current Voice/Preset code. Retain the SoMLabs VisionSOM-RT1176
   plus VisionCB-RT1176-STD target and reconcile migration/bring-up documentation.
5. Verify both MCU builds and shared, Daisy and ESP32 host tests in the
   devcontainer. Check both WIFI6/CORE profiles on the Core branch, and run
   `firmware/rt1176/check_build.sh` plus `check_engine_boundary.py` on the RT
   branch. Run explicit post-rebase pre-commit checks; rebases skip commit hooks.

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
[backend migration](rt1170-migration.md). Detailed HIL evidence remains on
`feature/voice-preset` until its separately gated integration.
