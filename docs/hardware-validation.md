# Hardware validation checklist

Use this human validation backlog for periodic bench sessions: it records implemented behavior
that still needs physical validation, how to check it, and the result. The
[roadmap](roadmap.md) continues to own implementation order and phase acceptance;
this document owns the runnable checks and their validation status.

## Contents

- [Using and maintaining the checklist](#using-and-maintaining-the-checklist)
- [Prerequisites](#prerequisites)
- [Queue](#queue)
- [HV-001 — SD card formatting](#hv-001--sd-card-formatting)
- [HV-002 — Save free-space checks](#hv-002--save-free-space-checks)
- [HV-003 — Instrument save and recall admission](#hv-003--instrument-save-and-recall-admission)
- [HV-004 — Stereo and Mono physical checks](#hv-004--stereo-and-mono-physical-checks)
- [HV-005 — Phase 2 timing and soak gate](#hv-005--phase-2-timing-and-soak-gate)
- [HV-006 — Mixer controls and master](#hv-006--mixer-controls-and-master)
- [HV-007 — Project save, load and recovery](#hv-007--project-save-load-and-recovery)
- [HV-008 — Project Pattern management](#hv-008--project-pattern-management)
- [HV-009 — Song arrangement and playback](#hv-009--song-arrangement-and-playback)
- [HV-010 — Waveform playback head](#hv-010--waveform-playback-head)
- [HV-011 — Keypad interrupt and recovery](#hv-011--keypad-interrupt-and-recovery)
- [HV-012 — Panel LED output](#hv-012--panel-led-output)
- [HV-013 — MCP3208 and endless pots](#hv-013--mcp3208-and-endless-pots)
- [HV-014 — MIDI ports and clock serialization](#hv-014--midi-ports-and-clock-serialization)
- [HV-015 — LFO range and musical rate controls](#hv-015--lfo-range-and-musical-rate-controls)
- [HV-016 — Bank SD transactions](#hv-016--bank-sd-transactions)
- [HV-017 — Sample Edit selection](#hv-017--sample-edit-selection)
- [HV-018 — 8-inch display bring-up](#hv-018--8-inch-display-bring-up)
- [HV-019 — Note-group allocation policy](#hv-019--note-group-allocation-policy)
- [HV-020 — Complete kit and pad-pattern workflow](#hv-020--complete-kit-and-pad-pattern-workflow)
- [HV-021 — USB console and Daisy RTT](#hv-021--usb-console-and-daisy-rtt)
- [HV-022 — Peer restart and browse delivery](#hv-022--peer-restart-and-browse-delivery)
- [HV-023 — Stream read recovery cursor](#hv-023--stream-read-recovery-cursor)
- [HV-024 — Melodic sequencing](#hv-024--melodic-sequencing)
- [HV-025 — Standalone sample saves](#hv-025--standalone-sample-saves)
- [HV-026 — Stereo snap, seams and crossfade](#hv-026--stereo-snap-seams-and-crossfade)
- [HV-027 — Sample playback channel selection](#hv-027--sample-playback-channel-selection)
- [HV-028 — MIDI expression](#hv-028--midi-expression)
- [HV-029 — Expanded modulation and live locks](#hv-029--expanded-modulation-and-live-locks)
- [HV-030 — Codec and internal-mix recording](#hv-030--codec-and-internal-mix-recording)
- [HV-031 — Arpeggiator](#hv-031--arpeggiator)
- [HV-032 — Global LFO, held locks and diagnostics](#hv-032--global-lfo-held-locks-and-diagnostics)
- [HV-033 — Instrument tags and filtering](#hv-033--instrument-tags-and-filtering)
- [HV-037 — Project-wide MIDI Bank Select](#hv-037--project-wide-midi-bank-select)
- [HV-039 — Trim-rendered sample](#hv-039--trim-rendered-sample)
- [HV-040 — Scene storage and menu](#hv-040--scene-storage-and-menu)
- [HV-043 — EII offline preparation and tagging](#hv-043--eii-offline-preparation-and-tagging)
- [Recording a validation session](#recording-a-validation-session)
- [Related](#related)

## Using and maintaining the checklist

When a change reaches a physical gate, add or update an entry **in that same
change**. Give it a stable `HV-NNN` ID, a roadmap/design link, the introducing
commit or feature, required equipment, steps and observable pass criteria.
Record prerequisites that prevent a run. Do not schedule unimplemented features
as ready tests or close a phase gate because its host tests pass.

Check a box only after the stated physical observation succeeds. Record the
date, tested image identities, setup and evidence below; partial runs leave
untested boxes open. Mark failures explicitly and link the fix/retest work.
Keep IDs and the latest result when a check passes; reopen affected checks when
a subsequent change invalidates that evidence. Link detailed logs/measurements
instead of copying them here. Update the matching roadmap gate when warranted.

The queue covers the current storage changes, stereo follow-up and Phase 2 gate.
The cross-cutting inventory below retains broader physical checks until they
are expanded into runnable entries for a bench session.

## Prerequisites

- Both boards running the intended firmware; record each source commit, build
  profile and image identity. Follow [flashing.md](flashing.md).
- Serial logs/diagnostics and listening or measurement equipment appropriate to
  the entry. See [testing_guide.md](testing_guide.md#hardware-verification).
- For destructive storage checks, a **disposable or fully backed-up card**.
  Formatting erases all card data, including saved calibration. Identify the
  test card before confirming; defer that entry if it is not available.

## Queue

Pending means ready for a bench run; Deferred means intentionally postponed;
Partial means some checks passed; Blocked means a prerequisite is missing.
Use Passed or Failed after recording the corresponding evidence.

| ID | Check | Status | Latest result / prerequisite |
|---|---|---|---|
| HV-001 | SD format, confirmation and recovery | Partial pass | Reader repair and fresh-boot full HIL passed 2026-10-12: 168 passed, zero failures/errors; no HIL artifacts or malformed entries afterwards. Corruption origin/recurrence and loaded recording/recovery/soak remain open |
| HV-002 | Full-card save rejection and recovery | Pending | Host/compile verified; near-full test card needed |
| HV-003 | Instrument save/recall admission | Pending | Host/compile verified; large and admitted WAV fixtures needed |
| HV-004 | Stereo/Mono physical follow-up | Partial | Switching reported working by user, 2026-09-16; remaining checks below |
| HV-005 | Phase 2 timing and soak | Blocked (full gate) | Timing/soak can be run separately; complete gate still needs roadmap prerequisites |
| HV-006 | Mixer controls, master and callback timing | Pending | Host/compile checks; physical audio and timing unrun |
| HV-007 | Project Save/Load/New and recovery | Partial | Automated round trip passed; reboot, failure injection and timing remain open |
| HV-008 | Project Pattern slots | Pending | Stopped workflow, panel, reboot and callback checks |
| HV-009 | Song arrangement and playback | Pending | Host tests; audio timing, panel, MIDI and DWT unrun |
| HV-010 | Waveform playback head | Pending | Host/render checks; tracking, UART, DWT and soak unrun |
| HV-011 | Keypad interrupt and recovery | Blocked | Firmware/host checks; physical matrix and INT wiring needed |
| HV-012 | Panel LED output | Blocked | Firmware/host checks; TLC5947 chain wiring and measurements needed |
| HV-013 | MCP3208 and endless pots | Blocked | Firmware/host checks; RV112FF waveform, wiring and measurements needed |
| HV-014 | MIDI ports and clock serialization | Blocked | Clock/SPP code and host checks; wiring, enumeration, latency and DAW timing open |
| HV-015 | LFO range and musical rate controls | Partial | WXI/Project settings and UI HIL passed; physical rates, reboot and timing remain open |
| HV-016 | Bank SD transactions and import | Partial | Sparse Bank HIL passed 2026-09-18; full-Bank, DWT, MIDI timing and failure/recovery gates remain open |
| HV-017 | Sample Edit selection | Pending | Real-LVGL host checks; physical selection/render/audio unrun |
| HV-018 | 8-inch display bring-up | Partial | RGB565 restored visible UI, confirmed by user 2026-09-18; touch/brightness/load checks remain open |
| HV-019 | Note-group allocation policy | Partial | Batched 16-Track/four-layer pressure passes; final-image mixed-channel soak, held-key behavior and saved controls remain open |
| HV-020 | Complete kit and pad-pattern workflow | Partial | Full 16-pad WXI/Pattern HIL passes; listening, reboot and failure recovery remain open |
| HV-021 | USB console and Daisy RTT | Partial; RTT integrity failed | Selected console/ROM HIL and five repeat captures pass with the checked screenshot writer; full console/reconnect, RTT and active-audio gates remain open |
| HV-022 | Peer restart and browse delivery | Passed (listed cases) | Six isolated restarts, full listings, and early-selection/load regression pass; uncorrelated overlapping browse requests remain outside this check |
| HV-023 | Stream read recovery cursor | Pending | Absolute retry-position fix implemented; injected SD read failure and latency checks unrun |
| HV-024 | Melodic lanes, gates and recording | Partial pass | Lane/record/Pattern HIL and rendering checks pass; physical MIDI, audio capture and extended capacity remain open |
| HV-025 | Standalone Sample Edit Save/Save As | Partial | Short/long WAV save-copy and recall HIL, plus software-restart streaming recall pass; physical recovery, listening and capacity remain open |
| HV-026 | Stereo snap/seams and playback crossfade | Partial | Host policy/PCM/persistence checks pass; candidate callback comparison, listening and power-cycle checks remain open |
| HV-027 | Sample playback channel selection | Partial | Automated channel/control/budget checks pass; listening, write recovery and full timing/soak remain open |
| HV-028 | MIDI expression routing and reset | Partial | Host and console-injected board checks pass; physical MIDI, listening and full soak remain open |
| HV-029 | Oscillator mix/LFO-rate routes and live locks | Partial | Host and live-lock HIL pass; 85.3713% Mono callback finding remains open; listening, panel and save/reboot acceptance remain open |
| HV-030 | Codec/internal-mix recording | Partial | Two source workflows passed; later 25 MHz WAV write failed; signal, recovery and capacity remain open |
| HV-031 | Track performance arpeggiator | Partial | Host timing and edit/generated-voice HIL pass; physical timing, persistence and soak remain open |
| HV-032 | Global LFO, held locks and diagnostic counts | Partial | Four console-driven board tests pass; physical controls, listening and extended checks remain open |
| HV-033 | Instrument tags and filtering | Pending | Matched protocol-9 images; reliable card required for save/reboot |
| HV-037 | Project-wide MIDI Bank Select | Retired | Feature removed 2026-10-07; resident Program Change is HV-048 step 7 |
| HV-035 | USB MIDI host and port mode | Partial | Startup/readback verified; user reports adapter working; recovery, persistence and timing acceptance remain open |
| HV-036 | Instrument save with samples | Partial | Console-driven save/copy/reload HIL passes; card-move, failure recovery and loaded timing remain open |
| HV-038 | Bank save with samples | Pending | Host protocol/SD tests and firmware builds; card move, failure recovery and loaded timing unrun |
| HV-039 | Trim-rendered sample | Pending | Host PCM/sidecar tests and firmware builds; card, playback and loaded timing unrun |
| HV-040 | Scene storage and menu | Partial | Recall/cancel HIL and short four-stereo DWT pass; listening, physical controls, persistence and full-load gates open |
| HV-043 | Resident sampler capture and Held playback | Partial | Selected EII HIL and matched DWT recorded; physical/listening, recovery and complete loaded acceptance open |
| HV-049 | Kit steps and the pads x steps grid | Pending | Stage 4 host tests and firmware builds only; two-board HIL not run |
| HV-050 | Presets: flattened keys, layers, Program Change, Bank 4.0, Project 4.0, the global cursor and mode and tab navigation | Pending | Stage 6a-8b host tests and firmware builds; selected two-board HIL passes (ROM waveforms, Clear all, Project files, navigation); panel navigation, listening and callback scan cost not run |
| HV-053 | Daisy audit fixes needing physical checks (2026-11-25) | Partial | DWT and no-false-flush link checks passed 2026-11-27; rebind silence and UART cut-frame recovery remain |
| HV-054 | SD downgrade skipped during a card job (2026-11-25) | Deferred | No CRC-error-prone card on the bench; deferred indefinitely 2026-11-27 |

### Cross-cutting validation inventory

The numbered entries above own procedures and results. Preserve these broader
checks when planning a bench session; add setup, steps and pass criteria to the
relevant numbered entry before running an item that it does not yet cover.

| Area | Remaining physical checks |
|---|---|
| Card and save recovery | Wider-bus write reliability, fallback streaming performance, write soaks, near-full media and interrupted operations (HV-001–003). |
| Composition and mix | Project, Pattern and Song reboot/failure recovery, audio timing, Mixer/master, stereo/Mono, waveform tracking and LFO checks (HV-004, HV-006–010, HV-015). |
| Banks | Full-Bank import, MIDI Program Change timing, media failure/recovery and remaining Project/Bank restoration and rollback cases (HV-016). |
| Kits | Listening, reboot and failure recovery for complete kits and pad-addressed Patterns (HV-020). |
| Touch/display | Independent multi-touch release, Shift plus softkeys, two simultaneous dials/pads, navigation while held, five contacts, corner coordinates and wake from blanking; rotation/PPA corruption and tearing (HV-018). |
| UI/input | Brightness, scrolling, MIDI filtering, encoder behavior, live Diagnostics and LVGL responsiveness during control bursts and sample loading (HV-018, HV-032, HV-034). |
| Boot/settings | Partition migration and settings persistence through reboot (HV-018, HV-035). |
| Audio/storage | Correct 44.1/48 kHz pitch; UART traffic during streaming; SD read/write and hot-unmount soaks (HV-001, HV-005, HV-023). |
| Filters | Audible SVF response, ladder self-oscillation and high-resonance/drive behavior using `scripts/bench_filter_listen.py` (HV-006, HV-019). |
| Sample retirement | Delayed/stopped callbacks and concurrent imports; timeout must preserve storage. Measure DWT headroom and soak after these transitions (HV-005, HV-019). |
| Sample Edit | Resident-sample selection, waveform fetch, handles, loop seams, browser detail and stereo readability (HV-017, HV-026, HV-034). |
| Load-to-Track/Pool | Hear Keys output and verify Pool-full/arena-full refusal (HV-003, HV-034). |
| Region fades | Measure `Render()` with fades enabled before claiming a performance improvement (HV-005). |

## HV-001 — SD card formatting

**Introduced:** `954bbd7`. **Gate:** [Phase 2 card storage](roadmap.md#composition-and-performance-workflows).
**Setup:** both updated images, disposable card containing recognizable test
files, second card for replacement checks, serial logs and the physical panel.
**Behavior:** [card maintenance](features/inter-mcu-protocol.md#card-maintenance).

### 2026-10-11 — Voice/Pattern persistence failure

The handoff reports an earlier full HIL run at `45cb6cd4` with **166 passed,
3 skipped in 23:46**. Later completed logs show:

| Run / evidence | Result | Provenance |
|---|---|---|
| Run 1, `/tmp/fh_hil.log` | 27 failed, 77 passed, 3 skipped, 62 errors, 1 deselected; 1,261.54 s | Counts observed; the handoff reports an SD write fault followed by Daisy DFU entry and loss of its console port. |
| Run 2, `/tmp/rc_hil.log`, `f90adb8b` | 24 failed, 142 passed, 3 skipped, 1 deselected; 1,702.65 s (28:22) | Exit 1; wall time 1,703 s. |

For these initial runs, the firmware tree was identical to `1cd8805c`; the
handoff identifies both flashed normal images as that build. No image was
reflashed for the initial probes below. The ESP32 boot ELF SHA-256 prefix
`5c60be385` matched the then-current ELF; the Daisy
flash identity was not independently read back.

After confirmed ESP32 `make esp32-reset` and Daisy OpenOCD resets, both selected
probes still failed in **82.75 s** (real **82.88 s**):

- `tests/hil/test_instrument_file.py::test_a_new_instrument_is_named_and_saved_before_it_has_a_zone`
- `tests/hil/test_pattern_files.py::test_pattern_files_preserve_hidden_steps_tempo_and_track_instruments`

Voice waited 60 s without a `WXV_SAVE` success; full-run Voice readbacks returned
`VOICE_ERROR_IO (8)`. Pattern reported `op=1 phase=3 error=5 fatfs=4`. Source inspection
localizes this `FR_NO_FILE` result to the final temporary-file rename after
write/close; that does not establish why the file was missing. The retained
SDIO fault record had `valid=0` before reset and after these probes. `SDIO INFO`
identified CID `03534453:4b363447:8061e321:c2016908`.

Selected Bank, Project, recording and SD probe tests passed in the full run, so
the failure does not affect every SD operation. Rebooting both boards did not
cure Voice/Pattern persistence. Directory corruption and free space remain
unverified; card access is the current blocker, not a confirmed root cause.
Evidence: `logs/hil-triage-20261011/`, including `post-probe/`, and
`logs/hil-20261011-191809.log`, `logs/hil-20261011-194803.log`.

**2026-10-11 failure diagnostics:** the candidate Daisy image reports the
failing Voice/Pattern save operation, FatFs result, request and path. On a
rename failure it records temporary/destination stat results before existing
cleanup. Successful saves incur no new I/O; this change does not fix save
behavior. All 153 selected Daisy host tests pass (`sfz_loader`: 145; Pattern:
8), as does the Daisy build. The two diagnostic storage probes both failed:
**2 failed in 83.03 s** (real **83.16 s**, exit 1). Both Voice and Pattern
reported `stage=rename fr=4` after successful write/close; immediate stats of
both temporary and destination paths, and the subsequent cleanup, each
returned `fr=4` (`FR_NO_FILE`). The failed requests and paths were:

| Save | Request | Temporary path | Destination |
|---|---|---|---|
| Voice | `1287893363` | `0:/wavex/voices/.HIL kit 769369-4cc3b173.tmp` | `0:/wavex/voices/HIL kit 769369.wxv` |
| Pattern | `1493137400` | `0:/wavex/patterns/.HIL pat 1791769439-58ff77f8.tmp` | `0:/wavex/patterns/HIL pat 1791769439.wxpat` |

Without a post-failure reset, the final SDIO record reported `valid=0 seq=0`
and `mode=0`; state reported `underruns=0 dropped=0`. No new SDIO fault was
retained. These diagnostics do not establish the root cause; reader inspection
remains needed. Evidence: `storage-probe/` under the candidate directory below,
including the read-only diagnostics and HIL trace `214247`. The source is the
working tree over `dec08e2f`. Flashed image identities and boot verification
are recorded at
[HV-021](#hv-021--usb-console-and-daisy-rtt), with evidence under
`logs/hil-triage-20261011/candidate/20261012T013733Z/`.

An isolated container harness using the vendored FatFs and board filesystem
configuration passed 4,200 saves, 4,350 renames and 7,800 complete content
readbacks after remount across three FAT32 cluster sizes. It did not reproduce
the fault. The harness uses RAM disks and arbitrary payloads: it tests neither
the user's card nor MCU/DMA/cache behavior nor WaveX file encoders. Details and
limitations: `logs/hil-triage-20261011/fatfs-repro/README.md`. At the end of these
diagnostic probes, no merge or branch rewrite had occurred.

**2026-10-11 local integration exception:** the user subsequently authorized
skipping storage for now and proceeding with local merges and rebases. This
defers the storage/full-HIL gate for local integration only; card inspection,
the persistence failure and a green full HIL run remain open. It grants no
physical, recovery, capacity or release acceptance. See the
[integration plan and preserved backups](branch-integration-20261011.md).

- [x] **001k — Fresh-boot Voice/Pattern persistence:** move the card to a
  reader, preserve a backup, and inspect free space and the filesystem
  read-only. Any repair, pruning or formatting requires explicit user approval.
  Restore the card, reboot both boards, and rerun the two named probes above.
  Then rerun the original full HIL selection with the screenshot gallery
  deselected, retaining skip reasons, counts and wall time. **Pass:** zero
  failures and errors in the full HIL run. The local integration exception
  above does not close this check or earlier physical, recovery and capacity
  gates.

**2026-10-12 develop isolation — still failing:** both named probes above
failed again on the initial images (81.46 s). A diagnostic Daisy candidate
over `771d6bfb` replaced only Voice/Pattern staging basenames with eight hex
digits plus `.TMP`. Both probes still failed (23.93 s): writes/renames now
reported success, but the final long filename could not be found reliably,
and Pattern duplicate-name protection accepted a second save. The same
candidate with `SDIO MODE 1` (aligned bounce-buffer transfers) also failed both
probes (22.43 s). This does not identify a driver or filesystem cause. The
short-name change was discarded; no card repair, pruning or formatting was
performed. Candidate binary SHA-256:
`4c6b5d4c31841b3f7844a2b3b94f0c85dc14d144d85947fdcc62947cc8330124`.
Normal develop Daisy firmware was rebuilt and reflashed afterwards (hash
`4d6b3f54c279248fc331f8b8c974c657b113177ed1d865bebaaca704f46b5a34`).
Evidence: `logs/develop-load-play-20261012/develop-*-storage.log`,
`develop-storage-baseline.log`, and the matching root `logs/develop-*.xml`
JUnit reports. The last full HIL result and all 23 unresolved persistence
failures remain open; these selected probes are not a new full run.

### 2026-10-12 — Root-folder save/load comparison

At the user's request, isolate pathname handling before attributing the
persistence failure to the card. On develop `8d8b1420`, the existing short-name
root `SDTEST` wrote/read/verified 4,096 bytes in 29 ms (`result=0`, mode 0).
Actual Voice/Pattern operations were then compared with eight-character names
and longer names containing spaces. The diagnostic image changed only the
two destination/temporary path formats in each of `SfzLoader::SaveCopy` and
`PatternStore::Request`: remove `wavex/voices/` or `wavex/patterns/`, retaining
the original filenames, leading-dot temporary files, request suffixes,
encoders, create-new flags, close/rename sequence and SD driver.

| Operation | Standard folders, idle | Card root, idle |
|---|---|---|
| Short-name Voice save/reload | Save error 8; reload empty | Save/load pass; duplicate rejected (9) |
| Spaced long-name Voice save/reload | Save error 8; reload empty | Save/load pass; duplicate rejected (9) |
| Short-name Pattern save/reload | Pass; duplicate rejected (4) | Pass; duplicate rejected (4) |
| Spaced long-name Pattern save/reload | Pass; duplicate rejected (4) | Pass; duplicate rejected (4) |

Both root Patterns retained a deliberately changed length of 32 after clearing
the working Pattern and reloading. The previously failing full Pattern HIL
case also passed on root paths (**1 passed in 19.70 s**), including hidden
steps, duplicate rejection, streaming/playing activity and session ownership.
A third root Voice, containing `/Drums/Kicks/bassdr01.wav`, saved and loaded
onto another Track; note-on reported `voices=1`, with `underruns=0 dropped=0`.
After an OpenOCD hardware reset, all three root Voices and both root Patterns
loaded again; both Pattern lengths remained 32 and the sample Voice again
activated a voice. These are console/state checks, not listening acceptance.

**Interpretation:** root save/recall works even with long names and spaces.
This is a concrete path-dependent difference for Voice saves, not evidence
that the entire card or all long filenames are unusable. Idle Pattern success
also narrows the previous broad failure statement: its failing full workflow
needs comparison under the same name/directory/load conditions. A directory
lookup/creation, generated-name or integration bug remains unlocalized; this
test alone does not distinguish path depth from existing-directory contents.
It does not close the 23-failure/full-HIL gate.

Evidence: `logs/root-save-20261012/` contains the probe script, exact temporary
source patch, normal/root logs, root Pattern JUnit, reboot results and build/
flash logs. Root diagnostic Daisy SHA-256:
`e5e133aefc3e65bcaad49150fa764a7a3e05017194c7a4024867683979c0a2e9`.
ESP32 remained on the UI image
`4c8c13a99e99a7f7cc937a1708d385be70eb31a0deb6417c3bf9ba37e85aa6c3`.
The diagnostic root routing is not a production storage-location change;
normal source paths were restored after the experiment. Successful uniquely
named probe files remain on the card; existing files were not overwritten,
and no repair or formatting was performed.

**Restored-image control:** the normal Daisy binary returned to SHA-256
`4d6b3f54c279248fc331f8b8c974c657b113177ed1d865bebaaca704f46b5a34`.
Saving both of the exact root-test Voice names under `/wavex/voices` again
returned error 8; the sample-bearing root Voice still loaded through its
explicit root path. The full Pattern HIL control now also passed at its normal
location (**1 passed in 21.20 s**). Therefore root relocation reliably separates
the observed Voice cases, but cannot be credited as a Pattern fix. A maximum
path-length explanation is not supported: the failing short-name Voice
temporary path is 38 bytes, well below its 272-byte buffer and below the common
255-byte path payload limit. The successful spaced-name root case also has a
38-byte temporary path; both final paths are 28 bytes. Equal total lengths
produce opposite Voice-save outcomes. Name/directory-specific behavior remains
to isolate.

**Fresh-directory control:** another temporary image changed only the Voice
directory creation and non-portable save paths to `0:/DACCD54D/voices`, a new
directory at the same depth with a longer pathname. Both exact Voice names
from the root test saved, rejected duplicates (9) and loaded correctly.
Diagnostic image SHA-256:
`c23362d8b18d3be6b29a7d2e90904e3e57aaaa3392da8beb874cc32807765ea5`;
evidence: `fresh-paths.patch`, `fresh-voice.txt` and build/flash logs in the
same directory. This also rules out a blanket nested-path failure in these
cases. Investigation is narrowed to behavior involving the existing
`/wavex/voices` directory: inspect its entries and the lookup/creation path
before assuming either a concatenation defect or physical card failure.
The exact faulty operation is not yet identified. The normal source and
firmware are restored after this control as well.

### 2026-10-12 — HIL artifact cleanup and directory evidence

The user authorized removal of HIL files. The debug-only `SDPATH` foreground
console listed exact filename bytes and unlinked individual reviewed paths;
the host retained before/after inventories and verified each removed path with
`f_stat`. **1,629 distinct HIL/diagnostic paths** were removed, including the
root/fresh-directory comparison files, portable copies, WAV sidecars and eight
failed SD probe scratch files. Two Pattern names initially returned successful
unlink but remained discoverable; a fresh listing still contained one entry
for each name, and a second explicit deletion verified both absent. This is
another directory-state anomaly, not a diagnosed cause or an automatic retry
policy. Library samples and benchmark fixtures were retained. No filesystem
repair or formatting was performed.

The initial inventory observed 2,784 distinct paths and 132 invalid-name
entries. Some old HIL Project folders exposed `WXCF` header bytes, apparently
random names, nonzero directory sizes and implausibly large file sizes as
directory entries. The refined classifier also flags unexpected portable-file
extensions and nonzero FAT directory sizes (171 anomalies in the subsequent
inventory). That count difference reflects stricter classification, not
evidence of newly damaged entries. **Eight malformed HIL Project folders were
preserved whole**: freeing their cluster chains could affect data they wrongly
reference. Malformed entries also occur in the standard Voice, Pattern and
recording directories. This establishes bad directory observations through
FatFs; it does not distinguish on-card metadata corruption from incorrect
firmware/driver/cache reads, or establish defective physical media.

After cleanup, the original new-Voice and full Pattern probes both passed:
**2 passed in 135.72 s**, including their new automatic cleanup. The Voice save
used the normal `/wavex/voices` path, which had repeatedly failed before
cleanup. HIL traces confirm removal of the newly created Voice/portable folder
and Pattern afterward. The existing-directory state therefore matters; its
origin and recurrence remain unresolved. This selected result does not close
the 23-failure/full-HIL gate or reboot/soak acceptance.

**Transport:** Voice operations were injected directly into Daisy's production
message dispatcher through USB debug `MSG`; Track/Voice addressing/readback
used the ESP32 peer. Pattern operations were driven through the ESP32 UI and
crossed the live inter-MCU UART link. Card inventory/deletion ran directly on
Daisy. Thus the reproduced Voice save failure did not require UART delivery.

Cleanup image Daisy SHA-256:
`c95a683a415fd39ff3df723edcbc96214e6c97a5be28c3f95087a78baff045bc`;
ESP32 remains the image recorded above. Evidence:
`logs/hil-cleanup-20261012/` contains inventories, protected-folder and removal
manifests, cleanup logs and `storage-retest.{log,xml}`;
`logs/hil-20261012-130639.log` contains the successful automatic-cleanup trace.
The cleanup implementation has two focused C++ and 27 Python host checks,
plus the required Daisy build/unit-test hooks. Passing `sdcard` test bodies
remove only new test-owned paths; failures/skips preserve their artifacts.
Unknown malformed entries and pre-existing files are not automatically swept.

**User-authorized directory recreation follow-up (2026-10-12):** the user
authorized deleting/recreating the corrupted directories rather than retaining
them indefinitely for diagnosis. Normal `f_unlink` was attempted on each of
the eight exact protected HIL Project directories. All eight returned
`FR_DENIED` (7), and subsequent `f_stat` confirmed all still exist. The pinned
FatFs implementation rejects a nonempty directory before removing its entry
or cluster chain. No malformed child entry was followed or force-deleted,
and no directory was recreated. Evidence is preserved in
`logs/hil-directory-recovery-20261012/` (copied inventories and
`unlink-results.json`). Direct card access through a reader is needed next
for a backup and filesystem inspection before targeted removal/recreation;
the reader follow-up below records the subsequent inspection and recovery.
Authorization for these directories does not imply formatting the card or
deleting unrelated files.

### 2026-10-12 — Computer-reader inspection and recovery

The user moved the card to the computer and authorized recovery of the damaged
directories. The reader identifies the same 60,906 MiB card seen by Daisy:
FAT32 label `WAVEX`, UUID `309E-E797`, 512-byte sectors and 32 KiB clusters.
A read-only `fsck.fat 4.2` inspection confirms corruption in the on-card bytes,
independently of Daisy, ESP32 and the UART link. Both FAT copies are identical;
entries around clusters 9,126–9,162 contain invalid values and saved Voice
payload fragments. In particular, a 44-byte sequence in FAT sector 71 matches
an envelope-chunk sequence in recovered Voice files, including the codec's
`0x0031`/`0x0032` chunk IDs. This supports a software/data-placement overwrite
hypothesis, not a filename-length explanation. It does not establish the
responsible operation, firmware version, or defective physical media.

The eight protected Project directories reference clusters marked free.
`voices`, `patterns`, `recordings` and the older `patterns-failed-0908` directory
also contain damaged entries, duplicate names and orphaned long-name fragments.
Consequently the earlier cleanup's zero remaining *safely visible* HIL entries
was not proof that all physical directory records were clean. The reader
exposes additional hidden HIL temporary entries. The full pre-repair raw image,
filesystem reports, inventories, file hashes and recovery script are retained
under `logs/card-reader-recovery-20261012/`.

Recovery was rehearsed on a local partition image before changing the card.
Two `fsck.fat -a` passes salvaged orphan chains and removed invalid directory
references; the five affected folders (`voices`, `patterns`, `recordings`,
`projects`, `patterns-failed-0908`) were then archived and recreated. Readable
non-HIL contents were restored, including the SC/Perf benchmark patterns,
DWT source recording and `projects/www.wxp`. HIL artifacts, repaired junk
entries and 74 salvaged `.REC` chains were retained in the host recovery
archive. The trial ended with a clean read-only filesystem check, 1,671
readable files, no read errors and identical SHA-256 hashes for every retained
file. No sample library or valid benchmark file was pruned.

A separate container-only diagnostic linked the current real Voice encoder
with the vendored FatFs and board filesystem configuration. The pre-repair
(post-HIL-cleanup) image and repaired trial image were opened read-only;
all simulated sector writes stayed in a RAM overlay. Each image passed 18
save/close/rename/remount/readback cases: root, normal Voice folder and a fresh
nested folder; short and spaced names; and zero, one or 32 zones. All encoded
bytes matched and create-new rejected the published names. This did not
reproduce the earlier failure on either image and does not exercise MCU DMA,
cache behavior, the production scheduler or the inter-MCU link. The installed
Daisy image remains the cleanup image above: its linked `FIL` objects and
`FATFS` are in AXI SRAM, not D2/DTCM (`installed-fatfs-placement.txt` and
`installed-daisy.sha256` in the evidence directory). No production firmware or
storage-path change is claimed from this reader experiment.

**Physical recovery completed:** the full 63,864,569,856-byte raw backup
completed without read errors (1,468.76 s), and its SHA-256 is
`2003b6f31ebd1cb35b253e310f29db537eeaa6963bb05f828c73a53a8276fa60`.
The card UUID/capacity, unmounted state, first 32 MiB and unchanged read-only
filesystem report were rechecked before repair. The same two repair passes
then produced exactly the trial's 1,791 readable-file hashes. After archiving
and rebuilding the five folders, all **1,671 retained files** matched the
trial's hashes with no read errors; 866 files were restored into the rebuilt
folders, and 120 removed/recovered files remain in `recovered-files/` on the
host. The eight damaged HIL Project directories and remaining HIL artifacts
are gone; normal storage folders are recreated, with readable unrelated
contents preserved. No formatting was performed.

The final read-only filesystem check is clean, including a second check after
unmounting and flushing the reader's block cache. The card is unmounted and
ready to return to Daisy. Evidence includes `recovery-result.json`,
`card-final-fsck.txt`, `card-final-cold-check.txt`,
`manifest-card-final.json`, `card-final-verification.txt`, and the complete
backup checksum. **Post-recovery Daisy save/load, reboot, repeated-write and
full HIL checks remain unrun.** Filesystem recovery does not identify or fix
the software operation that originally damaged the metadata; HV-001k/l and
the last full-HIL failure count remain open.

**Post-repair board checks (2026-10-12):** Daisy remounted the card at
STANDARD/25 MHz. Its initial inventory found no malformed entries and no HIL
artifacts. After ESP32 bridge reset and Daisy OpenOCD reset, the original
new-Voice and full Pattern probes both passed (**2 passed in 112.83 s**),
including automatic cleanup. A separate sample-backed Voice and 32-step
Pattern were then saved under their normal folders. After another two-board
reset, the Voice reloaded and activated one voice (`underruns=0 dropped=0`),
and the Pattern retained length 32; both fixtures were removed successfully.
These are console/state checks, not listening or soak acceptance. The auxiliary
save script initially used the wrong final Home-navigation verb after saving;
that host typo was corrected before recall, without repeating either save.
Firmware images are unchanged. Evidence: `logs/post-recovery-20261012/`,
including `fresh-boot-storage.{log,xml}`, `boot-save.log`, `boot-recall.log`,
reset transcripts and image hashes.

The first full-suite attempt was deliberately interrupted after **3 passed,
1 deselected in 167.31 s**, with no failure, to address host polling overhead.
A controlled reader-only inventory measured the same 975 entries in 22.18 s
at the old 20 ms log poll versus 3.97 s at 2 ms, with identical HIL ownership
and zero anomalies. One hundred acknowledged Daisy pings took 2.18 s versus
0.40 s. The host polling interval is now 2 ms; command acknowledgement,
timeouts, sequential admission and firmware are unchanged. The interrupted
suite's artifact is preserved; this partial run does not close the full-HIL
gate. Evidence: `poll-benchmark.{log,json}` in the same directory.

**Single-file HIL assumption corrected:** the faster full-suite attempt stopped
at **1 failed, 30 passed, 1 deselected in 352.77 s**. The velocity-split test
successfully saved its Voice; the frontend showed that exact filename with
`entries=1` and an enabled Import key. The host `import_voice()` helper wrongly
required more than one directory entry. With automatic cleanup, a single saved
file is the expected state. The helper now accepts a nonempty listing, while
retaining exact-name selection and probe-ready checks. Three host regressions
cover one entry, many entries and an empty listing; all 30 import/cleanup
host checks pass. The post-failure Daisy inventory found no malformed entries.

The previously saved one-file fixture imported through the corrected helper
and activated both velocity zones (`underruns=0 dropped=0`), then was removed.
Both complete key-map HIL cases passed from the cleaned directory (**2 passed
in 45.33 s**), including their automatic cleanup. The failure was a host test
assumption, not a failed save or new demonstrated filesystem corruption.
Evidence: `full-hil-fast.{log,xml}`, `after-first-failure.*`,
`single-file-recall.log`, `single-file-host.log` and `key-map-retest.{log,xml}`
in `logs/post-recovery-20261012/`. Full-suite completion remains pending.

**Container HIL setup corrected:** the next attempt reached **78 passed,
3 skipped, 1 deselected, 1 setup error in 1005.58 s**. The ROM reboot helper
unconditionally invoked `docker exec` even though pytest was already inside
the devcontainer, where Docker is unavailable. It now runs bench commands
directly under `WAVEX_DEVCONTAINER=1`, retaining the host-side wrapper. Two
mocked regressions verify both routes and the repository working directory.
The focused ROM run then exposed missing Pillow, already used by its waveform
screenshot assertion; the devcontainer recipe now installs it. All **32 host
helper tests** and all **5 ROM HIL tests (41.22 s)** pass. These were test setup
failures, with no firmware change. Evidence: `full-hil-final.{log,xml}`,
`rom-retest.{log,xml}`, `rom-retest-fixed.{log,xml}`, `bench-routing-host.log`
and `pillow-install.log` in the same directory. Full-suite completion remains
pending.

**Complete post-repair run, before the counter fix:** **167 passed, 1 failed,
3 skipped, 1 deselected in 1961.70 s (32:41)** on the unchanged paired images
above. All save/load checks passed. The only failure was live-lock recording's
counter assertion: the ESP32 retained `lockevictions=1` from before a Daisy-only
reset; the new boot's first eviction reported 1 again. Recording feedback was
observed, but the asserted increase never occurred. This is a frontend cache
lifetime bug, tracked by 034-lock-reboot below, not a storage failure. The
post-run Daisy inventory found zero malformed entries. The only remaining HIL
file was the successful bank test artifact from the deliberately interrupted
first run; exact-path cleanup removed it and verified an empty HIL inventory.

Skips: the early-selection browse window closed before the test could act;
no invalid WAV fixture was supplied; the ten-minute soak requires `--hil-slow`.
The screenshot gallery remained deselected, while the ROM waveform screenshot
passed. Evidence: `full-hil-complete.{log,xml}`, `after-complete.*`, and
`cleanup-interrupted-bank.*` in `logs/post-recovery-20261012/`. The directory
inventory is not a fresh reader-side FAT check. HV-001k remains open until the
counter fix is verified and the full run has zero failures/errors.

**Complete run with the counter fix:** **167 passed, 1 failed, 3 skipped,
1 deselected in 1940.22 s (32:20)**. All storage checks and live-lock recording
passed. The remaining failure was Sample Edit crossfade: the frontend displayed
20 ms but Daisy retained 19 ms after the UART transmit queue rejected the final
edit (`msg 0x3C`, queue size 8). The page had ignored the enqueue result. This
is tracked by 045-edit-enqueue below. The post-run inventory again found zero
HIL artifacts and zero malformed entries. Evidence:
`full-hil-verified.{log,xml}`, `after-counter-fix-suite.*` under
`logs/post-recovery-20261012/`, and `logs/hil-20261012-174015.log`.

**2026-10-12 final fresh-boot full run — passed:** on develop `722f0b6e`,
the original full selection finished **168 passed, 3 skipped, 1 deselected,
zero failures/errors in 1968.80 s (32:48)**. Both boards were rebooted before
the run. Daisy remained on the normal persistent image, SHA-256
`c95a683a415fd39ff3df723edcbc96214e6c97a5be28c3f95087a78baff045bc`;
the frontend included both the boot-scoped lock counter and rejected-edit
enqueue fixes, SHA-256
`3cb7815e6b9cf8895aa81deef87b23d128affcb59803882f6aee298eab6718c1`.
All persistence checks passed, including normal-location Voice/Pattern saves,
portable copies, Kits, Projects, recordings, Held/DOC32 and modulation recall.
The Home Load & Play and occupied-Track Cancel/Replace cases also passed.

The three skips remain the early-selection browse window, missing explicit
invalid-WAV fixture, and opt-in ten-minute soak. The screenshot gallery is
the sole deselection; the ROM waveform screenshot passed. Five warnings concern
pytest's existing `record_property`/xunit2 reporting compatibility. Successful
test cleanup left **zero HIL artifacts and zero malformed directory entries**
in the final Daisy inventory. This is not a new reader-side FAT check.
The final console snapshot has Home/Load sample ready, transport stopped,
zero active voices/streams, and zero reported underruns or dropped frames.

Evidence: `full-hil-final-fixes.{log,xml}`, `final-fixes-*-reset.log`,
`final-fixes-ready.log`, `edit-enqueue-images.sha256`, and
`after-final-fixes*` and `final-idle-state.json` under
`logs/post-recovery-20261012/`. This closes HV-001k
and supersedes the 24-failure full-run baseline. It does not identify the
original metadata overwrite or close HV-001j/l, physical panel/listening,
loaded recording, recovery, soak or callback-capacity acceptance.

- [ ] **001l — Directory corruption origin and recurrence:** after the reader
  recovery above, compare simple, spaced and HIL-generated names in the normal
  folders; capture exact path bytes and directory entries after create/close/
  rename. Repeat the Pattern case idle and while playing. If damage recurs,
  identify its first metadata write and compare it with the preserved raw
  image, tracing the production writer, buffer ownership and SD DMA/cache
  path. **Pass:** identify and regression-test the faulty operation, retain
  clean directory/FAT metadata after repeated saves and reboot, then complete
  HV-001k's full-HIL gate. Recovery alone does not identify the corruption's
  origin or demonstrate that it cannot recur.

**2026-09-18 failure report:** the user observed "Card preparation failed"
after requesting a format. `logs/daisy.log` shows an inserted 7,497 MiB card
mounting and playing a WAV before the storage-lost notification. The running
image identity and exact FatFs failure were not captured, so this does not
establish whether formatting or the following remount failed. A subsequent
read-only ST-Link read of the running SD handle (no halt/reset) found
`ErrorCode=0x00002000` (`SDMMC_ERROR_ILLEGAL_CMD`), with 15,353,856 logical
512-byte blocks matching the inserted card. This is the retained HAL error,
not proof of the first failing command. The gate remains open.
Stage diagnostics now record the `mkfs` result before remount can overwrite
the HAL error, the remount result, and any failed directory path/result. Capture
those `SD format:` lines and the tested image SHA-256 on the next explicitly
confirmed test-card attempt. Do not infer a successful erase from a failure.

**2026-09-18 authorized hardware retry:** the same 7,497 MiB card was formatted
through Settings → Storage → Format Card → Erase all data, using the real UI
touch path through the debug harness. UART remained the inter-MCU transport.
Only the Daisy was flashed; the frontend boot log identifies ESP32 app ELF
`1ede590a3...` (2026-09-18 17:50:39 build).

| Daisy binary SHA-256 | SD experiment | Observed result |
|---|---|---|
| `dcf33e4abd9bf2d491008c66517487802833e6a147f99034d5d0f6c4aa7c8e65` | Original bus configuration | `mkfs` failed immediately: FatFs 1, HAL `0x6` (data CRC + command timeout); remount then failed with HAL `0x2000`. |
| `98a101984e39c3adddfb9796bd0e925b2d3797b30a343c24d7e7a046c71cdfac` | Lower clock, original bus width | `mkfs` passed in 1,316 ms and remounted, but creating `/wavex/projects` failed with FatFs 1 / HAL `0x6`. |
| `a80f62a90625e95ccd6b6ee8d20f5027c4baac6bddb2354a0e2ec02001514b5f` | Conservative clock and narrow bus, adopted as defaults at that time | `mkfs` passed in 981 ms, remount passed, all WaveX folders were created and the UI showed success. |

Twelve consecutive named Pattern saves then passed. Loading `SD check 12`
restored Track 1 / step 1 enabled with note 73; after an ST-Link reset, the card
mounted and the same Pattern restored those values again. These test Patterns
remain on the card. Daisy reported zero underruns/dropped note events at the
checkpoints, with no samples loaded or playing. UART TX queue-full messages
were observed around storage/reboot transitions, so this is not a link-soak
pass. Evidence: `logs/sd-format-daisy-20260918.log`,
`logs/sd-format-retry{,-12mhz,-1bit}-20260918.log`,
`logs/sd-format-save-check-20260918.log`,
`logs/sd-format-reboot-check-20260918.log`, and
`logs/sd-format-success-20260918.png` (local bench artifacts).
Final pre-commit checks passed both firmware builds and all shared, ESP32 and
Daisy host suites; transcript: `logs/sd-format-precommit-20260918.log`.

**2026-09-21 clock-negotiation follow-up:** restored the configured four-bit
starting point and existing clock-only fallback at the user's request. The
inserted card reports **60,906 MiB**, unlike the 7,497 MiB card above. It mounts
at **STANDARD/25 MHz, 4-bit** in 42 ms. Loading `/03 Lips of Ashes.wav` reads
49,250,304 PCM bytes in **5.162 s / 9540 KB/s**; Load-to-ready takes **5.580 s**,
down from 33.365 s on the previous narrow-bus image. Switching to Edit takes
0.223 s.

The unique-copy Save As check **failed** with `SAMPLE_FILE_IO` (`fileerror=6`)
at 1% progress. The test was interrupted after observing terminal failure,
rather than waiting its 600-second success timeout. This is not a write pass:
mount negotiation exercises reads and does not automatically retry failed
file jobs at a lower clock. The 12.5 MHz/four-bit write comparison and forced
clock-fallback checks remain unrun; roadmap work resumed at the user's request.
No format was attempted, and no one-bit fallback was restored.

Both firmware builds and all 1,669 host tests pass. Flashed Daisy SHA-256:
`bc3222812411df9d93c843be5b30927e3b5519d8f92d8b8ac9bb8bf5f7cd2c96`;
unchanged ESP32 SHA-256:
`a4dbb2b269ad490660609799098dc9e2935ff5a50bf06e68696ebb66b78b644b`.
Evidence: `logs/sd-auto-clock-{checks,flash,daisy,load,load-transcript,save}.log`
and `logs/hil-20260921-042630.log`. Recheck using the same timed Load and
`test_standalone_save_copy_then_save_survives_pool_reload` with
`--hil-sample2 "/03 Lips of Ashes.wav"`; require successful unique-copy Save As,
sidecar Save and unloaded-pool reload before calling writes validated.

### First-error write investigation, 2026-09-21

**Setup:** normal Stage A, four-bit SDMMC, the same attached 60906 MiB card,
profiling disabled, ESP32 SHA256
`af3073b1f3b0202962c1b131f737a9ce25d3fb84f57a5565a7e6c4a6b4076510`.
Daisy diagnostic images over `bd60138`:

- 25 MHz SHA256 `856b44bda8ed08667ad6485574afbeec2d7bc3f9febb89f313aa4510f165dac1`.
- 12.5 MHz SHA256 `d5d6ba62ee88769f0122d78dc57ffff5485df023769e45232da5a6628326583a`.
- Final normal 25 MHz SHA256 `c11b23470a15537b0ef05808dc619f9994777ab4901d7146043f727c10577e23`
  (avoids unnecessary foreground snapshot copies/masking and includes IDMA error flags).

Run [the SD write probe](features/debug-harness-and-hil.md#sd-write-diagnosis)
with an otherwise idle storage session. Each case exclusively creates a scratch
file, writes deterministic data, syncs/closes/reopens, verifies every byte, then
removes only that successful scratch file. Preserve first failure evidence and
boot fresh between clock configurations; recovery is a separate experiment.
Require every case to complete with no retained disk/IRQ failure or byte mismatch.

At 25 MHz, 512 B, 4 KiB, 1 MiB and 48 MiB files passed using 4 KiB chunks.
The 48 MiB complete write/readback/delete cycle took 34.810 s (not a raw write
throughput measurement). Separate 1 MiB cases passed with 512-byte chunks,
a buffer shifted four bytes from cache-line alignment, and a 44-byte first
write followed by 4 KiB chunks. All sampled underrun counts were zero.

The same idle matrix passed at 12.5 MHz; its 48 MiB cycle took 43.811 s.
At 12.5 MHz with one resident stereo voice playing, 1 MiB and 48 MiB probes
with a 44-byte prefix also passed (48 MiB: 57.759 s), with zero sampled
underruns. Both real codec/internal recording capture/audition/Save/assignment
HIL workflows then passed (2 tests, 6.85 s), and `SDIO` remained clear.
Evidence: `logs/sd-write-125-{aligned,single,shift,prefix,playback}.jsonl` and
`logs/sd-diagnostics-recording-125.log`. These are short selected passes;
they do not establish that 12.5 MHz always works or that remount recovery works.

After the initial 25 MHz probe matrix, both codec/internal recorder HIL
workflows failed Save.
The retained first error was **one sector**, LBA 582848, buffer `0x240302ac`
(AXI SRAM, word aligned), write DMA active. Before HAL handled the IRQ,
`STA=0x00000002` indicated data CRC failure, `DCOUNT=0`, `CLKCR=0x00004004`.
The post-handler HAL error was `0x6`: data CRC (`0x2`) plus command-response
timeout (`0x4`). The pinned HAL error branch issues STOP_TRANSMISSION and ORs
its result into ErrorCode, so the timeout is secondary to the observed CRC flag.
The recorder reported `phase=3`, `fatfs=1`, `bytes=0`: first payload write,
not header generation. This establishes a device-I/O failure in the recorder
path, without proving card, wiring, power or driver as the physical cause.

The final normal 25 MHz image also passed 1 MiB and 48 MiB write/readback
with a 44-byte prefix during one resident stereo voice (48 MiB: 49.488 s,
zero sampled underruns). The follow-up recorder HIL passed codec Save but
failed internal-mix Save: another **single-sector** CRC, LBA 472896,
DMA buffer `0x24076a98`, `STA=0x2`, HAL `0x6`, this time in header phase 2.
Thus short successes at 25 MHz coexist with reproduced failures; neither
file size nor simultaneous resident playback alone explains the fault.
Evidence: `logs/sd-write-25-playback.jsonl` and
`logs/sd-diagnostics-recording-25-final.log` (1 passed, 1 failed).
A further named internal take failed Save and explicit same-clock retry with
`REC_IO`; its 21744 captured frames remained available until deliberate Discard.
The original `SDIO` snapshot stayed byte-for-byte identical through both later
failures. Evidence: `logs/sd-diagnostics-retry-named.log`. No automatic clock
fallback/remount was exercised by this recorder retry; recovery remains open.
The bench ended on the final normal 25 MHz image, idle, with no resident samples
or active voices and the first-failure record retained for inspection.

Evidence: `logs/sd-write-25-{aligned,single,shift,prefix}.jsonl`,
`logs/sd-diagnostics-recording-25.log` and `SDIO_FAIL`/`SDIO_REG` in
`logs/daisy.log`. First-failure retention/reset has three host tests; 866 Daisy
host tests and both Stage A/Stage B builds pass. This investigation does not close write-soak, loaded-audio,
recovery, power-loss or phase acceptance.

### Card/driver isolation, 2026-09-21

**Setup:** same card, socket and power arrangement; four-bit 25 MHz, normal
Stage A and the unchanged ESP32 image identified above. Software reset/remount
separates experiments; no card swap, rewiring or socket-rail measurement was
available. Card CID words are `03534453 4b363447 8061e321 c2016908`.
`DBGMCU_IDCODE=0x20036450` identifies revision V (`REV_ID=0x2003`).
[ST ES0392 Rev 15](https://www.st.com/resource/en/errata_sheet/es0392-stm32h742xig-stm32h743xig-stm32h750xb-stm32h753xi-device-errata-stmicroelectronics.pdf)
Table 2 and §2.8 do not identify a matching revision-V single-block write-CRC
limitation; this does not exclude an unlisted silicon or software fault.

Test images over `cc60688`:

- Pattern/directory image: `b06b821fdbb7b8e116f96dde81af253215fe5031ab984ac06c6946f4ef138dce`.
- Aligned-buffer/flow-control image: `e8aecc41d59784d98990f194d94ed3553a36a779c60b15e32c4647e43ab4d2d9`.
- Transfer-spacing image: `d284b38275f7d48851519b632c5dc04dc6b7bb076cf9a949e7beaea8f4d7d8b0`.

| Controlled comparison | Result | What it establishes |
|---|---|---|
| 1 MiB, 44-byte prefix, hash/zero/FF/AA55, root and recordings directory | All eight exact readbacks passed | These payloads/directory choices alone do not reproduce the recorder fault |
| Recorder, normal direct DMA | Both sources failed Save | Failure remains reproducible after passing scratch probes |
| Dedicated aligned AXI buffer, same sector counts and clock | Initial two recorder tests passed; next two failed | Alignment/cache-line isolation alone is not a fix |
| SDMMC FIFO hardware flow control, direct buffers | Four recorder tests passed; next two failed | Flow control alone is not a fix |
| 100 us idle before each disk transfer, direct buffers | Both recorder tests failed | Simple additional inter-transfer spacing is not a fix |

The aligned-buffer failure retained caller address `0x240302cc` and actual
IDMA address `0x24076cc0`: the failing **single-sector** write really used the
32-byte-aligned staging buffer. `STA=0x2`, HAL error `0x6`, clock `0x4004`.
The flow-control failure also retained a single-sector data CRC, with
`CLKCR=0x24004`, confirming hardware flow control was enabled. Neither captured
failure set the FIFO underrun or IDMA transfer-error status bits. This narrows
those specific hypotheses; it does not exonerate every driver path.
The spacing experiment failed a seven-sector write (LBA 476225), with
`STA=0x11002`, HAL `0x2`, `DCOUNT=3072`: CRC failed with six sectors still
remaining. The problem therefore also affects multi-block writes; it is not
specific to CMD24/single-sector handling.

Evidence: `logs/sd-isolate-d{0,1}-p{0,1,2,3}.jsonl`,
`logs/sd-isolate-recorder-{direct,bounce,bounce-repeat1,flow,flow-repeat1,flow-repeat2}.log`,
`logs/sd-isolate-{bounce,flow,gap}-info.log`,
`logs/sd-isolate-recorder-gap0.log`, and the retained `SDIO` records in
`logs/daisy.log`. USB re-enumeration skips were retried after a verified boot;
skips are not passes.

The final transfer-spacing image above was reflashed with boot defaults restored:
`SDIO INFO` confirmed mode 0 and `CLKCR=0x4004`, with no retained error and no
active voices, samples or streaming. The four new pattern/readback and mode-busy
guard HIL cases passed (6.53 s, `logs/sd-isolate-probe-hil.log`). These diagnostic
checks do not turn the failed recorder comparisons into acceptance. The normal
Stage A, Stage B and release builds passed, as did all 866 Daisy host tests;
the release ELF contains no probe/experiment symbols.

- [ ] **001g — Card versus assembly:** with the same image, 25 MHz/four-bit,
  and mode 0, run repeated codec/internal Save cycles on this card and a second
  known-good FAT32 card. Record CID, first-error snapshots and pass/fail order;
  alternate cards to avoid confusing elapsed time with card identity. Separately
  write/sync/readback a scratch file on the original card through a known-good
  PC reader. A second card passing suggests card-specific compatibility/timing;
  it does not by itself prove defective flash.
- [ ] **001h — Socket power:** scope VDD at the card socket relative to its
  nearby ground during a failing Save. Retain min voltage and droop/ringing
  traces, then compare a verified stable supply/local decoupling arrangement.
  ST-Link target-voltage telemetry is not a socket transient measurement.
- [ ] **001i — Signal integrity:** check continuity, actual external pull-ups,
  grounding, socket/adapter construction and any level shifters against the
  component specifications. Compare the same workload with a short, direct
  harness; scope clock/command/data at the socket for edge quality and timing.
  Keep four-bit mode. The current vendor setup changes GPIO slew along with
  clock speed, so a 25-versus-12.5 MHz pass/fail comparison is not a pure
  clock-only experiment. Keep wiring/supply changes separate and retain traces.
- [ ] **001j — Remaining driver isolation:** if both cards fail on a verified
  electrical setup, compare identical files/transaction ordering against an
  upstream minimal DMA/FatFs application, preserving clock, GPIO configuration
  and buffer placement. Do not promote a short software workaround to production
  without repeated recorder, byte-readback and loaded-audio acceptance.

### Replacement-card write probe, 2026-09-23

User confirmed the replacement card was installed before this run. The existing
running image reported four-bit 25 MHz (`CLKCR=0x4004`), experiment mode 0,
silicon ID `0x20036450`, and CID `1b534d30 30303030 106ca815 5a00d784`.
The serial log confirms removal/unmount followed by insertion and successful
remount of a 7497 MiB card (15,353,856 sectors) at 25 MHz/four-bit.
Neither board was reflashed or reset for this run; running image hashes were
not independently verified, so this is not a controlled matched-image card A/B.
The initial retained-error latch was clear; voices, resident samples, streaming
and sampled underruns were all zero.

`scripts/bench_sd_write.py` stopped at the first default case: a 512-byte file,
4 KiB application chunk, no prefix/shift/gap. Exclusive creation succeeded,
then the write failed at offset 0 with FatFs `FR_DISK_ERR` (`1`), after 2 ms
for the probe. The failed scratch file `/wx338aaa.tmp` was retained. The
4 KiB, 1 MiB and 48 MiB cases were not run; sync/readback was not reached.

First failure: write, LBA 3314, one sector, aligned AXI buffer/IDMA base
`0x240057e0`, IRQ captured, pre-handler `STA=0x1008`, `DCOUNT=0`,
post-handler HAL error `0x0c` (data timeout plus command-response timeout).
The primary captured error is data timeout, unlike the earlier card's CRC
failure; this is not evidence of an absent SD interrupt or a 30-second software
completion wait. Sampled underruns remained zero. The failure latch was left
intact and no recovery, retry, formatting or clock change was attempted.

Evidence: `logs/sd-card-swap-20260923-write.jsonl` and corresponding
`SDIO_FAIL seq=1248` / `SDIO_REG` records in `logs/daisy.log`.
HV-001g remains partial: repeat with verified image identities/fresh mount and
alternate cards before attributing the difference to card identity alone.

### Added SD supply capacitor, 2026-09-23

The user reported adding 22 uF across the SD card's 3.3 V supply and ground
during the UI v2 full HIL run. That run is not a controlled before/after power
comparison. After it finished, Daisy was rebooted into its existing QSPI image;
STATE showed zero voices/samples/streaming/underruns/dropped bytes and SDIO was
clear. ESP32 remained on `621e3af`. No firmware, clock or experiment-mode change
was made. The current card reported CID `03534453 4b363447 8061e321 c2016908`,
`CLKCR=0x4004` (25 MHz/four-bit), mode 0 and silicon ID `0x20036450`.

The default scratch probe passed exact write/readback of 512 B, 4 KiB, 1 MiB
and 48 MiB using aligned 4 KiB chunks; the 48 MiB case took 36.368 s.
A subsequent recorder-shaped probe in `/wavex/recordings` used 512-byte chunks,
buffer shift 4, a 44-byte prefix and no inserted gap. Its 512 B and 4 KiB cases
passed, but the 1 MiB case failed writing at offset 392192 after 901 ms:
FatFs result 1, single-sector LBA 583165, caller/IDMA buffer `0x2400560c`,
`STA=0x2`, HAL error `0x6`, `DCOUNT=0`. The failed file
`/wavex/recordings/wx00ed40.tmp` was retained. Sampled underruns and console
drops remained zero. The capacitor does not eliminate the fault; these cases
do not isolate power, alignment, sector cadence or driver timing from one another.

Evidence: `logs/sd-capacitor-22uf-20260923.jsonl`,
`logs/sd-capacitor-22uf-wav-20260923.jsonl` and
`logs/sd-capacitor-22uf-daisy.log`. HV-001g and recorder recovery remain open.

A second fresh reboot followed by the codec-source recording HIL also failed
Save (`REC_SAVE error=6 phase=2 fatfs=1 bytes=0`, one-sector write LBA 472896,
buffer `0x240761b8`). The retained take was immediately discarded. Evidence:
`logs/record-capacitor-22uf.xml` and `logs/record-capacitor-22uf-daisy.log`.

### Isolated SRAM SD firmware, 2026-09-23

At the user's request, [the standalone SD diagnostic](../firmware/daisy/diagnostics/sd_standalone/README.md)
removes the WaveX audio engine, codec initialization, SDRAM, UART link, recorder,
storage wrapper and disk/IRQ wrappers. Only libDaisy system/USB/SDMMC/FatFS
initialization runs; SysTick, TIM2, RNG and USB/SD interrupts remain. Linked-symbol
inspection found no WaveX engine, AudioHandle or SaiHandle. Filesystem objects
and buffers were confirmed in AXI SRAM. CPU remains 480 MHz, caches enabled,
card CID `03534453 4b363447 8061e321 c2016908`, SD four-bit/25 MHz,
`CLKCR=0x4004`, with the added 22 uF capacitor still present. The test does not
alter QSPI; the ESP32 was on the temporary develop comparison image and its
link was not serviced by this diagnostic.

The first fresh SRAM load passed all 50 cases: ten rounds of 8 MiB/aligned
4 KiB writes and four 1 MiB/512-byte cases separating buffer shifts 0/4 and
prefix lengths 0/44. Total per run is 120 MiB plus 880 prefix bytes written,
synced, closed, unmounted/remounted and read back with exact length and byte
verification. All successful scratch files were removed. No existing file
was overwritten. ELF SHA-256:
`7413c02d6fca7c6031e418fc7ff7e6d2136daa4ee396bb2f69cd5106651eb689`.
Evidence: `logs/sd-standalone-22uf-run1.txt`,
`logs/sd-standalone-load.log`, `logs/sd-standalone-symbols.txt`.

A second fresh SRAM load also passed all 50 cases through the reusable console
runner: **100/100 cases overall, 240 MiB plus 1760 prefix bytes written and
verified**. The second ELF includes formatting-only source changes; SHA-256
`94171c055eaada6f631210418d40b1468db5c78a6975f1295994bfd1b10f9d27`.
Evidence: `logs/sd-standalone-22uf-run2.txt`,
`logs/sd-standalone-load2.log`, `logs/sd-standalone-symbols-final.txt`.
The diagnostic build, normal Daisy build, Daisy host tests and applicable
format/lint checks passed. No loaded-audio behavior was tested by this image.

This is partial HV-001j evidence, not a card-health or loaded-firmware pass.
The failing production probe above used a different directory/allocation,
QSPI execution and WaveX driver wrappers, as well as other active peripherals.
Next compare those variables individually, starting with the production storage
path without audio; a minimal pass alone does not identify the callback as the
cause. Electrical checks, recorder Save/recovery and loaded soaks remain open.

### Production-path isolation, 2026-09-24

The SRAM diagnostic now selectively links the unchanged production disk/IRQ
wrappers, mount/card-detect code and `SdWriteProbe`, then optionally initializes
Seed peripherals or starts a silent callback. Commands and mode boundaries are
in [the diagnostic guide](../firmware/daisy/diagnostics/sd_standalone/README.md#production-storage-comparisons).
The same card CID `03534453 4b363447 8061e321 c2016908` and added capacitor were
used; every completed comparison below reported four-bit/25 MHz (`CLKCR=0x4004`),
480 MHz CPU and enabled caches. QSPI storage was not reprogrammed.

| SRAM comparison | Result | Evidence under `logs/` |
|---|---|---|
| Production disk/IRQ wrappers; vendor mount; root directory; no audio | 50/50 passed, 120 MiB + 880 B verified | `sd-wrappers-root.txt` |
| Add production mount/card detect; root; no audio | 50/50 passed, 120 MiB + 880 B verified | `sd-production-root.txt` |
| Same production storage; recordings directory; no audio | 50/50 passed, 120 MiB + 880 B verified | `sd-production-recordings.txt` |
| Exact production `SdWriteProbe`; recordings; no audio | 50/50 passed, 120 MiB verified | `sd-production-probe.txt` |
| Same probe plus normal Seed peripheral initialization, audio stopped | 50/50 passed, 120 MiB verified | `sd-production-peripherals.txt` |
| Same initialization/probe plus silent 48 kHz/48-frame callback | 50/50 passed, 120 MiB verified | `sd-production-silence.txt` |

The wrapper-only image retained SD priority 0; production mount set it to 8.
The first wrapper-only comparison predates the final retained-fault rejection
check; its passes establish successful file API calls and exact readback. All
subsequent wrapper builds additionally reject a retained IRQ-time SD fault.
Symbol inspection of the production-storage-only image found no AudioHandle,
SaiHandle or WaveX engine. The exact production probe uses its existing pattern,
chunking and close/reopen sequence, including the prefix in the requested byte
count; it is pumped continuously without the other WaveX main-loop jobs.
These comparisons do not yet identify a cause or close HV-001j.

Tested ELF SHA-256 values, in table order:

- `292049b035d12056818db72aae283d4f220df0aaca0ff814716d77a30f8419e1`
- `b12b463a1fa583af125a63ef5e04b38dc88a7ab3bab58abb8d7f78b2c5e0f7ec`
- `9807bf46bad8274f77061e3072b48608760c51df57fe259755abe6be3785071c`
- `1b0e771c2adff949fafa85deb0497818c2441fa46292ed9867537b26443624d0`
- `cdf83048d1ba608eb2e5f0b2978eecbf3372fff413a8bbaa5e4c9e82d419e1ee`
- `3e24f81c71ba1faf405bcd6f6dad157b61712aa893fd4d3e918af872c493422e`

The silent run counted 174706 callbacks and checked callback advancement during
every case. Its DWT maximum callback body was 243 cycles at 480 MHz (about
0.51 us); that excludes the surrounding libDaisy ISR and is not a full WaveX
callback/capacity measurement. Across these six comparisons, 300/300 cases
passed, verifying 720 MiB plus 2640 prefix bytes. The production-storage and
silent images contain no WaveX audio engine or UART transport.

**Full-firmware control still fails.** After resetting back into the unchanged
existing Daisy QSPI application, with UI v2 on the ESP32, preflight showed
`dropped=0`, `underruns=0`, no voices/samples/streaming and `SDIO valid=0`.
The first 1 MiB probe using the same production job, 512-byte chunks, shift 4,
prefix 44, pattern 0, recordings directory and gap 0 failed after 364544 bytes
in 909 ms. FatFS result 1; first fault was a single-sector write at LBA 2556359,
buffer/IDMA `0x2400560c`, `STA=0x2` (data CRC), HAL `0x6`, `DCOUNT=0`,
`CLKCR=0x4004`, experiment mode 0. The failed file
`/wavex/recordings/wx0057e2.tmp` remains for inspection. Console drops and
underruns stayed zero. The planned repetitions stopped at this first fault.
Evidence: `logs/sd-full-after-isolation.jsonl` and
`logs/sd-full-after-isolation-daisy.log`.

This reproduces the full-application failure after the passing controls on the
same card. Generic audio DMA/callback presence, production SD wrappers/mount,
and directory choice are not sufficient to reproduce it in these runs. Full
WaveX callback/control work, other foreground/peripheral activity, QSPI execution,
absolute buffer placement and load-dependent electrical effects remain distinct
variables. The SRAM controls do not establish that the card/socket/power path
is healthy under the full application. Next compare full-runtime callback and
foreground activity while preserving the failing write shape and image layout;
retain electrical and loaded-recorder acceptance gates.

### Callback/XIP isolation, 2026-09-24

Same card/CID, 22 uF capacitor, 25 MHz/four-bit SD and UI v2. The existing
QSPI image was subsequently read back and matched the local binary exactly:
SHA-256 `0a99f7effc49b33cbd3770f3a87c9c307788e51b855e64b58dd670eafe4df854`.
All full-image probes below use 1 MiB, 512-byte chunks, shift 4, prefix 44,
pattern 0, recordings directory, gap 0, with no voices or streaming.

- Masking just DMA1 Stream 0/1 interrupts passed five consecutive probes.
  Re-enabling them in the same session passed one probe, then failed at
  664576 bytes with first `STA=2`, HAL `6`. Audio DMA hardware remained running.
  Evidence: `logs/sd-full-audio-{masked,restored}.jsonl`.
- A fresh trial with SDMMC priority 4 (above audio priority 5) failed the first
  probe at 395264 bytes. Reset restored normal priorities; this diagnostic is
  not a proposed production priority change. Evidence: `logs/sd-priority4.jsonl`.
- SRAM diagnostic, production storage, silent audio plus **250 us synthetic
  callback occupancy**: **50/50 passed, 120 MiB verified**, 183920 callbacks,
  maximum body 120028 cycles. This bounded busy loop isolates ISR duration,
  not engine memory traffic. ELF SHA-256
  `e798dda753f909eece867025d15dc01ced90723f0f1609bf9847dcfe3dd0e59b`;
  evidence: `logs/sd-occupancy-250.txt`.
- In the full image, a byte-checked temporary ITCM patch replaced only the
  WaveX callback with zero output and a callback counter increment. All DMA
  interrupts and libDaisy input/output conversions remained active. The probe
  failed at **143360 bytes**, `STA=2`, HAL `6`. The patch was verified intact,
  its raw callback counter advanced, and CPU fault status was zero. The public
  STATE block count stays stale because this patch omits telemetry publication.
  Evidence: `logs/sd-full-silent-callback-retry.jsonl`,
  `logs/sd-callback-patch.log`, `logs/sd-check-patch.log`. The initial console
  attempt while the debugger left the CPU halted was not a storage result.
- A second temporary patch set libDaisy's user callback pointer to null, on
  the CPU, after producing silence. This skips its conversion/callback branch
  but keeps DMA interrupts and the rest of the firmware. **Five probes passed**;
  the null pointer was verified through SWD. Evidence:
  `logs/sd-full-null-callback.jsonl`, `logs/sd-backup-qspi.log`.

These controls narrow the reproducer to activity present in libDaisy's
conversion/callback branch; WaveX DSP/sequencer work is not required. They do
not prove QSPI XIP is the cause or exclude load-dependent electrical effects.
Relinking only libDaisy `AudioHandle::Impl::InternalCallback` into ITCM
preserved the data/BSS sizes and the SD probe/audio-state addresses. With the
original WaveX callback it still failed at **501248 bytes** (`STA=2`, HAL `6`).
With the same temporary silence callback, **five probes passed**. This makes
execution placement a useful lead but does not distinguish bus/cache timing
from electrical effects. An initial attempt to relocate the whole audio object
could not boot: Seed initialization calls audio functions before WaveX copies
ITCM. It produced no SD result and was recovered through the existing bootloader.
The corrected runtime-only binary SHA-256 is
`33e62a7388c5618b432cff698499d626a6af4feef729462ece44cd3734cd0833`.
Evidence: `logs/sd-full-audio-itcm-runtime.jsonl`,
`logs/sd-full-itcm-silence.jsonl`, `logs/sd-itcm-silent-patch.log`;
the reproducible relink script and map are `logs/sd-link-audio-itcm.py` and
`logs/sd-audio-itcm.map`. The original persistent image was restored afterward.
All temporary callback patches are RAM-only and disappear on reset.
HV-001j remains open.

Further isolated controls all retained the production SD wrappers, mount and
probe, silent 48-frame callback and priority 8 SD / priority 5 audio:

| Execution / added activity | Result | Callback count / maximum body cycles | Evidence |
|---|---|---|---|
| SRAM, callback reads 256 QSPI words at 32-byte strides over 128 KiB | 50/50, 120 MiB verified | 178125 / 66131 | `logs/sd-isolated-qspi-read.txt` |
| QSPI XIP, ordinary instruction cache | 50/50, 120 MiB verified | 175512 / 1444 | `logs/sd-isolated-xip.txt` |
| QSPI XIP, CMSIS instruction-cache invalidation each callback | 50/50, 120 MiB verified | 183969 / 17706 | `logs/sd-isolated-xip-cold.txt` |

ELF SHA-256 values, in table order:

- `fd0adc420de0acebdd038b3549d68034d059ce2866f55b11b65e3735f2f96927`
- `cc901362036d4f34063a7ed8bf7a2f572a9f5bcb24e6423842c1df0f33ef2f53`
- `a71193491ef44f7231469b9ef27bcce55ded189734086b9030e5a53577f5b768`

The QSPI read checksum was `4d0f9b97`; its source was the existing application
region, read-only. The XIP diagnostics were explicitly flashed and reported
`execution=qspi`; both accepted the software DFU token after completion.
Instruction-cache stress leaves the data cache and SD cache maintenance
unchanged. These passes show that XIP, QSPI read traffic and forced instruction
refills are each insufficient to reproduce the fault in the isolated setup.
They do not exonerate full-runtime bus/cache interactions or electrical loading.
The optional AXI-read and SRAM/cold-cache configurations were compile-verified
only; no hardware result is claimed for them.

### UART TX edge-rate isolation, 2026-09-24

Continued on the same card, capacitor and byte-verified original QSPI image
identified above. All probes use the recorder-shaped configuration and normal
audio callback; each failing trial is followed by a reset before a fresh one.
Temporary register controls were checked through SWD before resuming.

| Control | Result | Evidence under `logs/` |
|---|---|---|
| Mask UART link IRQs, keep audio and SD IRQs | Five 1 MiB probes pass | `sd-full-uart-masked.jsonl` |
| Restore UART IRQs in that same session | First probe passes; second fails at 469504 bytes | `sd-full-uart-restored.jsonl` |
| Mask TX DMA completion only, keep RX/audio/SD active | Five 1 MiB probes pass | `sd-full-uart-tx-masked.jsonl` |
| Mask RX DMA and UART IDLE notification only, retain TX | First probe fails at 913920 bytes | `sd-full-uart-rx-masked.jsonl` |
| Same RX mask; hold TX pin idle-high while UART/DMA/IRQs continue | Five 1 MiB probes pass | `sd-full-tx-pin-idle.jsonl` |
| Restore only TX alternate-function output, RX remains masked | First probe fails at 148480 bytes | `sd-full-tx-pin-restored.jsonl` |
| Normal RX/TX/audio; change only TX GPIO slew from very high to low | Five 1 MiB plus one 8 MiB probe pass: 13 MiB verified | `sd-full-uart-low-slew.jsonl` |
| Restore only very-high TX slew in the same session | First probe fails at 852480 bytes | `sd-full-uart-fast-restored.jsonl` |

All failures retained the same single-sector data-CRC signature (`STA=2`,
HAL `6`, `DCOUNT=0`, `CLKCR=0x4004`), without audio underruns or console drops.
TX statistics advanced from 584 packets/12160 bytes to 2297/46948, with zero
TX errors, while the pin was held idle. Thus stopping physical output did not
stop the transmit software/DMA completion path. Receive masking was identical
on both sides of that pin-output comparison, excluding changed frontend replies
as its explanation. `sd-uart-tx-pin-{idle,restore}.log` records the controls.

The low-slew trial kept the original 2 Mbaud divider, pin alternate function
and every IRQ enabled. Both UART directions remained active: statistics moved
from TX/RX 552/36 packets to 3043/216; CRC, framing, RX-overflow, TX-error and
sequence-drop counters stayed zero (`sd-uart-{slow,fast}-edge.log`). This is
strong evidence for TX-signal electrical coupling into SD writes, rather than
XIP or UART DMA/code activity alone. It does not identify whether the mechanism
is crosstalk, ground/supply disturbance or another board-level effect; scope
and wiring inspection remain open. Pin assignments remain owned by
[`pin_config.h`](../firmware/shared/config/pin_config.h).

The candidate firmware uses low TX GPIO slew at baud rates up to the tested
2 Mbaud operating point; higher baud presets retain their previous setting
and need separate qualification. RX configuration is unchanged. This does not
lower baud rate, serialize SD against UART, or suppress audio/transport work.
Candidate binary SHA-256:
`47683512cea39ff61e6cd685b75febbb1fc6339569576457caaeef801a5b591c`.
The candidate was flashed, read back byte-for-byte through SWD, and checked
with normal UART/audio/SD IRQs and alternate-function TX output enabled
(`sd-low-slew-verify.log`). It passed two 1 MiB probes plus one 48 MiB probe:
50 MiB written and exactly verified (`sd-low-slew-firmware-soak.jsonl`).
Both codec-input and internal-mix recording HIL workflows passed twice:
four capture/audition/save/assignment cases (`sd-low-slew-recording-{1,2}.log`).
These short automated captures do not establish listening quality or full-load
recording acceptance.

An additional 8 MiB write/readback passed with one resident voice active at
both ends, no underruns, no dropped console commands and no retained SD fault
(`sd-low-slew-resident-verified.jsonl`). The initial playback setup queried
the Pool before its asynchronous load completed and stopped before writing;
the follow-up used the completed load and asserted an active voice. Final
cleanup left zero voices/samples and `SDIO valid=0`. UART TX queue-full
messages still occurred during the recording workflows; this change does not
claim to resolve telemetry queue pressure. HV-001j and the wider electrical,
recovery, listening and full-load gates remain open.

### Wiring relocation retest, 2026-09-25

After the user separated closely routed wiring, repeat the recorder-shaped
probe above with normal UART/audio interrupts, no voices or streaming, the same
card CID, 25 MHz/four-bit SD (`CLKCR=0x4004`) and driver diagnostic mode 0.
Both MCUs still use 2 Mbaud; the earlier 5 Mbaud experiment was not promoted
to the normal image (see [UART baud notes](uart-baud-notes.md)). No firmware
was flashed during this comparison.

| Control | Result | Evidence under `logs/` |
|---|---|---|
| Production low TX slew, relocated wiring | Five 1 MiB plus one 8 MiB probe pass: 13 MiB exactly verified | `sd-rewire-low-slew.jsonl` |
| Change only TX slew to the original very-high setting | First 1 MiB probe fails during writing at 784384 bytes, after 1819 ms | `sd-rewire-fast-slew.jsonl` |
| Restore low TX slew, reboot the empty bench session, repeat | Two 1 MiB probes pass: 2 MiB exactly verified | `sd-rewire-recovery.jsonl` |

SWD verified the temporary edge-rate change and restoration; other GPIO mode,
output-type and pull registers were unchanged (`sd-rewire-{fast,restore}-control.log`).
The failure again retained single-sector write data CRC: `STA=2`, HAL `6`,
`DCOUNT=0`, `CLKCR=0x4004`. All sampled test states had zero underruns and
console drops. Passed scratch files were removed; the failed scratch file
`/wavex/recordings/wx7f61e5.tmp` remains as evidence. The final recovery probes
report no retained SD fault. Low TX slew remains enabled.

Tested Daisy identity: SHA-256 of the 512 KiB QSPI region starting at
`0x90040000` is
`daac010fac87ccaff9346299d890a27b1046cf3a6420cf38864346d70de5a53d`
(`sd-rewire-qspi-readback.bin`, `sd-rewire-image-identity.log`). This is a
fixed-region readback hash, not a build-binary hash. The frontend remains the
previously flashed normal scanout image, SHA-256
`cc887fe353a42c5ba4b02ccc8aab81ed77f4725952b09f1c3d21c7528f4c40b1`.

The wiring change did not eliminate the reproduced failure; it does not yet
justify removing the mitigation or qualifying 5 Mbaud. This short idle-voice
comparison does not establish full-load, listening, long-soak or fault-recovery
acceptance. Further physical isolation/scope measurements remain necessary.

### Faster UART with low TX slew, 2026-09-25

At the user's request, test matched 4 Mbaud images, then 3 Mbaud after the
4 Mbaud functional trial failed. Retain the relocated wiring and the same
25 MHz/four-bit SD setup. Apply the low TX GPIO slew mitigation temporarily
through SWD, verifying the register readback; the initial higher-baud experiment
images initialize very-high slew. Do not reset those images and assume the
low-slew override survives. The 3 Mbaud override was applied without halting
the running target. The final configuration below makes low slew persistent.

| Trial | Baud readback: Daisy / ESP32 | Recorder-shaped SD probes | Functional result |
|---|---|---|---|
| 4 Mbaud, low TX slew | 4000000 / 4000000 | Five 1 MiB plus one 8 MiB pass, exactly verified | Load/play, pattern persistence, sequencer edits and internal recording pass; repeated-load setup reports browser response overflow; codec recording test encounters a disabled audition Stop softkey |
| 3 Mbaud, low TX slew | 3000000 / 3004694 | Five 1 MiB plus one 8 MiB pass, exactly verified | Load/play and pattern persistence pass; the repeated-load setup reproduces the same browser response overflow, then the trial is interrupted with fixture cleanup |

The ESP32's 3 Mbaud divider error is about 0.16%, within the existing 0.5%
initialization tolerance. Both trials retain zero SD faults, sampled audio
underruns and console drops. UART CRC/sync/TX-error/RX-overflow counters remain
zero in the clean trial windows; ESP framing/parity counters also remain zero.
Daisy TX enqueue pressure remains present and is distinct from line corruption.
The 4 Mbaud ESP sequence-drop count stays at two after the Daisy restart; it
does not grow during the clean test window. The UI failure comes from the
Sample Browser's deferred reply queue overflow handling, not a UART CRC report.
The disabled Stop assertion is not evidence of an SD write failure.

Exclude the first 4 Mbaud probe run from qualification: a receive-DMA restart
loop occurred during the initial mixed-baud/debug cutover. Restarting Daisy
with the matching frontend restored both-direction communication; repeat the
load/play smoke test and all six SD probes after that restart. Peer/debug
recovery remains an open gate.

The experimental images use QSPI/-O2 Daisy profiling and ESP link-health
profiling, with ordinary UI/scanout profiling disabled. Application SHA-256:

| Trial | MCU | SHA-256 |
|---|---|---|
| 4 Mbaud | Daisy | `eb28f17791bb11740b5f441d7b88a0643a7584cdd6b41de9b9ec16f5a9cce8bc` |
| 4 Mbaud | ESP32 | `ddca6cad9fa1e8056093d4b0bd72a8fefe0619b21823c96aeb107446b747236a` |
| 3 Mbaud | Daisy | `011230ba4a3fd168420719ce750b59c4168d01df5f60d7b17e5a59be1f9c80b8` |
| 3 Mbaud | ESP32 | `b04db4225a4335137a638578fdafd7f953a053f41430ca095b0655888802cb42` |

Evidence is under `logs/uart-retest-20260925/`: `sd-4m-low-clean.jsonl`,
`sd-3m-low.jsonl`, `smoke-4m.log`, `hil-{4m,3m}.log`, each board's rate-specific
log, GPIO control logs and image manifests. These passes show that low TX slew
can support the tested faster rates and SD writes together. Neither trial is
a clean functional acceptance or a full-load/long-soak pass.

Restore the saved normal 2 Mbaud pair and repeat load/play, pattern persistence
and the repeated-load setup. The first two pass; the same browser overflow
appears for the second sample, so stop the control with fixture cleanup
(`hil-2m-control.log`). This reproduces the defect on the existing non-profiling
baseline; the faster baud is not necessary to trigger it. Select 4 Mbaud with
low TX slew as the requested operating rate, retain low slew through 3 Mbaud
as well, and keep reply queue overflow explicitly open in the roadmap.

Final normal images disable the experiment profiling. Both boot readbacks are
exactly 4000000 baud, and SWD verifies low TX slew without a register override.
Daisy application readback while halted matches its binary byte-for-byte
(`final-readback-halted.log`); discard the earlier nonmatching live QSPI debug
read. Restart after verification before testing. The final pair passes an
8 MiB recorder-shaped write/readback in 26290 ms with one resident voice
active before and after, zero sampled underruns/console drops and no retained
SD fault (`final-resident.json`). That elapsed time includes writing, reading,
verification and file lifecycle; it is not raw read throughput. Cleanup leaves
zero voices and resident samples. This is a one-voice check, not full-load or
listening acceptance.

The final normal frontend load/bind/play smoke test passes
(`smoke-final-4m.log`), both normal firmware builds pass, and all three host
test suites pass (`host-tests.log`). Leave the matched normal 4 Mbaud pair
flashed; retain the saved 2 Mbaud images for paired rollback.

Final normal application SHA-256:

- Daisy: `3980b4484e280fb088820debf1d3e052dd11ee3763f64346441e19f40dbc0c6d`.
- ESP32: `df119c731c5ece100cb4099205108c0447ae90c645d7cb52a72f6c5a83614785`.

**Remaining:** isolate card/socket/wiring integrity and the reproduced wider-bus
write failure; successful reads alone do not prove write stability. Measure
sustained WAV streaming and write soak with negotiated clocks. Cancellation,
replacement, interruption, active-playback formatting and WAV/Instrument
reboot recovery remain unrun; the full HV-001/phase gate stays open.

- [ ] **001a — Cancel:** open Settings → Storage → Format Card. Confirm the
  warning **ALL CARD DATA WILL BE LOST** and both Cancel / Erase all data are
  legible and usable. Cancel, then repeat and leave the page. Original files
  remain readable; neither action formats the card.
- [ ] **001b — Expiry/replacement:** wait over 60 seconds before confirming;
  separately replace the card during confirmation. Both stale confirmations
  must fail without erasing either card. A fresh confirmation is required.
- [ ] **001c — Format:** explicitly confirm on the test card while audition or
  sequencing is active. Playback stops safely; the page shows progress and
  eventually success. Old files are gone. Verify every directory in
  [card_layout.hpp](../firmware/daisy/src/storage/card_layout.hpp) exists.
  Retain the `SD format:` serial lines; on failure record the first failing
  stage, FatFs result and HAL error before attempting recovery.
- [ ] **001d — Resume/reboot:** copy a known WAV to the new card, browse and
  audition it, save an Instrument and Pattern, then reboot and reload both.
  Audio, link, UI and saves recover; no stale browser entries remain.
- [ ] **001e — No automatic erase:** boot with an unformatted/unsupported test
  card and try with no card inserted. A mount failure must not format anything;
  the page reports failure/not-ready rather than success.
- [ ] **001f — Interrupted result:** using only the disposable card, interrupt
  the link or restart the backend after confirmation. Reconnection must never
  replay erasure or claim success without a known result. Inspect/remount the
  card; if needed, recover through a fresh explicit format. An interrupted
  format is not expected to preserve card contents.

## HV-002 — Save free-space checks

**Introduced:** `954bbd7`. **Gate:** [Phase 2 card storage](roadmap.md#composition-and-performance-workflows).
**Setup:** backed-up near-full card with existing Instrument, Pattern and CV
calibration files; known playable samples; logs. Admission behavior is defined
in [architecture.md](architecture.md#card-saves-and-formatting-as-built).

- [ ] **002a — Instrument/Pattern:** attempt new-copy saves without enough
  space for the complete file plus directory headroom. Each reports insufficient
  space and creates no published file; existing files, playable Track and
  working Pattern remain intact.
- [ ] **002b — Calibration:** attempt calibration persistence on the full card.
  Logs report failure and the existing calibration file remains byte-identical.
  The runtime calibration response alone does not prove persistence.
- [ ] **002c — Query failure:** with the card absent/unreadable before saving,
  all three save paths fail rather than claiming success. Reinsert a readable
  card and confirm existing files still load. Do not pull the card mid-write
  for this check; that tests a different failure boundary.
- [ ] **002d — Recovery:** free enough space and repeat successful saves. Reboot
  and reload to verify persistence. Capture any delay from the first free-space
  query, UI/link recovery and resident-note stability; streamed audition stops
  for saves by design.

## HV-003 — Instrument save and recall admission

*Note (2026-10-08): the oscillator-2, oscillator-mix and Wavetable steps in this entry are retired by Stage 1 of [the Voice/Preset roadmap](voice-preset-roadmap.md) (single-oscillator Instrument); the original acceptance history is kept below.*

**Introduced:** `8fbb712`. **Gate:** [Instrument save admission](roadmap.md#composition-and-performance-workflows).
**Setup:** the bench's 49,250,304-byte direct-loaded PCM fixture, an admitted
smaller WAV, and sufficient card space so capacity does not mask admission.

- [ ] **003a — Rejected dependency:** direct-load the large fixture, make an
  Instrument edit, and try Save copy. It reports unsupported sample, creates
  no WXI, and preserves the playable Track and Revert point.
- [ ] **003b — Admitted dependency:** save an Instrument using the smaller WAV,
  reboot and reload. The Instrument sounds and its saved settings are restored.
- [ ] **003c — Both oscillators:** repeat rejection with the unsuitable sample
  only in oscillator 2. Its dependency must also prevent publishing a WXI.

## HV-004 — Stereo and Mono physical checks

**Gate:** [stereo/Mono follow-up](roadmap.md#composition-and-performance-workflows).
**Setup:** stereo fixture with clearly different left/right content, stereo
listening/recording path and physical panel. Existing automated evidence is in
the [stereo capture log](callback-performance-log.md#stereo-channel-verification--2026-09-16).

- [x] **004a — Switching:** user reported stereo/mono voice switching working
  on 2026-09-16. Exact image/setup and a recording were not supplied; this
  records that observation without closing the wider gate.
- [ ] **004b — Listen:** verify independent left/right content, Mono downmix,
  Project pan/balance and manual mute across Solo by ear. Digital meter checks
  alone do not establish the audible result.
- [ ] **004c — Physical controls:** exercise held-note/next-note Mono changes,
  Apply/Revert and WXI save/reload through the panel. Verify controls remain
  legible, responsive and consistent with the heard result.

Matched timing comparisons and the full-duration workload belong to HV-005;
the already recorded ten-minute captures do not satisfy the one-hour gate.

## HV-005 — Phase 2 timing and soak gate

**2026-10-13 fixture correction:** the default full-channel benchmark wrote pad
triggers for keyboard Voices. The earlier loaded Pattern/Beads runs on this date
measured live/arp-driven audio, edits, publication and storage, but not the
claimed sequencer retrigger pressure. Their numbers remain valid for that
narrower scope. The corrected fixture uses note lanes and requires fresh loaded
qualification; see the [correction and evidence](callback-performance-log.md#fixture-correction-and-sequencer-driven-qualification).

- [ ] **005-stop — Stop without row readiness:** On identified paired images,
  start a Pattern, delay/drop row readbacks and change Track/step windows.
  Press Stop in Grid and Locks while the rows remain unreadable. Repeat with
  MIDI clock, recording and concurrent SD/UI pressure. Stop must stop transport
  and generated groups without changing backend tempo, clock source, record
  mode or quantize. Play/Arm still requires confirmed rows; no stuck notes or
  late generated-note bursts are acceptable. Host page/transport regressions
  pass separately; physical timing, listening and soak remain open.

- [ ] **Resident loading liveness (2026-09-22):** On matched images, loop a
  Pattern and hold a gated keyboard note while loading a large admitted WAV.
  Release/repress the note, move controls and send MIDI clock throughout the
  load; verify bounded delivery, continued heartbeat and no RX overflow or
  stuck notes. Attempt another load, recording, save and audition while busy:
  they must leave the active load intact. Remove the card during payload I/O,
  verify no partial Pool entry/allocation leak, then reinsert and explicitly
  retry. Capture maximum foreground pass duration, UART overflow counts and
  callback DWT peaks under the same workload before/after. Host job tests pass
  separately; no device latency, SD recovery or capacity acceptance is implied.

  **8 KiB follow-up, 2026-09-25:** increase the resident loader's per-pass
  payload budget from 4 KiB to 8 KiB, retaining one read/copy per foreground
  pass and private PCM until completion. On the same card, 25 MHz/four-bit SD,
  driver mode 0 and 4 Mbaud UART with low TX slew, the 49,250,304-byte PCM
  payload in `/03 Lips of Ashes.wav` loads in **13.099 s** on the running
  4 KiB image, then **8.918 s / 8.876 s** on the 8 KiB image. These are
  firmware whole-load times, about 32% shorter in this small comparison;
  they are not individual read or input-latency measurements. Unload between
  trials so each load reads the payload again. All three checkpoints have
  no retained SD fault, zero sampled underruns and no active voices.

  The Daisy build, all 895 Daisy host tests and the final two-board
  load/bind/play smoke test pass. Existing host tests verify three payload
  passes for 20,000 bytes, with a larger scratch buffer to exercise the read
  cap, and cancellation at every pre-publication boundary. The flashed Daisy
  binary matches halted SWD readback byte-for-byte; SHA-256:
  `c842a3ecd0fe351d464c44563651b658613b63cb05efa1b9d77f9c708fb09adf`.
  The baseline Daisy hash is
  `3980b4484e280fb088820debf1d3e052dd11ee3763f64346441e19f40dbc0c6d`;
  unchanged frontend hash is
  `df119c731c5ece100cb4099205108c0447ae90c645d7cb52a72f6c5a83614785`.
  Evidence: `logs/sd-load-4k-baseline.json`, `sd-load-8k-{timing.json,times.log,tests.log,smoke.log,verify.log}`
  under `logs/`. Maximum foreground duration, loaded note-off/control/MIDI
  latency, listening and interruption/recovery checks above remain open.

- [ ] **Probability regression (2026-09-22):** Capture repeated 25/50/75%
  steps over a long run and compare hit rates to their settings. Verify seeded
  restart repeatability and collect matched before/after DWT peaks for the
  probability workload. Host distribution tests do not close device timing.

- [ ] **Retrigger edit regression (2026-09-22):** Loop a retriggered drum step
  while editing another Track. Capture both repeats at their original offsets;
  then mute the source row, switch it melodic, and move its next boundary
  earlier. Verify cancellation/clipping, no late repeats after Pattern launch,
  and matched before/after callback DWT peaks. This check is unrun.

**Gate:** [Phase 2](roadmap.md#phase-2--groovebox-core-sequencer-and-pads).
**Setup:** profiled images with recorded identities, current benchmark fixture,
logs and timing capture equipment. Use the existing
[stereo workload instructions](testing_guide.md#stereo-channels-and-project-mixing)
and [performance acceptance policy](performance_monitoring.md).

- [ ] **005a — Timing:** capture the four-Track sequencer's sample-offset timing
  and edit boundaries on hardware; compare measured results to the canonical
  sequencer gate and retain traces.
- [x] **005b — Capacity/soak:** run the full channel-budget workload with
  streaming audition, modulation and Pattern save/load for one hour. Record
  worst-case callback headroom, underruns, queue drops and file errors. Require
  zero underruns and the performance guide's acceptance decision; retain the
  tested mix and duration rather than generalizing to untested configurations.
- [ ] **005c — Matched comparison:** capture the requested before/after stereo
  renderer comparison with equivalent workload/build conditions and image
  attribution in the callback performance log.
- [ ] **005d — Pattern pointer publication (2026-10-13):** use identified normal
  and detail-profiling images. Run `scripts/bench_pattern_swap.py`, then the HIL
  sequencer grid/Track and Pattern-file suites. Exercise queued launches with
  outgoing edits and Stop cancellation; immediately edit hidden steps/locks and
  record notes after each replacement, capture/save/reload, and exit a Song.
  Require exact readback, unchanged sample-offset triggers and release behavior,
  no buffer corruption after foreground reuse, and reduced launch `seq_commit`
  cost against the recorded whole-copy baseline. Measure first-edit row refresh
  and the prepared Song-exit handoff under full MIDI/SD load, retaining the
  historical full-copy comparison. Complete
  physical output/listening and the one-hour mixed-channel gate separately.
  RT1176 must repeat these measurements; Daisy results do not qualify that target.
- [ ] **005e — Beads-inspired DSP qualification (2026-10-13):** compare identified
  baseline and candidate QSPI `-O2` images under the same eight-Mono loaded
  workload, then run the complete mixed-channel one-hour workload. Include
  moving modulation, locks, MIDI bursts, arp, streamed audition, recording and
  Pattern publication/first edits; exercise Song exit separately. Require no
  missing profiling windows, zero stream underruns/drops and the performance
  guide's acceptance decision. Run modulation/renderer host and sanitizer
  regressions, selected two-board sequencing/modulation/playback HIL, and
  independent output continuity. Keep numerical accuracy, listening and physical
  MIDI/IRQ latency as distinct checks. Retain rejected trials and historical
  pressure findings. Repeat placement, numerical and timing qualification on
  RT1176 rather than scaling Daisy results.

**2026-10-18 — 005e preparation screens, partial:** retain envelope-rate reuse
after two 180-second requested production workloads at 48 frames / 1 kHz.
Baseline profile `5b6f21f5…` peaks at **66.1585% / 65.0206%**; envelope-only
`ad9e165f…` at **60.2969% / 60.2031%**, with only about 0.08–0.11 percentage
point mean savings. The separate fade cache `6e2c8771…` peaks at **65.2256%**
and is not retained. All five screens have zero observed callback overruns,
stream underruns/drops or missing timing windows. The original and retained
trees each pass 1,201 host tests; focused sanitizer and exact-render comparisons
pass, including active-crossfade fade clamping. See the
[workload, images, measurements and limitations](callback-performance-log.md#2026-10-18--envelope-and-region-fade-preparation-trials).
Retained normal image `d948f9fc…` was deployed on 2026-10-18 with exact SWD
readback, both consoles/UART Pool readback, a complete non-silent/unclipped
five-second SSL capture and note release verified. Evidence is in
`logs/dsp-prep-20261018/restoration.json` and its audio sidecars.
Keep 005e open for the complete mixed-channel soak, independent output
continuity on the retained bundle, physical timing/listening and RT1176 checks.
Short screens do not replace historical high-pressure findings or Phase 2 gates.


**2026-10-18 — 005e filter/LUT screens, partial:** three independent 180-second
requested ladder workloads at 48 frames / 1 kHz compare the retained envelope
baseline `ad9e165f…` (**32.0365% mean / 60.1385% peak**), exact cutoff caching
`202c481a…` (**32.2523% / 60.1896%**) and CMSIS q31 saturation interpolation
`a7c7db43…` (**36.9202% / 70.5779%**). Neither trial is retained. Across 550,000
inner callbacks there are zero deadline overruns, missing timing windows or
sampled stream underruns/drops; the LUT has one >=70% callback. Cache exact-output
and sanitizer checks pass. LUT numerical checks pass their bounded-error and
finite-output assertions, but marginal-resonance decay changes and a tiny
quantization dead zone remain; no listening equivalence is claimed. See the
[setup, image identities, numerical limits and evidence](callback-performance-log.md#2026-10-18--ladder-cutoff-cache-and-saturation-lut-trials).
Normal image `d948f9fc…` is restored with exact SWD readback, both consoles,
UART Pool/Init_Saw readback, note release and a complete non-silent/unclipped
five-second SSL capture verified on 2026-10-18. Evidence is in
`logs/filter-lut-20261018/restoration.json`; no experimental firmware remains.
Keep 005e and all physical/soak/capacity gates open.

- [ ] **005f — Prepared Song-exit ownership handoff (2026-10-15):** use identified
  baseline/candidate QSPI profiling images with detail OFF and the corrected
  eight-Mono loaded Song benchmark for at least ten minutes each. Exercise
  MIDI bursts, modulation, recording, streamed audition and Pattern files;
  retain complete inner/outer windows, threshold counts, underruns and drops.
  Compare matched detailed traces separately. On normal firmware exercise two
  distinct sections, natural completion, local Stop, Play/Continue exits and
  immediately queued edits, then Project replacement. Require the last section's
  hidden steps to survive, no early Project release and no callback bulk copy.
  Delayed/stale preparation must stop scheduling while preserving the ordered
  command suffix; measure physical fallback restart latency under foreground
  contention separately. Capture independent output, retain analyzer limits,
  and restore the identified normal firmware. Host/sanitizer tests cover ownership
  interleavings; they do not close physical MIDI, listening or RT1176 acceptance.

- [x] **005g — Distinct resident working sets (2026-10-15):** extend 005b/005f
  using `bench_stereo_channels.py --sample-per-track PATH` once per active
  Track. Require canonical distinct source paths, unique resident Pool IDs,
  matching audition header IDs, PCM16 stereo format and verified loop bounds
  before timing. Use identified QSPI detail-OFF firmware. Run loaded eight-Mono
  Song exits for at least ten minutes, then the complete mixed-channel soak for
  at least one hour, with each of the five channel mixes held at least ten
  minutes. Retain per-asset metadata/regions, arena/heap snapshots, transition
  offsets, full raw callback windows and threshold counts, stream underruns,
  console drops, file results and recording clips/errors. Apply the unchanged
  performance thresholds; passing a functional harness is not capacity evidence.
  Restore the identified normal firmware and keep physical timing/listening,
  foreground-stall restart latency and RT1176 qualification separate.

**2026-10-15 — 005g PASS for the recorded fixture:** retained profile image
`5b6f21f5…`, firmware source `970699db`, unchanged frontend `583b806b…` and
benchmark hash `631280ef…` use eight distinct stereo PCM16 sources, unique Pool
IDs and verified 44,100-frame loop regions. Resident PCM totals 5,294,892 bytes;
loop regions total 1,411,200 bytes. The **620.045-second** eight-Mono loaded Song
run completes 41 exits, ten file cycles and 381 MIDI bursts, with **58.4054%**
peak and 29.9427% mean callback cost. The **3,665.634-second** mixed-channel soak
completes 61 file cycles and all five channel mixes with nominal 610-second
holds, then repeats eight Mono: **48.6198%** peak and 27.0054% mean. All 858
complete inner windows / 4,290,000 callbacks across both runs have zero >=70%,
>=80%, >=90% and overrun counts. Inner/outer reports have no gaps; sampled stream
underruns and console drops are zero. Both initial 960,000-frame internal
recordings have zero errors/clips. Arena and heap snapshots show no growth or
allocation failures. Normal image `bf98fc5f…` was restored and both boards
reported ready. See the
[fixture, exact identities, intervals and raw evidence](callback-performance-log.md#2026-10-15--distinct-resident-working-set-qualification).
This closes 005g for the specified workloads; historical deadline findings,
independent output for this fixture, physical timing/listening, fallback restart
latency, full Phase 2 acceptance and RT1176 qualification remain open.

**2026-10-15 — 005f timing/ownership partial:** matched 620-second loaded Song
runs on baseline profile `9a75f0d6…` and candidate profile `5b6f21f5…`, with
unchanged frontend `583b806b…`, complete 41 exits each. Peak callback cost falls
from **91.7725% to 62.4802%**; mean rises from 140,448 to 141,848 cycles
(**1.00%**). Candidate's 124 complete inner windows / 620,000 callbacks have no
>=70% crossings, overruns or missing reports; sampled stream underruns and
console drops are zero. Both initial 960,000-frame internal recordings have
zero errors/clips. Separate five-exit detailed runs reduce the median observed
`song_exit` total from 170,952 to 13,140 cycles; detail traces do not qualify
capacity. All 1,192 Daisy host tests, 104 focused ASan/UBSan tests and six image
variants pass. Pointer-identity regression fails against unchanged baseline
headers and passes with the candidate. On normal candidate `bf98fc5f…`, all
15 selected two-board HIL tests pass, including four Song-exit modes, immediate
edits, hidden-step preservation and Project replacement. The initial new test's
invalid editable-during-Song assumption and cleanup were corrected without a
firmware change; its failed/interrupted log is retained. The candidate output
probe `2d855319…` passes 15-second idle acquisition and a 90-second loaded Song
capture on verified SSL physical input 2 at the unchanged 0.82 threshold:
179,597 loaded fine windows, minimum correlation 0.842329, zero coarse bad
windows or suspect events, exact frame count and zero captured clips. This
retains the probe's eight-frame blind spot and does not test listening quality.
Normal image `bf98fc5f…` was restored afterward and both boards reported ready.
Full identities, workload bounds and raw evidence are in the
[prepared-handoff performance record](callback-performance-log.md#2026-10-15--prepared-song-exit-ownership-handoff).
The shared-PCM recipe clears its measured callback threshold; distinct working
sets, physical MIDI/IRQ and fallback restart latency, listening, the broader
phase gate and RT1176 requalification remain open.

**2026-10-13 — 005b corrected-fixture PASS / 005e partial:** the retained
q31-table-only profiling image
`9a75f0d60cafcce085527bf57199f9b71a498f14c490974638ff4ea84048690b`
with unchanged frontend
`583b806b9e9e64e3c86c60531e04d10fd462623dc452094aaa43b63fd99bda19`
completes 3,669.881 seconds across all five stereo/Mono mixes and repeated
transitions, with 61 successful Pattern save/load cycles. Mean callback cost
is 126,007 cycles, peak 236,106 cycles / 49.1888% (**COMFORTABLE**). All 734
inner windows / 3,670,000 callbacks are present, with zero >=70% samples,
missing reports or overruns; sampled stream underruns
and console drops remain zero. The initial 960,000-frame internal recording
has zero errors and zero clips. The corrected fixed-Mono MIDI/arp/publication
screen separately measures 143,720 mean cycles and a 61.3996% peak (**STAY**),
with 625,000 complete inner samples, zero thresholds/gaps, 61 launches and ten
file cycles. Mean cost improves 0.95–0.97% against controls; no sustained peak
gain is established. The extra Mono-reader specialization is not retained.

This closes 005b only for the identified shared-PCM recipe. Independent output
continuity, listening, physical MIDI/IRQ timing, distinct working sets and
historical high-pressure cases remain separate. Full Phase 2 capacity is not
accepted. See the [full comparison and limits](callback-performance-log.md#retained-table-only-comparison)
and [soak evidence](callback-performance-log.md#corrected-fixture-one-hour-mixed-channel-soak).
Raw soak: `logs/stereo-0-ladder-20261013-231252.{json,log}`; commands, hashes and
summaries: `logs/beads-dsp-20261013/`.

**2026-10-13 — 005d/e loaded Song exit: capacity FAIL / functional PASS:**
The retained profiling candidate above reaches **439,891 cycles / 91.6440%**
in 90.394 seconds; the unchanged baseline
`5a348d228fd40499fd9952b5960a51ba4bc1469b30df49af7ec316be5d31f4cf`
reaches **441,886 cycles / 92.0596%** in 90.634 seconds. Both have detail OFF,
five confirmed exits, one file cycle, 56 MIDI bursts, zero sampled stream
underruns/drops and no missing reports. Candidate/baseline inner counts are
90,000/95,000, each with five >=70%, five >=80%, three >=90% and zero overruns.
The normal-firmware risk predates the table change. The candidate recording
has three clips; baseline has zero. Neither this short screen nor the passing
mixed-channel soak closes Song-exit capacity or listening acceptance.

Detail traces attribute 167,462–173,487 cycles to the remaining Song-exit owned
copy in selected peak blocks. First-edit row-refresh totals reach 13,644 cycles
in the separate Pattern screen. The normal retained image
`39e0a7aac4e39949c98cb480d40112aa50ecb8c342da974428c0de5a66bda238`
passes all **36 selected two-board HIL tests** in 628.56 seconds (zero skips),
covering sequencing, Pattern files, modulation, stereo/Mono admission,
oscillators and sample editing. Host verification separately passes 1,187
Daisy tests and 204 focused sanitizer tests; all six firmware variants build.

Evidence: [Song confirmation](callback-performance-log.md#loaded-pattern-and-song-attribution),
`logs/stereo-0-ladder-20261014-{001536,001745,003231,003537}.{json,log}` and
`logs/beads-dsp-20261013/hil.{log,xml}`. The required follow-up is a prepared
owned Song-exit handoff with unchanged Project lifetime/edit semantics, then
renewed detail-OFF timing and physical output qualification. HV-005d/e remain
open; RT1176 must repeat the ownership, placement and timing qualification.

**2026-10-13 — 005d/e independent output check: selected captures PASS:**
Output-probe image
`dd077c1373d34d70ee4906768be508b2e0857fa61aaf3229d15dedc7c9bae9a9`
with the unchanged frontend above passes a 15-second idle control and separate
90-second SSL physical captures during loaded Pattern and Song workloads.
Input 2 carries the known final-output probe. All captures contain the exact
requested frames, zero ALSA errors and zero clipped ADC samples. At the existing
0.82 correlation threshold, there are no suspect events or bad coarse windows;
minimum fine correlations are 0.849667, 0.837182 and 0.838701 respectively.
The initial input-1 identification failure is preserved; input 2 passed on that
same capture and on a fresh idle control. See the
[physical evidence and limits](callback-performance-log.md#retained-image-physical-output-continuity).
These short probe captures do not qualify rendered-audio quality, the known
eight-frame analyzer blind spot, physical MIDI/IRQ timing or Song-exit capacity.
HV-005d/e remain open. Normal image `39e0a7aa…` was restored and both boards
confirmed ready after the checks.

**2026-10-13 — 005d partial / PASS:** the identified detail images and matched
light-load workload in the [callback log](callback-performance-log.md#2026-10-13--owned-pointer-pattern-publication)
confirmed 40/40 launches on each image. Median commit cost in recorded peak
blocks fell from 63,057 to 8,208 cycles; launch-window peak callback maximum fell
from 19.7723% to 7.4510%. Both runs supplied 115,000 inner callback samples with
zero >=70% or over-budget samples. Normal candidate Daisy SHA-256
`a6c19edd89f07315b9ea2db78649514ab9a538c55b8a29afd59379fe8a682bf4`
and unchanged frontend
`583b806b9e9e64e3c86c60531e04d10fd462623dc452094aaa43b63fd99bda19`
passed all eight selected grid, Track, solo and Pattern-file HIL tests in
104.13 seconds. These include hidden-step persistence and save/load with
streamed audition. Evidence: `logs/pattern-pointer-20261013/hil.{log,xml}` and
the callback-log artifacts. The normal image remains installed. The initial HIL
invocation ran before USB re-enumeration and skipped all eight; it is preserved
as `hil-before-usb-ready.{log,xml}` and is not counted as validation. Host and
sanitizer checks separately passed 78 transport/exchange/Song tests and 22
Project/Pattern/Song storage tests. First-edit and Song-exit timing under full
MIDI/SD load, physical output/listening and the one-hour gate remain unrun.

**2026-10-13 — 005d loaded screen / PASS, gate remains partial:** the
[full-load Pattern run](callback-performance-log.md#2026-10-13--full-load-pattern-launches-after-pointer-publication)
completed 621.196 seconds with eight Mono voices, ladder/modulation/locks,
MIDI bursts/expression, arpeggiator, streaming, 20 seconds of internal recording,
61 confirmed Pattern launches plus immediate step/row edits, and ten Pattern
save/load cycles. Maximum callback was 266,733 cycles (55.5694%), weighted mean
146,393 cycles (30.4985%); 620,000 inner samples had no >=70% blocks, overruns or
missing windows. Sampled stream underruns and console drops were zero. Image
identities, exact fixture, recording checks and raw evidence are in the linked
entry; normal firmware was restored. This exercises first-edit work under load
without isolating its stage cost. Song-exit timing, independent physical output,
distinct large resident assets, alternate channel mixes and the one-hour gate
remain open. Preserve the historical higher-load findings.

**2026-10-13 — 005d matched loaded comparison / timing PASS, gate remains partial:**
the immediate pre-change image and pointer-update image ran the same fixed
eight-Mono workload in baseline/candidate/baseline order, each for more than
620 seconds. Peaks were **56.1569% / 54.6429% / 56.4008%**; weighted averages
were **31.0781% / 30.5094% / 31.0617%**. All three completed 61 launches with
immediate step/row edits and ten file cycles, with zero sampled stream underruns
or console drops. Each had 620,000 inner samples, zero >=70% or over-budget
blocks, and no missing outer/inner windows. The earlier 55.5694% candidate peak
is retained: the loaded benefit is modest and variable, distinct from the 87%
light-load commit-stage reduction. See the
[matched comparison](callback-performance-log.md#2026-10-13--matched-loaded-pattern-publication-comparison)
for exact fixtures, image identities, commands and raw evidence. All three
20-second recordings completed without recording/capture errors; the baseline
repeat reported one clipped sample (other runs zero), so clean-output/listening
acceptance is not claimed. Normal firmware was restored and both boards
answered. Song exit, isolated first-edit costs, mixed-channel soak, distinct
large resident assets and physical timing/listening remain open, as do the
historical higher-load findings and fresh RT1176 qualification.

**2026-09-20 — 005b partial / REVIEW:** The full channel-budget workload ran
for 3,667.23 seconds with all five stereo/Mono mixes, live transitions and 61
Pattern save/load cycles. Stream underruns and sampled console RX drops stayed
zero. The callback averaged 31.17%, but the final mix-change/file-cycle window
peaked at 74.5896%, so the capacity acceptance requirement remains open.
See [the exact workloads, images and captures](callback-performance-log.md#full-channel-soak-and-transition-peak--2026-09-20).
This is digital state/DWT evidence; physical MIDI, panel and listening checks
are not covered, and console RX drops are not a musical-note queue counter.

The complete Phase 2 gate also depends on unfinished MIDI clock, panel and
session-persistence work listed in the roadmap. Passing these checks alone
does not close it; add their runnable entries as those implementations arrive.

## HV-006 — Mixer controls and master

- [ ] **Track pan regression (2026-09-22):** Hold a keyboard note, move Play pan,
  then trigger more notes and a sequenced step. Held/new notes must agree;
  another Track and sample preview must stay unchanged, and a step pan lock
  must override the Track adjustment. Include noncentral zone/Instrument pan
  and capture matched before/after DWT peaks. Physical/listening and timing
  results are not yet recorded.

**Status:** Open — host/compile checks only. No physical results recorded.
**Gate:** [Mixer v1](features/output-routing-and-mixer.md),
[Phase 2 timing](roadmap.md). Introduced by the audible master/readback change.
**Setup:** Matching ESP32/Daisy images, stereo sustained sample, mono sample,
headphones and scope/audio capture; DWT and underrun telemetry available.

- [ ] Open Mixer from the menu and panel jump key. Check all eight strips plus
  master fit without overlap, fader and mute/solo targets work at panel edges,
  Tracks 9–16 page correctly, and encoder focus matches touch selection.
  Switching to/from Project and Sequencer preserves the selected Track and
  Solo. Manual mute remains set after Solo moves or clears.
- [ ] Confirm controls show external edits, are disabled after link loss/stale
  replies, and recover on reconnect. Reopen repeatedly during playback; record
  UI stack/heap headroom and redraw cost. Steady targets cause no continuous
  strip redraw.
- [ ] Play a short transient on Tracks 1 and 16 and a right-only stereo sample.
  Check the matching peak bars, gain/pan/mute effects and page switching.
  Master gain changes the master meters while Track activity remains pre-master.
  Open/close Mixer while counting 0x79 packets: approximately 25 Hz when open,
  zero after exit; unplug/reboot the frontend and verify the lease stops sends
  within three seconds. Stale UI bars clear rather than freezing.
- [ ] Repeat the DWT comparison below with meter capture both on and off.
  Record the added cost at the supported maximum mono/stereo voice workload.
- [ ] While voices and browser audition play, sweep master from silence to
  unity to +6 dB. Both sides follow; unity preserves the prior level and zero
  becomes silent after 5 ms. Meter levels follow the post-master output.
- [ ] Repeat fast reversals and identical repeated commands; scope confirms
  continuous ramps without resets or hard gain jumps. Verify legacy volume
  controls and mixer master read back the same accepted target.
- [ ] Compare DWT callback/control timing against the preceding image under
  the same maximum-voice/filter/modulation workload. Record average, p95 and
  maximum cycles, load, image identities and underrun counts; remain within
  the callback budget. Complete HV-005's separate soak gate.

**Blocker:** Hardware session pending. Record date, image hashes, measurements
and capture/log evidence here; do not infer physical success from host tests.

## HV-007 — Project save, load and recovery

**Introduced:** Project session transaction and Project files UI.
**Gate:** [Phase 2 persistence](roadmap.md#phase-2--groovebox-core-sequencer-and-pads),
[Project persistence](features/project-persistence.md).
**Setup:** Two boards, an admitted mono/stereo sample kit, a disposable or
backed-up card with spare capacity, serial logs and audio/DWT capture tools.
Use distinct Project names for each run; WAV dependencies stay at their card
paths. Preserve earlier files when testing failure/recovery.

- [ ] Build a session with multiple Tracks, edited filter/envelopes/Mono,
  MIDI routing, Track level/pan/manual mutes, master gain, tempo/input settings,
  groove, hidden steps and locks. Edit a referenced sample's trim/loop, gain,
  fades and channel mode. Save copy from Project > Project files.
  **Pass:** Resident playback continues, UI remains responsive, success occurs
  only after the new `.wxp` and all referenced WXI copies exist. Solo and live
  editor Revert state remain unchanged by Save.
- [ ] Cancel both Load and New confirmations, then confirm New and Load the
  saved name. Repeat after rebooting both boards.
  **Pass:** Cancel changes nothing; New starts empty/stopped; recall restores
  the saved audible settings, hidden steps and metadata. Manual mutes return,
  Solo clears and playback stays stopped until explicitly started.
- [ ] Keep an existing Project and attempt another copy under the same name;
  then use a nearly full card and an abandoned same-name asset directory.
  **Pass:** Clear failure, no overwritten files or current-session changes.
  Free space/use a new name and verify a successful retry.
- [ ] Remove a later Track's WXI/WAV dependency, change a WAV's dimensions,
  and repeat with too little free sample RAM to stage the whole session.
  **Pass:** Load fails before replacement, all old Tracks/PCM/edits/mutes remain
  usable, memory returns to the pre-job level and playback is left stopped.
- [ ] On the disposable card, interrupt power during Instrument-copy writing,
  Project writing and publication; reboot and load the previous Project.
  **Pass:** The earlier Project still loads. Incomplete new files never install
  partial state; orphan files are reported/preserved and are not overwritten.
  Record the interruption point and card/filesystem state for each case.
- [ ] Run a long load, leave/re-enter Project files and disconnect/reconnect
  the frontend link. **Pass:** Status polling never repeats a mutation,
  stale readback disables actions and a completed Load/New clears stale Solo
  and Sample editor metadata when returning to Mixer/Sequencer/Sample views.
- [ ] Measure DWT callback/control average, p95 and maximum cycles against the
  preceding image while saving resident playback and while recalling large
  Projects. Record foreground responsiveness during document construction,
  UART errors/queue pressure, peak RAM usage and underruns. **Pass:** No audio
  underruns and timing satisfies the performance policy; complete HV-005's
  separate soak gate. Do not infer timing from host test duration.
- [ ] Restore saved Bank selections and inject dependency failures using
  **HV-016j** below. Project success must publish the matching Bank index.

**Blocker/result:** Physical session not run. Record tested image identities,
date and evidence below; no reboot/durability/timing result is implied by the
host integration and widget tests.

### Save/load HIL — 2026-09-17

**Partial pass:** Four tests passed in 95.35 s on both boards (UTC transcript
2026-09-18 03:03:46). Project Save/New/Load restored Track MIDI/level/pan/mute,
master gain, tempo, swing, hidden step note/velocity/probability and LFO
0.01 Hz with 3/16 Sync. Cancelled Load/New, duplicate Save and missing-file
Load preserved the tested state. Standalone Pattern recall retained session
tempo and Track bindings; resident held playback continued while streaming
audition stopped. WXI recall preserved both LFOs, including 100 Hz, and the
Instrument UI preview/Apply/Revert/save workflow passed.

The initial run found an LFO-tab hang: Rate attempted to update a null unit
label. Updating the existing tile description fixed it; all four tests were
rerun together successfully. These are console/readback observations, not
analog-output, reboot, power-loss, near-full-card or callback timing results.
UART TX queue overflow messages occurred during the bench work; this run does
not establish a transport/soak pass. All broader checklist items remain open.

**Images:** Daisy persistent QSPI at `ef0995a2fde88d7eae3f92bd50c807cce9074e73`,
SHA-256 `6c9649364bd0a93e4fafb8f0b5a1acb4c2536b968232269563af64262013bad4`;
ESP32 from that revision plus the LFO tile-description fix,
SHA-256 `9c52b3d91de0af08ebd851b47cd6372ed5e482d22343407746ee657f2d934ab7`.
**Evidence:** local `logs/save-load-hil.xml`, `logs/save-load-hil-result.txt`
and `logs/hil-20260918-030346.log`. Reproduce with the
[save/load HIL command](testing_guide.md#project-pattern-and-voice-saveload).

## HV-008 — Project Pattern management

**Status:** Pending hardware verification. Host/compile checks do not close this gate.
**Design:** [Pattern management](features/pattern-management.md), roadmap Phase 2.
**Introduced by:** stopped Project Pattern slot workflow.

**Setup:** Both updated images, resident Instruments on multiple Tracks, audio
monitoring, a writable card and DWT/render profiling per the performance guide.

- [ ] With sequencing stopped, put notes and locks on Track 16 / Step 64, shorten
  the visible Pattern, then copy active to slot 128. Create slot 2, select it,
  edit it and rename it. Switch among all three; every hidden step, lock and
  label returns, with no change to tempo, MIDI input, Instruments or mixer/Solo.
- [ ] Try Create/Copy on an occupied slot and Select on an empty one. Each fails
  without replacing any Pattern. Try Create/Copy/Rename while playing or
  MIDI-armed: Stop first appears and playback/arming continues until explicitly
  stopped. Launch behavior is covered below.
- [ ] Load a standalone Pattern file into a selected slot, switch away and back,
  then Project Save copy, reboot and Load. Active slot, other slots, labels and
  all step data return. Existing saved copies remain untouched.
- [ ] Disconnect/reconnect the frontend during Copy/Select and navigate away
  during an operation. Completion is recovered through reads, no operation is
  replayed, and no stale response enables a command on the wrong slot.
- [ ] Exercise touchscreen Previous/Next, encoder, naming and all softkeys;
  inspect both UI stack margins. Idle polling and identical replies do not
  cause repeated full-screen refreshes. Verify all controls remain legible.
- [ ] Record matched DWT average/p95/maximum and underruns before/after captures
  and selection with held/releasing voices. Check foreground responsiveness
  during first Project allocation and low-memory refusal. No deadline misses,
  no stopped-voice requirement for held live notes, and no sample corruption.

**Results:** Not run. Record date, both image identities and evidence here.
**Blocker:** Physical boards and measurement session required. Song playback
is not part of this entry yet.

Queued launch follow-up (host-verified, hardware pending):

- [ ] Use Patterns with different lengths/scales and distinguishable downbeats.
  Launch while playing at a tempo whose loop end is inside an audio block.
  Record/inspect the boundary: destination step zero starts on the outgoing
  full-loop grid, without an extra old downbeat or gap. Repeat under MIDI sync.
- [ ] Exercise negative offsets on both step-zero hits and retriggers on the
  outgoing final step. Old events do not cross the boundary; destination
  negative step zero clamps to launch. Held voice tails continue normally.
- [ ] Edit the outgoing Pattern while queued, including hidden locks; launch
  away and back and verify those edits. Send an old scoped edit after the
  switch: it must not modify the destination, even after returning to the same
  slot. Stop/restart cancels, reconnect never replays the launch.
- [ ] Sweep tempo mid-loop and while queued; timing remains continuous.
  Record matched DWT average/p95/max on launch blocks with full voice load,
  not just idle sequencing. Include loop-boundary launches in the soak.

## HV-009 — Song arrangement and playback

**Status:** Pending. No hardware execution recorded for this implementation.
**Design / gate:** [Song sequencing](features/song-sequencing.md),
[Phase 2](roadmap.md#phase-2--groovebox-core-sequencer-and-pads).
**Setup:** Both images from the same commit, two audible Pattern variations,
one short Pattern with a different length/scale, MIDI clock source, test card,
audio recording and DWT/underrun logging per the performance guide.

- **009a — Arrange and recall:** Open Sequencer → Shift → Patterns → Shift →
  Songs. Create/name a Song, change reference/repeats/tempo, insert, remove and
  move sections, including scrolling past section six. Apply and Revert must be
  distinct. Save a Project, reboot and Load; all sections, references, repeats,
  names and tempo must match. Empty references and deleting the last section
  must be refused. Pending operations must not repeat after reconnect.
- **009b — Boundaries:** Play a two-section arrangement at 123 BPM with repeat
  counts 2 and 3, then with unequal lengths/scales and negative micro-offsets /
  retriggers. Record audio: exactly the requested loops sound, the next section
  starts on its grid boundary, and no outgoing next-loop downbeat/retrigger
  crosses it. Voice tails must continue without unintended cuts.
- **009c — Stop, loop and seek:** Play once stops at the final boundary. Loop
  returns to section one. Start at a later selected section, Stop, select another
  and restart. The displayed playing section/repeat must follow audio, separately
  from selected edit row. Song Stop must reopen editing only after callback
  release; ordinary transport restart must exit Song mode into the current Pattern.
- **009d — Ownership and MIDI:** Try grid edits, Pattern launch and Project
  Save/Load during playback; frozen edits and competing storage jobs must be
  refused, while live notes/mixer remain usable. Repeat with MIDI arming,
  Start/Continue and Stop. No unrequested start may occur while waiting for clock.
- **009e — Capacity and rendering:** Use shortest Patterns at maximum tempo,
  dense retriggers/locks and the four-Track gate workload. Record DWT mean/peak,
  over-budget blocks, underruns and output continuity during transitions and
  start/stop. On the panel, compare idle polling, one field edit and section
  changes with RENDER/log-mode sysmon; unchanged polls must not redraw content.
  Run the separate full-duration HV-005 soak. Restore profiling defaults afterward.

**Pass:** Every case above passes with dated paired image identities and evidence.
**Blockers:** Physical boards, audio/MIDI capture and DWT measurements are required;
host and compile results do not close this gate.

## HV-010 — Waveform playback head

**Status:** Pending; no hardware results recorded.
**Design / gate:** [Waveform playback head](features/waveform-playback-head.md),
[Phase 2](roadmap.md#phase-2--groovebox-core-sequencer-and-pads).
**Setup:** Paired images from the same commit, mono and stereo WAVs at 44.1,
48 and 96 kHz, a long sample, overlapping playable notes, disposable test card,
UART diagnostics, audio recording and DWT/RENDER logging. Compare the previous
image under the same supported voice/streaming workload; record image identities.

- [ ] **010a — Position:** Load a sample so its waveform is available. Audition
  it in Browser, Sample Edit and Record preview. Check distinctive transients
  against audible playback, trimmed start/end and a long-file position. The
  line must track consumed audio, not jump ahead with SD reads. Both stereo
  lanes share one line. Unloaded files without waveform data have no line.
- [ ] **010b — Notes and loops:** Play pitched RAM notes and overlapping notes
  of the displayed sample (including a secondary oscillator). The newest
  matching note wins; when it ends, an older still-playing match may resume.
  Test retriggers, stealing and final Stop. Audition overrides matching notes;
  loop gaps hide the line. Check resampled streamed loops at all fixture rates.
- [ ] **010c — Editing:** Zoom/scroll during playback. Off-window positions
  disappear instead of sticking at an edge. Change trim/loop markers and check
  their handles remain distinguishable and touchable. Focus a loop splice:
  neither splice half gets a line; return to the continuous view to resume it.
- [ ] **010d — Lifetime:** Change sample, unload, leave/re-enter the page,
  stop/restart rapidly and interrupt/reconnect UART. No old sample's line may
  appear on the new view. On missing replies the line expires, without
  replaying an old request as an edit or blocking controls.
- [ ] **010e — Budget:** At the maximum supported voice workload with streamed
  audition, run matched DWT captures with the waveform open and closed. Record
  callback mean/p95/peak, over-budget blocks, underruns, UART queue/drops and
  command latency. Profile the panel with RENDER/log-mode sysmon: identical
  replies do not repaint; motion updates the old/new narrow strips. Complete
  the applicable HV-005 soak without underruns, then disable profiling.

**Pass:** All applicable checks pass with dated paired image identities,
recordings/logs and measured callback headroom. Visual tracking is display-rate
feedback, not a sample-accurate audio/visual synchronization promise.
**Blockers:** Physical boards and measurements unavailable in the host run.
Reverse playback and Track/Zone-specific views are not implemented; add their
checks when those features reach their own gate.

## HV-011 — Keypad interrupt and recovery

**Status:** Blocked on physical wiring; no bench results recorded.
**Design / gate:** [Panel controls, stage 2](features/panel-controls.md#keypad-int-implementation-stage-2-2026-09-17),
roadmap 2.P. Record paired firmware identities and wiring revision when running.
**Setup:** TCA8418 matrix and INT wired according to the canonical config headers,
shared touch bus, logic analyzer, serial diagnostics, and a playable test kit.

- [ ] Verify every mapped key and release in Diagnostics → Panel, including
  row/column, Shift, softkeys, transport and pads. Record actual geometry.
- [ ] Scope INT against FIFO service/UI dispatch; record latency under idle,
  busy UI and UART traffic. Roll ten transitions/chords; verify ordering,
  releases, no missing notes and no stuck pads. Compare with INT disabled.
- [ ] Disconnect INT only: safety polling still receives keys. Hold INT low:
  no task spin or touch starvation. Reconnect without false presses.
- [ ] Induce FIFO overflow and queue pressure. The diagnostic counters must
  reflect loss; accepted held keys release, and new normal input recovers.
- [ ] Disconnect the keypad I2C device during held input. Touch and audio must
  continue; no reset/abort, stuck notes or leaked bus ownership. Reconnect and
  verify recovery. Test orderly stop/start and missing-device boot as well.

**Pass:** Correct mapping and transitions, bounded recovery, responsive shared
touch, measured latency and zero audio underruns under the test workload.
Host tests cover register setup, FIFO ordering/ACK race, backpressure, overflow,
I2C failure and bounded draining; they do not establish physical correctness.

## HV-012 — Panel LED output

**Status:** Blocked on wiring; no hardware results recorded.
**Design / gate:** [Panel controls stage 3](features/panel-controls.md#led-output-implementation-stage-3-2026-09-17),
[roadmap 2.P](roadmap.md#2p--panel-controls-and-midi-io-physical-integration).
**Setup:** Temporary TLC5947 chain and LEDs wired from the canonical config
headers, appropriate current-setting resistors/supply and external BLANK pull-up,
logic analyzer/scope, paired firmware image identities, serial console, test kit.
Record wiring revision and images with each dated result.

- [ ] **012a — Startup and map:** Check power-on/reset/bootloader darkness before
  firmware starts, then Diagnostics → Panel → LED walk through every output.
  Record actual channel-to-LED mapping, including unused channels. Test all/off
  and ten-second expiry; leaving Panel restores normal policy immediately.
- [ ] **012b — Policy:** Verify root jumps, defined/disabled/active softkeys,
  sticky Shift, Play latch/held pads and release. On Sequencer check selected
  Track step bits, all four step windows, playing Pattern changes, Stop,
  record mode, offline link and page exit. `STATE`/`LEDS` must agree after service;
  build on existing `test_panel_keys.py` HIL navigation cases when hardware exists.
- [ ] **012c — Blanking and failure:** Let the screen sleep during normal and
  all-on output; LEDs must go dark and restore policy on wake. In a debugger,
  suspend only the UI task: outputs blank within the one-second heartbeat limit
  plus service latency, and recover on resume. Exercise orderly panel stop/start
  and injected SPI/init failure: blank, bounded retries, responsive encoders.
- [ ] **012d — Electrical/timing:** Scope complete-frame clocks, order and XLAT
  timing; no latch mid-transfer. Check brightness/flicker, rapid navigation,
  encoder turns, touch/key rolls and maximum UART traffic during playback.
  Record frame latency, panel-task stack headroom, encoder counts, UI rendering
  timings, UART drops and audio underruns. Compare matched pre/post workloads;
  no lost encoder movement, visible flicker or audio regressions are acceptable.
- [ ] **012e — Replacement seam:** Compile/select the PCA9956B stub; startup and
  encoders continue, diagnostics reports unavailable and no TLC control pins or LED frames are
  used. ADC scans may still own the shared SPI bus. Restore TLC selection for the bench image. Later PCA hardware needs
  a new validation entry; this check does not validate a PCA implementation.

**Pass:** All applicable checks pass with dated image identities and scope/log
or visual evidence. Host tests cover policy, mapping, PWM packing, blanking and
heartbeat wrap; builds do not establish electrical correctness. Repeat electrical
and flicker checks with MCP3208 scans active as specified in HV-013.

## HV-013 — MCP3208 and endless pots

**Status:** Blocked on wiring and waveform measurement; no hardware results recorded.
**Design / gate:** [Panel controls stage 4](features/panel-controls.md#pot-implementation-stage-4-2026-09-17),
[roadmap 2.P](roadmap.md#2p--panel-controls-and-midi-io-physical-integration).
**Setup:** MCP3208 and four Alpha RV112FF 20 kΩ pots wired according to the
canonical config headers and manufacturer terminal drawing; matched ADC supply
and reference, TLC5947 chain with external BLANK pull-up, scope/logic analyzer,
serial console and paired firmware. Record date, image identities, exact pot
suffix, wiring revision and scope/log evidence for every result.

- [ ] **013a — Electrical model:** Before calibration, measure each wiper through
  several slow revolutions. Record minima/maxima, relative phase and fold shape.
  Confirm quarter-turn triangular behavior; if it differs, stop and revise the
  decoder before enabling a pot. Compare raw `PANEL` readings to the scope.
  Measure settling, stationary noise and channel crosstalk with adjacent channels
  near opposite rails. The configured acquisition clock must settle adequately
  for stable controls; document effective resolution rather than assuming 12 bits.
- [ ] **013b — Calibration and persistence:** On a fresh NVS image all four pots
  must be disabled. Settings → Pots: select each pot, Start, turn twice, Verify,
  turn clockwise through a full revolution, Save. Clockwise must increase values
  regardless of wiper order. Reboot and verify ranges/direction/enabled state.
  Cancel during capture/verification must retain prior settings; incomplete,
  stuck or incompatible wipers must not pass verification. Disable must survive
  reboot. Inject an NVS write failure/full partition: show failure, retain active
  calibration, allow retry, and never erase other settings automatically.
- [ ] **013c — Feel and recovery:** Sweep all pots slowly and quickly across
  wraps, reverse direction and hold stationary. No stationary drift, large jumps
  or stuck motion. Disconnect/reconnect the ADC and each wiper using a safe test
  fixture; no spurious edits are acceptable (floating inputs may require hardware
  biasing). Verify the first sample after recovery/gap rebases without an edit.
- [ ] **013d — Bindings and rendering:** Play: Cutoff/Resonance/Attack/Decay;
  Instrument Filter: Cutoff/Resonance/Type/Model; Amp: Level/Pan. Check normal
  and Shift fine turns, value limits, tab/page changes and backend offline state.
  Confirm blank slots do nothing. Listen for the intended parameter changes.
  Inspect strips, touch targets and all resized page sections for overlap or
  clipping. Measure unchanged-state redraws and active-control frame times
  against the 30 FPS budget; console `POT` injection alone does not pass this gate.
- [ ] **013e — Shared bus and workload:** Repeat HV-012 frame/latch/flicker checks
  while scanning every ADC channel and turning pots. XLAT must follow only a
  complete LED frame. Exercise LED/ADC failure and recovery independently. Under
  maximum normal UART/playback traffic, key rolls and calibration saves, measure
  scan period, input latency, PCNT counts/overflow headroom, task stack, UI frame
  time and audio underruns against matched baseline workloads. No lost encoder
  movement, flicker, stalled UI or audio regression is acceptable.

**Pass:** All checks above pass with dated image identities and evidence. Host
coverage establishes synthetic decoder/calibration behavior and UI binding/redraw
logic only; the physical panel and Phase 2 gates remain open until measured.

## HV-014 — MIDI ports and clock serialization

**Status:** Blocked on DIN wiring confirmation and MIDI bench setup; no hardware
results recorded. USB can be tested independently.
**Design / gate:** [Panel controls stage 5](features/panel-controls.md#midi-port-implementation-stage-5-2026-09-17),
[roadmap 2.P](roadmap.md#2p--panel-controls-and-midi-io-physical-integration),
[MIDI sync](features/midi-sync-tempo-follower.md).
**Setup:** Paired firmware identities, current canonical config headers, correctly
wired isolated DIN receiver and buffered transmitter, USB host/DAW connected to
the board's HS OTG connector, MIDI monitor/analyzer and oscilloscope/audio capture.
Enable DIN only after confirming the receiver wiring; record image flags, wiring
revision, host and USB negotiated speed. Never infer port wiring from this doc.

- [ ] **014a — Enumeration and flags:** Confirm USB MIDI enumerates independently
  of the USB-Serial/JTAG flash port. Exercise input-only, output-only and disabled
  builds. Output-only must drain host OUT traffic without sounding notes; disabled
  output must reject submissions. Confirm no DIN GPIO activity with DIN disabled.
- [ ] **014b — Input notes:** Send notes/chords, velocity-zero NoteOn, explicit
  NoteOff and running status over DIN and USB. Verify selected Track MIDI input
  routing, including Off/Omni, sustained input, no spurious notes while idle and
  no regressions with both ports active. External clock ingest is exercised separately in 014f.
- [ ] **014c — Output bytes:** With a MIDI monitor/analyzer attached, send console
  commands such as `WAVEX-DBG 1 MIDIOUT USB START`, `WAVEX-DBG 2 MIDIOUT USB CLOCK`,
  `WAVEX-DBG 3 MIDIOUT USB SPP 16383`, `WAVEX-DBG 4 MIDIOUT USB CONTINUE`, and
  `WAVEX-DBG 5 MIDIOUT USB STOP`; repeat with DIN and BOTH. Check correct status,
  SPP low/high seven-bit bytes, USB cable/CIN and message order. Plain `MIDIOUT`
  reports per-port tuples ready,pending,accepted,sent,dropped,expired,failed.
  Accepted means queued; sent means accepted by the driver, not observed on wire.
- [ ] **014d — Congestion and lifecycle:** Saturate one output, stall host reads,
  suspend/unplug/reconnect USB and stop/restart port tasks while RX is active.
  No crash, stale callback, cross-port blockage or delayed tick burst is acceptable.
  Distinguish application backlog from packets already accepted by TinyUSB;
  measure any delayed driver-buffered output before accepting clock behavior.
  Verify queue-full/expired/failed counters and that Start/Stop replace queued
  backlog; an old queued Stop remains eligible. Observe that disconnect clears
  pending data. A failed USB packet write is reported and not retried. Confirm
  new submissions work after recovery; use fresh transport commands to restart.
- [ ] **014e — Latency and stability:** Measure DIN/USB note-input-to-audio latency
  (target under 5 ms) and output enqueue-to-wire delay/jitter, baseline and under
  display, SD/UART, panel-pot and LED load. Record median/p95/max, task stack and
  queue high-water observations, loss counters and Daisy underruns. No audio or
  UI regression; any clock jitter concern is measured before choosing a different
  hardware output owner. Console command round trips are not latency evidence.
- [ ] **014f — End-to-end clock (implemented, unrun):** In Sequencer select
  Internal; capture 24 PPQN at 20/120/300 BPM through both ports. Change tempo
  during playback and verify continuity. Stop must halt output. Select MIDI,
  press Arm, then send Start without Clock: no step may sound until the
  first Clock. Repeat with SPP 0, 8, 32 and 16383 followed by Continue. Verify
  the corresponding Pattern step for different lengths/scales; no earlier notes
  or retriggers may replay. SPP alone must stay silent. Repeat with a multi-section
  Song, seeking inside a repeated section and beyond the end, with looping both
  off and on. External Stop retains the paused Song; local Stop releases it and
  cancels the arm. Local Stop must work without any incoming clock.
  Supply simultaneous different DIN/USB tempos: only the first selected source
  may control the session. Re-arm to select the other source. Exercise duplicate,
  missing, grouped and out-of-order Clock delivery, a 300-ms dropout, tempo ramps,
  peer reboot and USB reconnect. MIDI-follow mode must not echo clocks.
  Run a ten-minute audio capture against the DAW metronome: drift within ±3 ms,
  no audible drift/breathing; record start offset separately. Repeat under
  display, panel and SD/save load. Port loopback/injected events cannot close
  this test or the full Phase 2 gate.
- [ ] **014g — Panel and callback checkpoint:** Confirm the Internal/MIDI and
  Stop buttons fit and respond after page exit/re-entry. Measured BPM and
  acquiring/locked/freewheel status must agree with the master. Idle polls and
  unchanged replies must not cause full-screen redraws; record RENDER/sysmon
  mean/peak and submitted pixels using the UI profiling guide. Compare DWT
  callback/control-tick mean/peak against the preceding image under the same
  stereo/mono voice, modulation, lock, SD and UI workload. Include maximum SPP
  seeks into a 128-section Song, busy MIDI input, dropped clocks, Start/Stop and
  full output queues. Record dated paired image hashes, callback cost and zero
  underruns using the performance guide's acceptance thresholds. Host tests
  and successful firmware builds do not establish real-time headroom.

**Pass:** Record date, both image identities and monitor/scope/audio evidence for
all applicable checks. Partial port validation remains partial; 014f and the
Phase 2 gate stay open until the required physical measurements pass.

**2026-09-17 software checkpoint:** Clock input/output, source selection, SPP
Pattern/Song seeking and UI controls implemented. Parser/queue/protocol and
transport/follower host tests added or updated. No board flashed and no new
hardware result recorded; all checks above remain open.

## HV-015 — LFO range and musical rate controls

**Status:** Partial: WXI/Project retention and LFO UI HIL passed on 2026-09-17;
see [save/load evidence](#saveload-hil--2026-09-17). Physical rate, reboot,
legacy-file and callback checks remain unrun.
**Design / gate:** [LFO controls](features/param-locks-and-modulation.md#lfo-rate-controls),
[Phase 2](roadmap.md#phase-2--groovebox-core-sequencer-and-pads).
**Setup:** Paired image hashes, a sustained sample with an Instrument LFO routed
at a modest depth to an audible destination, audio capture or scope, DAW MIDI
clock and a known older saved Instrument. Use the existing performance guide
for DWT/callback and UI RENDER/sysmon measurements.

- [ ] **015a — Hz range and adjustment:** With Sync Off, select 0.01, 0.1, 1,
  20 and 100 Hz. Measure periods (100 s, 10 s, 1 s, 50 ms, 10 ms) within 1%.
  Check slow-end fine adjustment, monotonic logarithmic movement, endpoint
  clamps and readable precision. Listen for unintended clicks/aliasing and
  characterize control-rate stepping at 100 Hz for each waveform/destination.
- [ ] **015b — Mode and tempo:** Set 0.1 Hz, switch Sync On, choose 1/4 then
  3/16. At 120 BPM measure cycles of 500 ms and 375 ms; at 60 BPM they double.
  Repeat while following external MIDI clock. Switching Sync Off restores
  0.1 Hz; held-note phase must not restart during these edits. Verify Gate/Free
  note admission behavior separately. Start/SPP do not reset held LFO phase.
- [ ] **015c — Persistence and recovery:** Apply/Revert and save/reload both LFOs
  with 0.01/100 Hz retained under Sync, including 3/16. Reboot and reload, then
  turn Sync Off and confirm the saved Hz rates. Recall the older Instrument:
  original division durations and Hz values must retain their identities.
- [ ] **015d — UI and callback:** Check value/unit changes, focus, fine controls,
  unchanged polling and page re-entry; record RENDER/sysmon submitted pixels
  and mean/peak. Compare DWT mean/peak to the prior image with identical
  stereo/mono voices, two LFOs per voice, modulation, locks, streaming and live
  edits. Exercise 3/16 at fast transport tempo and unsynced 100 Hz. Pass only
  within the performance guide's callback thresholds with zero underruns.

**Pass:** All applicable steps pass with date, both image identities, saved-file
identities and capture/profile evidence. Host tests cover numeric timing,
mode behavior and wire/WXI retention; they do not close these physical gates.

## HV-016 — Bank SD transactions

**Bank 3.0 note (Stage 6c, 2026-10-09):** a Bank now stores Presets plus the Voices
they reference, and the Bank Manager page with its Store/Clear copy and slot
copy/move tools is gone. Steps below that name those tools or Voice slots of a
Bank are superseded; run the Bank 3.0 checks in [HV-050h](#hv-050--presets-flattened-keys-layers-program-change-bank-40-project-40-the-global-cursor-and-mode-and-tab-navigation)
instead and keep the card, timing, Project-restore and reboot items here.

**HV-016o — DP-009 sample-arena capacity/reclamation (open):** Run
`scripts/bench_sample_allocation.py --image <flashed.bin> --output <capture>`
with the managed loggers. It loads nine existing kick WAVs into a native Kit,
then the Minimoog Saw_Synth_Bass SFZ, preserves card sources, saves no new files
and checks reclamation to the persistent sequencer reservation. It replaces
the unsaved bench session. Record `SAMPLEMEM`, `MEMSTATS`, exact image/card
identities and the per-file requested/reserved JSON. The histogram includes
all arena objects; idle is not zero because sequencer state stays allocated.

- [ ] Repeat full 128-slot Bank and Project replacement, shared samples,
  recording/render/Undo, allocation refusal and recovery under resident/SD
  playback. After each retirement, require baseline accounting, correct largest
  extent, no stale pointers, no damaged unrelated sound and responsive controls.
- [ ] Repeat active import (HV-042), constrained/fragmented memory, cold boot and
  nested-IRQ heap/stack pressure. Include full arena exhaustion and cancellation
  before/after callback publication; host fragmentation tests do not qualify
  physical audio, SD recovery or the complete phase gate.
- [ ] Resolve the selected HIL Bank Save copy / Project navigation failures and
  render/Undo release failure in the combined run. Repeat both isolated and
  combined workflows; preserve failed attempts alongside successful retries.

**2026-10-01 selected evidence:** The 64 KiB-page control loads a nine-pad Kit
whose PCM requests total 495,684 bytes and reserve 720,896 bytes. Seven requests
are <=64 KiB and two are larger; none are <=16 KiB. The seven-sample SFZ requests
2,708,454 bytes and reserves 2,752,512 bytes. Both retire fully to the idle
sequencer reservation (1,315,344 requested / 1,376,256 reserved bytes), with zero
sampled underruns/drops. The 16 KiB candidate reserves **573,440 bytes** for
the same Kit (147,456 fewer, **20.45%**) and the same 2,752,512 bytes for SFZ
PCM. Its persistent sequencer reservation falls to 1,327,104 bytes. Both
workloads retire exactly to their own baseline, including largest extent and
live size bins. All 1,062 host tests and 20 ASan/UBSan allocator checks pass.
Normal/profile builds retain the stack/heap caps; candidate profile `MEMSTATS`
reports 32,120-byte heap capacity, used/peak/failures zero and 60,688 stack
free-min of 65,536 after the selected allocation screen. See the [allocation comparison](callback-performance-log.md#2026-10-01--sample-arena-granularity-dp-009)
for candidate measurements, image identities and limits. Independent listening,
full Bank/Project pressure, recovery and active import remain open.

**Selected workflow failures:** The ordinary combined HIL run fails Bank Save
copy, Project navigation and final voice release after render/Undo. Isolated
render/Undo passes on freshly flashed control and candidate. Adding 300 ms
after UI inputs makes Project pass, but Bank Save copy and subsequent
render/Undo release fail on **both** 64 KiB control and 16 KiB candidate. Keep
these open; they predate the page policy and do not qualify full replacement
pressure. The [allocation log](callback-performance-log.md#2026-10-01--sample-arena-granularity-dp-009)
records failed captures, exact Daisy image hashes and the unidentified ESP32
image limitation. Repeat with identified images on both boards.

The final 16 KiB profiling image passes a requested 90-second combined eight-Mono
screen (`163605`): outer peak 363,460 cycles (75.7208%), mean 290,924, 95,129
calls; inner 95,000 calls with zero >=80%, zero overruns and no missing windows.
Sampled underruns/console drops stay zero through MIDI, recording, SD audition
and Pattern copy/load. This short selected screen leaves independent output,
listening, full replacement/recovery and one-hour acceptance open.

The final normal image is restored with profiling disabled (SHA-256 in the
allocation log). Its real newlib fault/recovery HIL passes (`164004`): heap
capacity 34,456 bytes, used/peak 40 after the probe, one intentional failure,
stack free-min 60,096 of 65,536, and zero sampled underruns/drops. Full heap/stack
pressure stays open in HV-016n.


**HV-016n — DP-002 heap/stack margins (open):** Use the identified normal and
profiling images, and SRAM-debug once its capacity blocker is resolved. Record
`MEMSTATS` after boot, USB reconfiguration, full Bank/Project replacement and
two-oscillator SFZ import during resident/SD playback. Verify heap usage never
exceeds capacity, peak is monotonic, no unexpected failures occur, and reserved
stack free-min stays positive with an agreed nested-IRQ margin. Run the
`tests/hil/test_daisy_memory.py` fault check separately: exactly this intentional
over-capacity request may increment heap failures. Confirm subsequent storage
work, callback progress and output continuity. Retain the 64 KiB normal stack
reservation, DMA reachability and >=16 KiB linked heap reserve. The stack
watermark excludes pre-main/bootloader use; it is not a stack-overflow guard.
Design: [memory ownership](architecture.md#8-memory-architecture-as-built).

**2026-10-01 selected DP-002 evidence:** Three host boundary/overflow tests and
the normal/profile builds pass. Normal BIN SHA-256
`39b878079e17338ffd33ec8b67e9cc0efa915f6fcb70fb690d22b9817a8e78e7`
was flashed through software DFU. The real-newlib HIL test passed
(`logs/dp002-memory.xml`): 34,616-byte heap, 40-byte used/peak, one deliberately
failed allocation, 61,624 bytes of the 65,536-byte stack reserve untouched after
the check, advancing callbacks and zero underruns. The profile image links with
33,336 bytes of heap reserve. The existing default `-O0` SRAM-debug image still
fails to link (AXI +261,440 B, DTCM +44,304 B, D2 +8,516 B), also failing the new
heap guard. It was not flashed. Full Bank/Project/import, nested-IRQ peaks,
listening and recovery acceptance remain open.

**HV-016m — FA-001 metadata authority (open):** On identified paired images,
save a stereo WAV sidecar with Right channel, nonzero gain and a trimmed loop.
Cold-import its Bank slot from the Banks page, then reboot and import again;
also load the WAV normally before a warm import. Pass requires identical saved
metadata/audio, retained live edits on another warm import, Project snapshot precedence over a changed
sidecar, and unchanged live sound/Pool after an injected dependency failure.
Use HV-027 listening checks. Host regressions do not close this procedure.


**HV-016l — Bank creation latency attribution (open):** On an identified QSPI
image, repeat new-name Bank creation immediately after reboot/card mount and
again with the same mounted card. Preserve `BANKSTATS max_us/max_step/work_us`,
UI elapsed time, `SDIO` read/write counters and console drops for each run.
Compare idle and loaded resident playback without changing the card/write shape.
Free-space admission, root/banks directory creation, destination lookup and
file creation now yield separately. A `free_space` maximum would support the
full-FAT-scan hypothesis; it does not establish write-driver or electrical health.
Pass requires isolated cause, measured remediation and acceptable foreground
control service with no new console drops or stream underruns. Keep this open
until loaded measurements pass; longer HIL deadlines are not remediation.

**2026-09-24 partial attribution bench:** Daisy QSPI binary SHA-256
`d851032fc090cbe2f0a87c5da1ce7c01af054b5244bbd42e7d70883dcd607f2b`
(commit `16cc739`); ESP32 was left unchanged and its identity was not read back.
Three idle empty-Bank creations peaked at 12130, 13329 and 15515 microseconds,
all attributed to `publish`; UI elapsed times were 349, 614 and 371 ms.
The complete Bank-file HIL workflow passed (1 test, 36.13 s); its highest
reported step was 24350 microseconds, also `publish`. The historical 5.107388 s
stall was not reproduced. Idle counters retained zero underruns and console
RX drops. Evidence: `logs/bank-attribution-results.log`,
`logs/bank-attribution-hil.xml`, `logs/bank-attribution-measure.log`.
Cold-mount versus warm-mount isolation, loaded playback and remediation remain
open; these timings do not satisfy the foreground service target.

**HV-016k — foreground WXI SDRAM reservation (open):** After the loader document
placement change, cold-boot the QSPI and SRAM-debug images and record their
identities and map-file headroom. Load/save a two-oscillator Instrument, store
and import it from a Bank, then save/reboot/load a Project while retaining
an unrelated playing Track. Verify zone paths, sound settings and sample data
survive, with no corruption, fault, new underruns or callback-headroom regression.
The document must stay in its owned `sdram_layout.h` partition; exercise failed
SDRAM initialization and confirm storage refusal without touching external RAM.
Design: [memory ownership](architecture.md#8-memory-architecture-as-built).
Host lifecycle and compile checks do not close this physical gate.
2026-09-24 software checks: all 76 loader tests and the QSPI build pass.
QSPI map usage is 488072 B AXI SRAM and 62208 B DTCM; the document occupies
20224 B inside its 32 KiB external reservation. The default `-O0` SRAM-debug
build does not link: the unchanged `297e0b2` baseline also overflows SRAM,
D2 and DTCM. This change reduces its reported DTCM use from 187924 B to
167684 B but does not resolve that profile's existing capacity limits.
Initial software checks did not flash an image. The later HV-016l QSPI bench
includes this reservation and Bank store/recall coverage; full Project/reboot,
SRAM-debug, DWT and listening acceptance remain open.

2026-10-01 SRAM repair — partial: the default profile now uses `-Og`, with
296480 B of late CPU runtime in a reserved 512 KiB SDRAM range. Map usage:
468856 B AXI SRAM, 55592 B DTCM, 258688 B CPU D2, 47552 B D3 and 22268 B
D2 DMA. Link assertions preserve 64 KiB stack and 22664 B heap headroom.
SDMMC staging remains AXI; cursor tags in D3 are CPU-only. The 60 MiB sample
arena is unchanged. ST-Link load reaches boot completion and fresh PING/STATE
replies: 22968 callbacks, zero stream underruns and console drops. Evidence:
`logs/sram-debug-recovered.log`, `logs/sram-debug-load-20261001.log`,
`logs/sram-debug-probe-20261001.log`. Tested ELF SHA-256:
`45f09e0fc2c792481b173b64ad0307b9cfd9b72171dfffbfc37309066050017c`.
Cold power boot, repeated debugger halt/resume, failed SDRAM injection,
Instrument/Bank/Project workflows, listening and loaded DWT remain unrun here.
This startup check does not qualify QSPI timing or close HV-016k.

2026-10-05 resident import placement repair — partial: the SampleLoadJob's
embedded FIL was found at `0x3002fc58` in the SRAM debug image, with FatFS
`FR_DISK_ERR`, a zero sector window and no parsed geometry. The linker still
selected the removed `s_sample_load_file` name. Selecting `s_sample_load`
instead places the owner at `0x24053568` in AXI SRAM; the same PCM16 kick then
imports successfully. The sidecar reader moves from `0x3003e694` to
`0x2405394c` in the same AXI section. Final map usage is 470936 B AXI,
55464 B DTCM, 257472 B CPU
D2, 47552 B D3 and 22268 B D2 DMA; linked heap/stack assertions pass.
Evidence: `logs/instrument-pool-gdb-header.log`,
`logs/instrument-pool-placement-check.log`, and HV-046 below for image identities
and functional import checks. This repairs a debug-only storage placement
regression; loaded timing, cold boot and the remaining HV-016k gates stay open.
The separate SampleFileJob save object still maps to `0x30024d00` in this debug
image, including its FIL windows and write block. Its DMA storage must be placed
within the AXI heap-reserve budget before qualifying SRAM-debug Save/Save As.

**2026-09-23 — HIL timeout attribution:** The retained transcript
`logs/hil-20260923-222537.log` shows Bank New request `3775710901`
reporting `max_us=5107388`: a **5.107388 s foreground step**. The harness's
three-second `BANKSTATS` timeout expired before query `167439` was answered.
Fixture teardown then sent `WAVEX-DBG 167440 MSG 50 00000000e02e0000`
(41 bytes including newline) while that query still occupied the console
reader. Its late reply appears while teardown waits; the Stop has no reply,
and the next STATE reports `dropped=41`. This explains the secondary console
overrun without establishing the cause of the SD stall. Images are the
handoff's ESP32 `621e3af` and existing Daisy QSPI image; that transcript does
not establish a readback hash for Daisy. Bank HIL now allows read-only stats
queries to wait within the existing 60-second job deadline, without replaying
mutations. Repeat the sparse workflow from `STATE dropped=0` and `SDIO valid=0`,
retain `BANKSTATS` timings, and require no lost replies or new console drops.
Storage latency, physical MIDI timing and full-Bank acceptance remain open.

**Status:** Partial. Sparse Bank HIL passed on 2026-09-18; the full
acceptance cases below remain open. See the dated evidence after the checklist.
**Design / gate:** [Bank persistence](features/bank-persistence.md),
[Phase 2.5](roadmap.md#phase-25--sampler-instrument-layer).
**Setup:** Both integrated images, a backed-up disposable card, a sparse Bank
with occupied first/last slots and two-oscillator Instruments, serial capture
and DWT/audio monitoring. Open Browse → Banks. Use new names;
preserve the source Bank. Capture both image identities before starting.

- [ ] **016a — Sparse copies:** Create an empty Bank, store in slots 1/128,
  copy it while replacing one slot, then clear one slot into another copy.
  Reload each file. **Pass:** Stable slot identities, names/tags and both
  oscillator/LFO settings; the original Bank and its embedded bytes are unchanged.
- [ ] **016b — Failure isolation:** Try duplicate names, an occupied temporary
  name, insufficient free space and removed media.
  **Pass:** Rejected saves publish no destination, earlier files remain usable,
  and only the job's own temporary is eligible for cleanup. Failed reads never
  replace the live Bank or Track. If publication succeeds but index reload fails,
  the new file may exist; reopen it explicitly and verify the old active Bank was
  retained. In-flight cancellation remains adapter-test coverage only: there is
  no device cancellation entry point.
- [ ] **016c — Service budget and recovery:** Copy a full Bank while resident
  playback runs; measure foreground pump worst case (including one new WXI
  encode/read), callback DWT and underruns. Reboot and reload the successful copy.
  **Pass:** No underruns, acceptable control responsiveness under the performance
  policy, and the saved Bank reopens with the same slot contents. Record image
  hashes, card identity, timings and evidence before closing this entry.
- **016d — Track recall and confirmation: retired 2026-10-07** with Bank
  Manager Recall; Bank import is HV-048 step 6.
- [ ] **016e — Import failure and link recovery:** Remove a required sample or
  fill sample memory before Replace selected. Disconnect the frontend during a
  Bank job, reconnect and inspect status/files before retrying. **Pass:** A
  failed import retains the old Pool sounds, other Tracks remain playable, and
  reconnect does not repeat Store/Clear/import. Record memory before/after failures.
- [ ] **016f — Playback during import:** Run resident sequencing with MIDI clock
  input/output while opening/storing Banks and importing from them. Measure foreground service
  time, callback DWT, clock jitter and underruns. **Pass:** No underruns or lost
  transport state; non-target Tracks remain continuous, the target changes only
  after successful staging, and response/timing meet the performance policy.
  Include Program Change; its cases are HV-048 step 7.
- **016g — Bank sample preload: retired 2026-10-07** with Preload; full-Bank
  loading is Replace complete set in HV-048 step 6.

- **016h — MIDI Program Change recall: superseded 2026-10-07.** Program Change
  selects resident Pool slots with no card access; HV-048 step 7 replaces this
  procedure.

- [ ] **016i — Slot copy/move:** Use a Bank with distinct Instruments in slots
  1/128 and empty slot 2. Shift → Slot tools marks an occupied source; choose
  another destination and a new Bank name. Cancel and confirm Copy/Move into
  both empty and occupied slots, in both directions. Reopen the original and
  each new Bank; import the transferred sound. Repeat with stale/disconnected
  status, duplicate names, nearly-full/removed media and a full Bank while
  resident sequencing/clock runs. Reboot and reopen successful copies.
  **Pass:** Source/destination and replacement/source-clear warnings are clear;
  identical slots/empty sources cannot transfer. Original files and embedded
  Instrument settings/extensions remain intact. Copy keeps both slots, Move
  clears only its source in the new Bank. Tracks/Pool are untouched, failed
  writes retain the active Bank, reconnect never replays, and saves check space.
  Record foreground timing, callback DWT, audible continuity and underruns.
  Sparse automated UI/UART/SD checks do not close full-media/reboot/timing cases.

- [ ] **016j — Project Bank restoration:** Save a Project with a populated
  Bank selected; switch Banks and save a second Project. Load each and inspect
  slots 1/128, then import a sound or send an enabled Program Change. Repeat
  after reboot. Load a Project with no Bank reference and confirm New; cancel
  both operations before confirming. Remove/corrupt the referenced Bank, fail
  a later Track dependency and exhaust staging RAM before another Load.
  **Pass:** Saved file identity/index restore only with successful Project commit;
  New/empty references clear selection. Failure preserves the old Bank revision,
  Tracks and Pool; stale confirmations cannot act on the replacement Bank.
  Missing Bank-only WAVs do not prevent Project Load or admit/pin extra samples;
  a subsequent import fails without partial publication. Existing
  user pins survive. Record image identities, RAM, DWT/underruns and evidence.
  `tests/hil/test_project_bank.py` covers empty-Bank selection/clearing through
  both boards without WAV prerequisites; populated/recovery/timing checks remain
  separate acceptance requirements.

**2026-09-18 Project Bank restoration result (016j, partial):**
`tests/hil/test_project_bank.py` passed on both boards (1 test, 53.46 s).
Two empty Banks were saved with separate Projects; each Load restored its
selected filename. Saving after switching Banks captured the new selection.
New and loading a Project saved without a Bank cleared the selection. After a
Daisy reset through ST-Link, explicit loads of all three files restored the same
two selections/empty state. The final idle readback reported zero voices,
samples, streaming and underruns; this is not an audio workload or soak result.

- Daisy binary SHA-256:
  `63289d90ce4ffa8f8f6ca4c8f28fc4e46b0a366847047b0591bcbdd7678ea143`.
  Includes the HV-001 SD fallback; the original attached 8 GB card was used.
- ESP32 unchanged from HV-001: boot ELF prefix `1ede590a3`, build Sep 18
  2026 17:50:39. Only Daisy was rebooted for the restoration check.
- Saved Projects `HILPB 5572396975797A`, `HILPB 5572396975797B`, and
  `HILPB 5572396975797C` remain on the card with their two empty Bank files.
  Earlier uniquely named trial files are also preserved.
- Evidence: `logs/project-bank-hil.xml`, `logs/project-bank-reboot.log`,
  `logs/project-bank-daisy.log`, `logs/project-bank-esp32.log`,
  `logs/project-bank-flash.log`, and `logs/project-bank-precommit.log`.
- All 70 loader/session host tests and the Daisy build/test hooks passed.
  Tests include populated slot 128, externally renamed Bank identity, missing
  Bank-only WAVs without implicit preload, stale revision rejection, missing or
  malformed Banks, unsupported paths, and rollback after a later Track failure.
- Populated-Bank/audio/Program Change restoration, physical dependency/memory
  failure injection, full power cycling and DWT checks remain open. UART TX
  queue overflows were logged during the Project operations despite successful
  UI readback; this run does not establish lossless transport or timing bounds.

**2026-09-18 slot copy/move validation:** Host wire, storage, session, dispatch
and real-LVGL checks pass, including unknown embedded WXI bytes and failed
publication. Both firmware images compile. The extended two-board HIL case is
implemented but **unrun**: `make flash-all` could find neither the ESP32 UART
nor Daisy CDC device in the privileged devcontainer (`logs/slot-flash.log`).
No new images were flashed and no slot-transfer hardware result is claimed.
016i, physical rendering/profile checks, and the broader HV-016 gate stay open.

**2026-09-18 bench result:** `tests/hil/test_bank_files.py` passed (1 test,
32.93 s), covering subsets of 016a/b/d. A sparse Bank with slot 128 populated
survived Store/Save/Clear copies and reopening the original. Cancelled recall
was inert; confirmed recall restored LFO settings and preserved target MIDI/mix.
Both shared-sample and newly admitted PCM recall retained the other Track's
voice. Duplicate destinations and missing Bank files preserved the active Bank.
Reported underruns stayed at zero. This is digital/state evidence; no analog
capture, callback DWT or MIDI timing was collected.

- Daisy persistent QSPI image: SHA-256
  `1ded47ac2cfc9b5ae6c83d1ff11c943a200a28c82fd9a8c6661a8f9547c9d1c9`,
  debug harness on, callback profiling off, normal `-O2` build with storage
  sources at their existing `-Os` settings.
- ESP32 image: SHA-256
  `91d8efad86c6f4cc9937b7bcbf8d4f1a272a6b02b165e9a76b765cb04f412880`.
- Source base: `b540e8d` plus the Bank timing/HIL change. Card: attached bench
  card, SDIO STANDARD/25 MHz; manufacturer/model/capacity not captured, so this
  is not a qualified card-performance result. Fixtures were
  `/Drums/Kicks/bassdr01.wav` and `bassdr02.wav` in the same directory.
- Saved copies: `HILB 733797120592628A.wxb` through `...D.wxb` under
  `/wavex/banks`. These remain available for inspection.
- Evidence (local, gitignored): `logs/bank-hil.xml`,
  `logs/hil-20260918-121631.log`, `logs/bank-hil-result.log`.

| Operation | Pumps | Maximum foreground step | Summed foreground work |
|---|---:|---:|---:|
| New | 137 | 7,396 µs | 21,729 µs |
| Store copy | 150 | 9,011 µs | 27,965 µs |
| Recall, resident sample | 21 | 6,161 µs | 22,460 µs |
| Save copy | 159 | 7,904 µs | 27,650 µs |
| Clear copy | 147 | 7,914 µs | 25,222 µs |
| Open | 11 | 1,933 µs | 2,746 µs |
| Recall, sample unloaded | 24 | 5,988 µs | 29,287 µs |

An earlier partial run observed a **74,021 µs New step** before a HIL Shift
navigation error stopped that run. Preserve that outlier: evidence is
`logs/hil-20260918-121339.log`, on Daisy image
`dba23aa7702a2c340f175b1205a275bc90cb624069d0a2627d43b05485f8fe7a`
and the same ESP32 image. Later results do not erase SD latency variation.
Full 128-slot/worst-zone-count fixtures, card identification, callback DWT,
clock jitter, nearly-full/removed media, missing-dependency/memory failures,
reconnect, reboot and power interruption are still required. No full HV-016
case or phase gate is marked passed by this sparse regression.

**2026-09-18 preload bench result:** The extended Bank HIL passed (1 test,
40.70 s), repeating the earlier functional regression and a subset of 016g.
The Bank had slots 1/128 occupied with one-zone Instruments and distinct WAVs.
One sample was unloaded; the other was shared by two Tracks. Preload from empty
slot 2 admitted the missing PCM, preserved both Track states and the target's
editor revision, and retained another Track's held voice. A second preload
reused the same resident IDs. Reported underruns remained zero. This does not
establish audible continuity, pin-release behavior or failure recovery on media.

- Source base `28f1340` plus the preload change, before commit formatting.
- Daisy QSPI image SHA-256:
  `2c05b60626f9da7e0588d000675b658518e205853dd331c69e228254a6f11dbf`;
  debug harness on, callback profiling off, normal `-O2`/storage `-Os` settings.
- ESP32 image SHA-256:
  `bb535917da1dd5059b5274269f5b8299f14e72f4b9bec876d43abb3f10362c92`.
- Same attached card and two WAV paths as above; card identity remains unknown.
  Saved copies `HILB 735230596373441A.wxb` through `...E.wxb` remain on card.
- Evidence (local, gitignored): `logs/preload-hil.xml`,
  `logs/preload-hil-result.log`, `logs/hil-20260918-124024.log`.

| Preload workload | Pumps | Maximum foreground step | Summed foreground work |
|---|---:|---:|---:|
| One cold and one shared dependency | 57 | 10,846 µs | 34,357 µs |
| Both dependencies resident | 54 | 10,700 µs | 27,041 µs |

Full-bank/responsiveness profiling, hardware failure injection, callback DWT,
MIDI jitter and soak remain open. The earlier 74 ms SD outlier remains relevant;
these sparse measurements do not bound latency or close any whole checklist item.

**2026-09-18 Program Change bench result:** Extended Bank HIL passed (1 test,
52.11 s). Frontend `MIDIPROGRAM` injected into the production parser/forwarder,
then traversed the real UART and Bank SD/recall path. Raw program 127 restored
stored LFO settings on one channel-matched and one Omni Track. A same-channel
Track with Program disabled through the Shift softkey retained its editor
revision and held voice. Empty program 1 preserved all three revisions; repeat
program 127 triggered a new recall. Track MIDI/mix and opt-out readback remained
correct; reported underruns stayed zero. This is a subset of 016h, not a
DIN/USB cable or acoustic-continuity result.

- Source base `37d04b5` plus Program Change changes, before final Bank-page
  outcome-message text and commit formatting.
- Daisy QSPI SHA-256:
  `c0343694e2aafe139256ad4dc9019675031c6f322c3b57da6a8777e7b84da055`;
  debug harness enabled, callback profiling disabled, normal `-O2`/storage `-Os`.
- ESP32 SHA-256:
  `7dad5bc9be5d0409b01b09834fd7e7a301fd6132f251a8a38933992a962f4636`.
- Same attached card/WAV fixtures as prior runs; card identity remains unknown.
  Saved copies `HILB 736410400100332A.wxb` through `...E.wxb` remain on card.
- Evidence (local, gitignored): `logs/program-hil.xml`,
  `logs/program-hil-result.log`, `logs/hil-20260918-130005.log`.
- Two-target resident recalls: 27 foreground pumps each; maxima **5,902 µs** and
  **5,781 µs**, summed work **22,946 µs** and **22,650 µs** respectively.
  These sparse service measurements do not establish callback DWT, wire jitter,
  end-to-end note readiness or a full-Bank latency bound. No whole gate closes.

## HV-017 — Sample Edit selection

**Status:** Pending. Real-LVGL host tests cover selection, cancellation,
removed/offline samples and stale page rejection; physical behavior is unrun.
**Design / gate:** [Sample Edit](ui-architecture.md#page-contract-and-lifetime),
[Phase 1.5](roadmap.md#phase-15--sample-editing).
**Setup:** Both images, at least ten resident samples with different lengths,
stereo/mono files, two assigned Tracks, serial/audio capture and render profiling.

- [ ] **017a — Select and cancel:** In Sample Edit, Shift → Select; touch a card,
  Select, then repeat using encoder/Previous/Next across pages. Cancel a different
  choice. **Pass:** The correct name, waveform, duration and saved markers appear;
  Cancel retains the old sample; Track assignments and current Track are unchanged.
- [ ] **017b — Lifetime:** Audition and drag a marker, immediately open the picker
  and select another sample; repeat while waveform data arrives. Remove a focused
  sample or disconnect the backend before selecting. **Pass:** Audition stops,
  the pending edit belongs only to the old sample, invalid selection stays in
  the picker, and no stale waveform or marker request affects the new sample.
- [ ] **017c — Panel/render:** Exercise touch, encoder, exit/re-entry and empty
  Pool; profile idle polling and selection during resident playback. **Pass:**
  Readable layout, no idle full-screen repaint, no stuck controls or underruns.

**Blockers:** Requires the new frontend image and physical touch/audio checks.
No hardware result is claimed by the host tests.

## HV-018 — 8-inch display bring-up

**Introduced:** 8-DSI-TOUCH-A display migration.
**Design / gate:** [Display bring-up](roadmap.md#8-inch-display-bring-up),
[display constraints](ui-design-constraints.md#display-bring-up-and-remaining-limits).
**Setup:** ESP32-P4 with the attached 8-DSI-TOUCH-A panel, USB flash and
console connections; paired Daisy for playback/load checks.

- [x] **018a — Flash and boot:** Build and flash the ESP32 debug image using
  [flashing.md](flashing.md). Capture the console and a UI screenshot.
  **Pass:** Flash verification succeeds, panel/touch initialization succeeds,
  the UI starts without a panic, and the screenshot is 1280×800.
- [ ] **018b — Physical image and touch:** Inspect orientation, colours and
  all four edges; tap controls near each corner and the centre. Exercise
  Shift plus softkeys, two held pads/dials and independent releases, then
  five contacts. **Pass:** Correct landscape image and coordinates, readable
  unclipped controls and no stuck contacts. Ten-contact support is deferred.
- [ ] **018c — Brightness and wake:** Change Settings → Display brightness;
  leave the panel idle until blanking, then wake by touch and encoder. Save a
  new level, power-cycle, and verify the saved level returns; preview another
  level without saving and leave the page, then confirm the saved level returns.
  Inject an invalid/unreadable stored value and a failed save without erasing
  other NVS records. **Pass:** Brightness visibly changes, blanking and wake
  restore the chosen level, only a saved level survives reboot, and failure
  retains the last confirmed value without losing input or calibration.
  Interleave preview, unsaved rollback and wake while forcing a slow/failed
  backlight write. The latest requested awake level must win; failed blank/wake
  must retry, and touch callbacks must remain responsive. Record both image
  identities and worst input/render delay. EP4-003 has seven host ownership/
  failure regressions; this physical timing and BSP-failure check remains unrun.
- [ ] **018d — Rendering under load:** Navigate and scroll during sample
  loading/playback, inspect for corruption/tearing, and record render timing,
  heap/stack headroom and audio underruns. **Pass:** No corruption, crash or
  audio underruns; record any tearing separately. Native-buffer verification
  does not establish physical tear-free output or close the full phase gate.

- [ ] **018e — Menu first use and Locks redraw:** On matched images, measure
  Sample Edit entry and the first visit to every parameter window, Play entry
  and first/repeated Keys switches, and Record entry and name-keyboard open/close.
  Repeat while notes/streaming run; capture RENDER/sysmon, free heap and both
  image identities. All values must initialize correctly; no clipped controls,
  lost edits, stranded notes, heap growth across page cycles or audio underruns.
  Enter/leave held-step Locks with transport stopped and running: require partial
  redraws, measure against the historical 243.52 ms full refresh and record any
  remaining frame-budget overruns. Host-only invalidation and lifecycle tests
  pass; device measurements are **unrun** (flash approval outstanding).

**Menu profiling, 2026-09-24 (partial):** The refactored root menu and Settings
were exercised on the ESP32 with RENDER and log-only sysmon. See
[measurements and image identities](ui-latency-notes.md#refactored-menu-and-settings--2026-09-24).
Ten Edit/Done actions submitted 636,680 pixels before and 39,560 after preserving
unchanged focus (mean refresh 13.06 vs 1.12 ms). Host regressions additionally
verify that Edit/Done no longer resets touch scrolling. Root/Display/MIDI idle
windows submit no pixels; System retains its live status updates.
Normal-firmware snapshots of root/Display/MIDI were inspected at 1280×800.
The Display capture exposed an overlapping long Info label; the corrected
final image and screenshot are recorded with the measurements. Profiling-off
firmware was restored and the console returned to Main Menu.
These were console-driven, unloaded UI checks; Daisy was not flashed and its
running image identity was not established. No audio, physical touch latency,
tear-free scanout or loaded-rendering acceptance is claimed.

**Repeated menu follow-up, 2026-09-24 (partial):** Ten transition cycles per
image at idle and with four resident notes plus SD audition support adopting
80-row partial buffers. Isolated buffer changes reduce median refresh time
about 21–24%; intrinsic label sizing further reduces Settings construction.
Three synthetic-touch tab cycles also pass. Sampled audio underruns/dropped
counts remain zero; memory margins, ESP32 image hashes and workload limits are
in [the repeated comparison](ui-latency-notes.md#repeated-menu-comparison--2026-09-24).
Daisy image identity remains unestablished. Concurrent loading, long soak,
physical touch/scanout and complete acceptance below remain open.

**Dim-card follow-up, 2026-09-24 (partial):** A same-image layered/opaque A/B
comparison measures 2.4–5.1 ms less refresh work for Settings transitions, with
an unchanged root-menu control. Larger 160/320-row buffers were rejected after
idle and playback comparisons; the normal configuration retains 80 rows.
See [images, distributions and limitations](ui-latency-notes.md#settings-dim-card-rendering--2026-09-24).
These checks do not close physical layout, touch latency or tear-free scanout.

- [ ] **018f — Refactored menu under load:** Run
  `scripts/bench_menu_render.py --out logs/menu-loaded.json --image <flashed-bin>`
  with the serial logger and an ESP32 profiling image, first idle and then
  during playback/streaming and sample loading. Record both board image
  identities, RENDER/sysmon and heap/stack margins. Inspect root cards and all
  Settings tabs at 1280×800, including long values, header chips and the bottom
  scrolling rows. Check repeated same-control touches and Edit/Done after
  scrolling. **Pass:** no unsolicited scroll jump, clipping, corruption, lost
  controls, monotonic heap loss or additional audio underruns; unchanged
  settings do not repaint their cards. Record transition overruns and tearing
  separately; neither is closed by a clean LVGL snapshot.

**Softkey-bar follow-up, 2026-09-25 (host regression):** The fixed bar now survives
page transitions. A real-LVGL host regression confirms zero refreshes for an
identical row while changed labels and new callbacks still work; the ESP32
image builds.

**Softkey-bar idle benchmark, 2026-09-26 (partial):** Three matched ten-cycle
ESP32 runs (reuse/recreate/reuse) measured Settings entry at 166.55/181.00/166.39
ms median full transition and removed full-screen refreshes from root and
Settings entries with reuse. Image identities, refresh/pixel results and
limitations are in [the UI latency notes](ui-latency-notes.md#matched-idle-aba--2026-09-26).
The loaded, optical, tearing and sustained checks above remain deferred/open.

- [ ] **018g — Rotated framebuffer handoff:** Use the default handoff path
  with the 8-inch panel and a profiling image. Run the menu benchmark with
  `--verify-scanout`, both idle and during playback/streaming/loading; include
  focus movement, Edit/Done, scrolling, dialogs and rapid page changes. Inspect
  or film the physical panel during high-contrast transitions and moving meters.
  **Pass:** zero native-pixel mismatches, no presentation timeout, stale regions,
  corruption or visible split frames; no additional audio underruns, sustained
  heap loss or lost controls. Record transition timing separately from optical
  touch latency. Repeat on the normal image and record both MCU identities.
  **Blocker:** console-driven buffer checks cannot establish physical tearing;
  concurrent loading, broader-page coverage and sustained/optical checks remain.

**Frame-handoff follow-up, 2026-09-24 (partial):** Ten idle and ten loaded
transition cycles passed, plus local focus/Edit/Done and three synthetic-touch
tab cycles. Seventy-seven phase-end native-buffer comparisons returned zero
mismatches. Four resident looped notes plus SD audition retained zero sampled
underrun/drop counters; temporary voices, bindings and samples were removed.
All 484 ESP32 host tests passed, including rotation, damage preservation and
retirement ordering. See [full transition measurements and image identities](ui-latency-notes.md#full-page-transitions-and-native-scanout--2026-09-24).
The new path preserves front/back ownership but does not close 018g: physical
tearing, concurrent loading, long soak and Daisy image identity remain open.

**Initial run:** 2026-09-18, ESP32 debug build from `f63e590` (display code
unchanged by the subsequent documentation reconciliation in `1d5834b`),
firmware version 0.5.0. App SHA-256:
`25882810257a453cf78563a9cd0bc2d7e04141ec72513b0baa8087484fd5f7bc`;
ELF SHA-256:
`1ede590a3e934ae44f88412b58d1082944087950eb8b5644f8eb1de88ce07f23`.
Daisy was not flashed; its running image identity was not established and
no audio result is claimed.

- **018a failed:** ESP32 build and USB-JTAG flash succeeded with all write
  hashes verified. Serial startup selected the 8-inch JD9365 driver but did
  not reach touch/UI initialization; the screenshot request timed out.
- User observed a blink after flashing followed by a black/blank screen.
  A clean single-reader capture reproduced the stop after the driver's
  `I2C Bus V2 uses the externally initialized bus handle` message.
- After reset and six seconds of execution, OpenOCD halted CPU0 at
  `0x480cc472`. The matching ELF resolves this to
  `mipi_dsi_hal_host_gen_read_short_packet`, waiting on the DSI read-busy bit.
  The panel initialization reads its ID before sending the vendor sequence.
  The debugger resumed the board afterward; its RTOS backtrace was incomplete,
  so this identifies the active wait rather than proving the underlying cause.
- Local evidence (gitignored): `logs/display-build-20260918.log`,
  `logs/display-flash-20260918.log`, `logs/display-boot-clean-20260918.log`,
  `logs/display-openocd-20260918.log`, `logs/display-backtrace-20260918.log`.
  **Follow-up:** Confirm separate panel power and ribbon seating/orientation,
  power-cycle, then repeat startup. Investigate reset/read behavior if the DSI
  wait persists. Touch, brightness, rendering and audio/load cases remain open.

**Same-day follow-up:** The user found the ribbon connected to the camera
connector. Moving it to the display connector restored startup without a
firmware change: JD9365 ID `93 65 04`, GT9271 identification and UI initialization
all succeeded. This resolves the original read-busy blocker. **018a passed**:
`logs/display-correct-port-20260918.png` is a clean 1280×800 Main Menu snapshot.
The user reports a stable scrambled physical image that changes slightly with
touch; **018b remains failed**. A blue screen during debugger/reset diagnostics
returned to scrambling after a normal restart.

Live driver inspection confirmed native 800×1280, 24-bit RGB888 input/output,
two framebuffers and 90-degree rotation. A full framebuffer debugger dump timed
out and is not usable pixel evidence; the board was reset to restore execution.
An isolated RGB565 diagnostic build retained the same geometry, rotation and
timing. Neither the clean RGB888 snapshot nor touch response validated physical
rendering or touch accuracy.

**RGB565 result, 2026-09-18:** The diagnostic build and USB-JTAG app flash
passed; the user confirmed the physical display now works. The image was built
from `a123f96` with an external RGB565 SDK configuration (16-bit LVGL and BSP
colour format), app SHA-256
`5f3ef236d41adfa9bee0db280865331215afe7ce9e6ba8fb3f2a570d1160d5a7`.
RGB565 is now selected in both tracked SDK configuration files. The comparison
isolates the failure to the RGB888 path but does not establish the specific
driver, PPA or scanout cause. **018b is partial:** readable physical output is
confirmed; corner accuracy, colours/edges and multi-contact release tests remain
open, as do brightness/wake and load/soak checks.

Local evidence: `logs/display-rgb565-build.log`,
`logs/display-rgb565-flash.log`, `logs/display-rgb565-boot-20260918.log`,
`logs/display-rgb565-working-20260918.png`. The original RGB888 image is retained
in `logs/display-rgb888-baseline/` for a controlled future comparison.

### UI framebuffer inventory, 2026-09-21

Captured and visually reviewed **59 native 1280 × 800 screenshots**, covering
all current UI pages/tabs plus mapping, persistence and confirmation views.
Gallery: `logs/ui-pages-20260921/index.html`; portable bundle:
`logs/ui-pages-20260921.zip`. Manifest records the UI state for each image;
`capture-info.json` records normal, profiling-disabled images matching HV-028.
Serial image transfers with missing data were retried; final PNG dimensions
and manifest references validate. Existing contrast, clipping, stale text and
Main Menu scrolling issues were subsequently fixed and recaptured below.
This confirms framebuffer contents only; physical panel/touch/encoder checks
and the phase gate remain open. No files were saved during capture.

**UI polish recapture:** reviewed eleven affected views in
`logs/ui-polish-20260921/index.html` (portable bundle:
`logs/ui-polish-20260921.zip`): Main Menu first/last items, MIDI Diagnostics,
Pad Map assignment/naming, Songs, all three new modulation destinations and
Step Notes live-record instructions. Header context now ends before the meters;
disabled Song controls and Pad Map dialogs retain the dark palette. MIDI cards
explicitly disclose unavailable diagnostic fields; counter wiring was still open
at this capture and is now implemented with acceptance tracked in HV-032.
Manifest/PNG validation passes at 1280 × 800. `capture-info.json` records
the per-image firmware identity: HV-029's HIL image, followed by its final
Songs-only style correction. Both are profiling-disabled. Missing serial image
data was retried. These captures establish framebuffer layout, not physical
contrast, touch feel or rendering/audio behavior under load.

## HV-019 — Note-group allocation policy

*Note (2026-10-08): the oscillator-2, oscillator-mix and Wavetable steps in this entry are retired by Stage 1 of [the Voice/Preset roadmap](voice-preset-roadmap.md) (single-oscillator Instrument); the original acceptance history is kept below.*

**Per-pad allocation (Stage 5, 2026-10-08, open):** kit pads carry a pad limit,
a steal group and a Protect flag (host-tested planner, WXV 2.1, protocol 19).
Audible behaviour is unchecked:

- [ ] Pad limit: with a kick pad limited to one note group, hit it repeatedly
  while a cymbal rings. Each new kick replaces the previous kick (check for
  clicks) and the cymbal is not cut, even with the Kit cap and global pool far
  from full.
- [ ] Steal group: put closed, pedal and open hat pads in one steal group and
  fill the Kit cap. A new hat replaces the oldest hat, not the kick or snare.
- [ ] Protect: mark a cymbal pad Protected, then play enough other pads to hit
  the Kit cap and the global pool. The cymbal keeps ringing while other hits
  take unprotected victims; with only protected notes sounding, a further
  unprotected hit is refused. A protected pad with its own pad limit still
  replaces its own oldest hit.
- [ ] Persistence: Save the kit, reload it on another Track and repeat the
  three checks; Pad Sound shows the saved Pad limit, Steal grp and Protect.

**DP-007 stereo-tuning follow-up (2026-10-01, open):** stereo voices reuse one
coefficient preparation with independent per-channel state and unchanged
sub-block modulation cadence. Host exact-output tests cover 1,200 alternating
modulation/topology blocks, cutoff boundaries, slope/mode/drive, resets, channel
isolation and mismatched sample rates. All 1,058 Daisy host tests and both
normal/profile builds pass; ITCM decreases by 1,024 bytes in each configuration.
The two stereo control means are 199,076 / 199,095 cycles; candidate mean
is 197,745 (0.67% lower), with 52.6412% peak versus 54.1702% / 54.7017%.
The mono candidate/control means are 292,567 / 294,141. All five timed screens
pass without sampled underruns/drops or missing windows. Separate control and
candidate repeats stopped in setup with six/five dropped console bytes; they
supply no timing result and keep USB/control acceptance open. See the
[image identities and captures](callback-performance-log.md#2026-10-01--stereo-filter-preparation-dp-007).

- [ ] Repeat stereo/mono SVF and ladder sweeps and moving modulation through
  the physical output, including live topology switches and sound changes on
  release tails. Require the same stereo separation and no new click/noise.
- [ ] Extend the selected short DWT comparisons below to the full mixed-channel,
  independent-output and soak gates. Image layout differs; the short mean
  comparison does not isolate arithmetic from instruction-placement effects.


**DP-005 Pattern publication follow-up (2026-10-01, open):** ordinary edits
publish dirty steps/rows/header fields; full replacements and launches retain
their owned boundary. Host coverage includes 7,000 blocks against the previous
full-copy rescheduling policy, composed recording/step/row/header changes,
invalid operations and a 32-command edit/Play burst with immediate Stop.
Existing retrigger, launch, Song, persistence and lock regressions also pass.
The matched selected grid-edit screens each issue 960 additional step/lock
commands. Control/candidate peaks are 83.5000% / 76.5829%; candidate has zero
>=80% inner callbacks, coherent windows and no sampled underruns/drops.
Whole-image mean rises 0.33%; this is a short edit-tail comparison, not broad
capacity acceptance. See [DP-005 evidence](callback-performance-log.md#2026-10-01--narrow-pattern-publication-dp-005)
for image identities and workload limits.

- [ ] Repeat rapid physical grid/encoder lock edits plus live MIDI, Song stop,
  Pattern launch/load and SD activity. Include the full 32-command queue and
  repeated Play/Continue/locate controls. Record command/`seq_commit` stages and
  end-to-output timing. Require unchanged sample-offset order, release/Stop
  responsiveness, exact readback after each boundary and no stuck notes.
- [ ] Qualify the final combined/mixed-channel and one-hour workloads, independent
  output and listening. A short serial-injected editor screen does not establish
  full-queue arrival pressure, physical controls or the whole phase gate.


**DP-004 note-ledger placement follow-up (2026-10-01, open):** foreground
press/release serials now live in explicitly initialized CPU D2 storage;
callback events, held notes and overflow watermarks remain in DTCM. Host tests
exercise all 32 sources × 128 notes, dirty startup storage, serial-wrap refusal,
full-queue releases, independent ledgers and the existing Mono fallback cases.

Normal/profile builds and all Daisy tests pass. The normal link reduces DTCM
from 65,152 to 32,392 bytes (32,760 recovered including pointer/alignment cost);
CPU D2 increases to 239,424 bytes. The 64 KiB reserved stack is unchanged.
The same 90-second combined-load screen as DP-008 passes after a fresh boot:
`logs/stereo-0-ladder-20261001-153059.{json,log}`, profile BIN SHA-256
`d3857f06b14aea2eb56b691d6e909b5415ac4c370d1e91bf39f47f36a79d9b1d`.
There are 19 observed inner windows / 95,000 calls, no gaps or >=80% calls,
zero sampled underruns/drops; the outer mean is 293,030 and maximum 369,517
cycles (76.9827%). Stack free minimum remains 58,960 bytes. An earlier setup
attempt stopped on one console-dropped byte; preserve its failed `152851`
capture and `logs/dp004-setup-failed.log`. It is not a passing workload result.
See the [placement comparison](callback-performance-log.md#2026-10-01--foreground-note-ledger-placement-dp-004);
no speedup or full phase acceptance is claimed.

- [ ] On paired images, exercise physical USB/DIN/UI note sources concurrently,
  repeated pitches, queue saturation and delayed releases through Instrument
  changes, recording and resets. Require exact release identity, no stuck or
  cross-released notes and unchanged Mono fallback.
- [ ] Repeat the accepted callback workload with matched profiler settings and
  record DWT/map/stack evidence, then complete independent output, listening,
  mixed-channel and one-hour gates. Recovered DTCM does not authorize reducing
  the stack reserve or claim a callback speedup.


**DP-008 coherent-profiler follow-up (2026-10-01, open):** the foreground
consumes numbered immutable banks; a callback finishing during printing belongs
to the next report. Host boundary/64-bit/DWT-wrap and disabled/full/ready trace
tests pass, together with parser gap/rollover/malformed-record regressions.

The final QSPI/-O2 profile image (detail/ITM off), SHA-256
`3cfa3800f85e17b82e27f50d3758c157fb5dc9522ddd30c4a3c1ad5218d946cf`,
passes the selected 90-second eight-Mono/dual-oscillator/SD/recording/arp/live-input
screen. `logs/stereo-0-ladder-20261001-152133.{json,log}` retains 18 inner
windows / 90,000 calls, zero gaps or >=80% calls, no sampled underruns/drops,
and consecutive outer windows: 90,032 calls, mean 292,564, maximum 360,382
cycles (75.0796%). Heap reserve is 36,376 bytes and measured stack free minimum
58,960 of 65,536 bytes. See the [profiler evidence](callback-performance-log.md#2026-10-01--coherent-profiler-windows-dp-008)
for the comparison limits and initial layout screen. Firmware disassembly
confirms the handoff mask contains no loop/counter clearing; the optional ITM
translation unit compiles and has no readiness polling loop. This is selected
board coverage, not full capacity, SWO delivery, listening or output acceptance.

- [ ] Repeat the full accepted combined-load and mixed-channel workloads with
  a QSPI/-O2 profile image, detail and ITM off. Keep image hashes and raw captures;
  require consecutive outer `window_seq` and inner window IDs, consistent
  count/mean/range, no underruns and the existing capacity/output/soak criteria.
  Historical mutable-profiler captures remain diagnostic evidence; this fix
  does not retroactively qualify them.
- [ ] With optional ITM explicitly enabled, test absent, saturated and draining
  trace sinks while audio runs. Verify progress and drop counts without any
  waiting, measure its additional cost, then restore ITM off. Host sink tests
  do not establish SWO delivery or physical audio continuity.


**2026-09-30 implicit ladder reference — host only, listening pending:**
the [SSM2044 comparison](features/virtual-analog-filters.md#ssm2044-notes-and-runnable-comparison)
adds an offline nonlinear-loop variation and A/B renders. Six solver/core tests
and sixteen existing wrapper tests pass. No device image changes, DWT result,
circuit equivalence or capacity acceptance follow from that result.

**Reference listening setup:** run the linked renderer in the devcontainer;
use the same audio interface/headphones and modest level for each pair. Keep
the generated CSV with source commit and playback setup as evidence.

- [ ] Compare existing/implicit RMS-matched clean, driven, high-cutoff LP/HP/BP,
  seeded-oscillation and sweep files. Record distinguishability, preference,
  resonance pitch/decay and objectionable tones/clicks for each case. Compare
  raw files separately, retaining the CSV gain/peak values. Completion means
  all cases have recorded observations, including no audible distinction;
  it does not imply a better or more faithful filter.
- [ ] If a device candidate is pursued, first define bounded solving/failure
  behavior and DSP reservation weights. Record matched normal-QSPI image
  identities, DWT peaks/means and memory; repeat held-edit/transitions,
  stereo/multilayer mixtures and the full callback/one-hour workload gates.
  **Blocked on a device implementation and measured admission budget.**
  The offline 48-bisection reference is not ready for callback deployment.

Listening and device acceptance are unrun; existing capacity findings remain open.

**2026-09-29 follow-up candidates — rejected:** owned validated-layer snapshots
and shared exponent memoization pass 1,000 / 999 host tests but increase mean
callback cost. The latter's 75.14% first peak becomes 88.47% on repeat. Focused
burst scopes bound setup costs but miss that detail-OFF tail. See
[full evidence](callback-performance-log.md#2026-09-29--focused-sram-burst-scopes-and-rejected-memoization-trials).
No source from these trials is retained; capacity, fault diagnosis, output
continuity, listening and longer/mixed-channel acceptance remain open.

**2026-09-29 integrated SRAM candidate — provisional:** fresh integrated
reference peaks are 98.68% / 98.76%; the unpadded candidate gives 88.02% / 89.23%
and about 1.13% lower mean, with three >=80% blocks / 180,000 observed blocks.
All workload checks pass. A preceding debugger-attach attempt faulted after
readiness; the cause remains unresolved, despite exact SRAM copy readbacks
and successful subsequent debugger-free runs. See
[identities, fault evidence and results](callback-performance-log.md#2026-09-29--integrated-production-sized-sram-trial).
Keep fault reproduction, longer qualification, independent SSL output,
mixed-channel/one-hour, listening and active-import acceptance open.

**2026-09-29 incremental D2 qualification — target still unmet:** matched
sort/voice-setup helper relocation gives 75.13% / 76.82% short peaks, but the
identical image reaches **87.53%** over 605.9 seconds: seven >=80% callbacks /
605,000 observed blocks, zero >=90% or overruns, no missing windows. All workload
checks pass. See [image identities and complete evidence](callback-performance-log.md#2026-09-29--incremental-sram-helpers-and-longer-qualification).
This does not close independent output, integrated production-layout timing,
mixed-channel/one-hour, listening or active-import acceptance.

**2026-09-29 exact frame arithmetic — still partial:** 507 shared / 994 Daisy
tests and all builds pass without growing trigger records. Peaks repeat at
81.86% / 81.36%; the dense-group combination's 80.54% first peak does not repeat.
Neither meets the target or is adopted. See
[identities and results](callback-performance-log.md#2026-09-29--exact-source-frame-arithmetic-without-prepared-record-growth).
Integrated timing, independent output, mixed-channel soak and listening remain open.

**2026-09-29 planner representation trials — still partial:** native masks,
dense active-group scans and their combination pass 996/996/998 host tests,
but the near-target peaks fail to repeat. They are not adopted; see
[full counts and image identities](callback-performance-log.md#2026-09-29--bounded-admission-working-masks-and-dense-group-views).
Independent output, integrated qualification and full capacity/listening remain open.

**2026-09-29 broader D2 trial — still partial:** matched placement lowers mean
about 0.99% and >=70% counts from 1,521 to 831 across paired screens, but
90.12% / 90.34% peaks miss the target. It remains an unadopted diagnostic; see
[the comparison and image identities](callback-performance-log.md#wider-owned-code-sram-placement-partial-gain-not-adopted).
Production layout, independent output and full capacity/listening remain open.

**2026-09-29 admission helper trial — still partial:** helper inlining passes
994 tests but repeats at 97.51% / 97.35% peaks and is not retained. Address-matched
live-batch D2 placement repeats at 92.58% / 95.41%, with essentially unchanged
mean cost against its padded control; it is not retained either. See
[image identities and timing](callback-performance-log.md#2026-09-29--admission-helper-inlining-and-controlled-d2-placement).
No new independent output or full-load acceptance is claimed.

**2026-09-29 further burst trials — still partial:** event indices, compact sort
keys, step-granular recording publication, recording guards and publication
placement do not establish the requested peak margin and are not retained.
The coarser reference captures a 492,945-cycle callback with no recorded IRQ
overlap; capture processing accounts for only 1,520 cycles. See
[identities and results](callback-performance-log.md#2026-09-29--event-ordering-and-recording-publication-refinements).
The accepted reference remains `9f44a3bf` / primary `d5c2b797`; no new SSL output
capture, listening or full capacity acceptance is claimed.

**2026-09-28 bounded burst work — still partial:** the combined Track refresh,
held-key fallback, small-slot count and debug-USB priority changes pass 994 tests
and paired screens at 82.24% / 81.80%, with three total >=80% callbacks and no
observed overruns. The detail image still overruns; no 80% or output-continuity
pass is claimed. The additional empty-Track clear shortcut is rejected. See
[identities, comparisons and attribution](callback-performance-log.md#2026-09-28--bounded-burst-work-and-debug-usb-priority).
Integration onto the concurrent newer develop, longer mixed-channel capacity,
independent SSL continuity and physical listening remain open.

**2026-09-28 recording publication — still partial:** 993 tests and all three
builds pass. Paired detail-OFF screens reduce >=80% calls from 1,430 to 47,
confirmed against a fresh unchanged reference; peaks still exceed 100% and
mean cost rises about 1.1%. A one-byte detail control independently reduces
copy/commit cost ([identities and attribution](callback-performance-log.md#2026-09-28--recording-publishes-dirty-tracks)).
The committed combined recording/scheduler image passes paired short screens
with 19 total >=80% callbacks, but peaks at 84.4% / 102.3% and has two isolated
overruns. No new SSL continuity/listening acceptance is claimed. Full
capacity/soak remains open.

- [ ] **019j — Recording publication listening:** with the retained normal
  image, record and release notes while switching armed Tracks, record motion
  locks concurrently, erase held pitches, then replace/load the Pattern.
  **Pass:** post-step visibility and recorded gate durations remain correct;
  untouched Tracks and replacement content are preserved, with no audible
  discontinuity. Record image hashes, setup and evidence. Hands-on check deferred;
  automated functional screens do not close this listening requirement.

**2026-09-28 ordered-events follow-up — still partial:** the scheduler shortcut
passes 990 tests and reduces >=80% callback frequency about 15.9% in paired
short screens, but peaks remain 94.3% / 112.4%. Retain the bounded shortcut;
[exact evidence and limits](callback-performance-log.md#2026-09-28--strictly-ordered-scheduler-events).
The 80% target, combined-image retest, full soak and physical output/listening
acceptance remain open.

**2026-09-28 planner-count follow-up — still partial:** the incremental occupied-
slot count passes all 990 tests and both short workload screens but leaves
>=80% frequency unchanged and records an isolated overrun. It is rejected;
see [images and measurements](callback-performance-log.md#2026-09-28--incremental-admission-slot-count-rejected).
Full capacity, independent output continuity and listening remain open.

**2026-09-28 shared admission follow-up — still partial:** two full-workload
short screens pass functional assertions but show no headroom improvement;
the concrete helper is rejected ([images and counts](callback-performance-log.md#2026-09-28--shared-concrete-admission-helper-rejected)).
No additional listening/output-continuity acceptance is claimed.

**2026-09-28 placement follow-up — still partial:** six short combined-load
screens isolate ordinary live-batch relocation with matching unrelated symbol
addresses. Means/threshold frequency do not improve; the padded diagnostic is
not adopted. Lower candidate peaks against its padded control do not establish
production headroom or output continuity. See [images, counts and limitations](callback-performance-log.md#2026-09-28--address-controlled-ordinary-live-batch-placement).
The full mixed-channel/one-hour, physical output and listening gates remain open.

**2026-09-28 controlled DSP follow-up — still partial:** a handoff-focused
capture finds an 18,081-cycle combined refresh/application in a 315,494-cycle
callback. A one-byte A/B pair reduces local modulation-envelope setup but
five detail-OFF screens show no consistent whole-callback gain; the prepared
view is not adopted. See [images, counts, reboot-history controls and decision](callback-performance-log.md#2026-09-28--handoff-focused-capture-and-controlled-prepared-dsp-trial).
The prototype passes 993 tests; its data/API/selector changes are removed and
the accepted source and normal firmware are restored. Next measure remaining QSPI live admission
placement and scheduling work. Independent SSL output/listening, synchronized
SAI/IRQ attribution, 019a/019b/019e and active-import HV-042 remain open.

**2026-09-28 burst attribution — still partial:** two full-burst detail screens
pass functional assertions but peak at 570,831 / 573,423 cycles. New scopes
separate planner/materialization from actual acquired handoffs; normal and
detail-OFF images remain byte-identical. See [same-callback evidence](callback-performance-log.md#2026-09-28--burst-admission-and-handoff-attribution).
All 990 Daisy tests pass. Prepared DSP evaluation and broader handoff attribution
continue; independent SSL output/listening, synchronized SAI/IRQ tracing,
019a/019b/019e and HV-042 remain open. No capacity or physical gate closes.

**2026-09-28 lock-work follow-up — still partial:** seven matched 90-second
screens reject the compact position snapshot (+0.194% pooled mean) and retain
only the empty-lock fast return, whose -0.014% mean difference is within run
variation. Peaks still exceed the deadline. See [images, counts and exact
comparison limits](callback-performance-log.md#2026-09-28--parameter-lock-snapshot-and-empty-list-experiments).
All 990 Daisy tests pass, including repeated/reordered dual-source position
locks. These runs do not repeat the physical output check; prior partial-block
faults remain unresolved. Repeat independent output capture, normal-mix
listening and position-lock playback after deadline remediation. Complete
019a/019b/019e, synchronized SAI/IRQ attribution and HV-042 remain open.

**2026-09-28 independent output check — partial / continuity failure:** the
user-connected SSL 2+ Mk II captured the diagnostic left output on input 2.
A 20-second stable idle control passes; a 240-second loaded capture contains
two short anomalies consistent with 7–8 stale frames from the same DMA half's
previous cycle. The aligned reporting windows each contain an overrun, while
SD underruns remain zero. The initial full-block detector missed these faults;
the calibrated threshold and its remaining small-fault blind spot are recorded
in the [complete evidence and image identities](callback-performance-log.md#2026-09-28--independent-ssl-output-capture-and-partial-block-faults).
Normal firmware was restored. Repeat after deadline remediation; obtain a
synchronized SAI/IRQ trace for exact attribution. This checks the downstream
handoff on a diagnostic image, not normal mix correctness or human listening.
Complete 019a/019b/019e and HV-042 remain open.

**2026-09-28 trigger-copy follow-up — still partial:** six 90-second screens
reject the owned return-value candidate despite fewer default copies. Layered
control/candidate peaks reach 112.9027% / 112.4421%, with two/one isolated
inner overruns and zero sampled SD underruns. The [trial record](callback-performance-log.md#2026-09-28--owned-trigger-return-value-trial-rejected)
retains identities, counts and the separate pre-timing debug-reader failure.
Three-second SSL level checks confirm connected physical inputs, not continuity.
Independent output, listening, full mixed-channel/soak and HV-042 remain open.

**2026-09-28 measurement follow-up — still partial:** profiling images now report
complete inner-interval threshold/over-budget counts and consecutive runs, with
window IDs for missing reports. See the [counter trial](callback-performance-log.md#2026-09-28--callback-budget-frequency-and-observation-cost)
for image identities, observation cost and short board results. Repeat matched
candidate/control captures using the same instrumentation before interpreting
rare maxima; record counts, gaps, outer mean/maximum and the workload exercised.
These inner counts exclude final output conversion and event-to-entry delay.
Independent codec/SAI capture/listening, active import (HV-042), mixed-channel
capacity and full one-hour acceptance remain open; no gate closes here.

**2026-09-27 update — still partial:** clean `4bd8129` combined-load diagnostics
reached **121.8796%** of the callback deadline with detail OFF. The longer run
was stopped after the breach; two short detailed runs passed functional
assertions but exceeded the timing budget, including with USB debug IRQs moved
below audio. UART TX saturation was also observed. See the [measured workload,
same-block stages, image identities and evidence](callback-performance-log.md#2026-09-27--combined-load-deadline-breach-and-peak-attribution).
Repeat 019a/019b after remediation, with IRQ-overlap and entry-latency attribution,
heap/stack high-water and reduced diagnostic-log pressure. These results do not
validate active USB import (HV-042), listening or one-hour acceptance.

**2026-09-27 IRQ follow-up — still partial:** the [direct overlap capture](callback-performance-log.md#2026-09-27--direct-irq-overlap-and-exclusive-stage-attribution)
ran 90.146 seconds with functional checks passing. Its detail-image maximum
was 125.3244%; another winning block reached 120.5279% with no recorded IRQ
overlap or overflow. USB FS consumed 48,177 cycles inside the largest detailed
block. Corrected exclusive scopes show that the old shared trigger scope
overlapped live queue time. These measurements validate diagnostic attribution
on this workload, not normal-image capacity or true audio-event entry latency.

**2026-09-27 logging follow-up — still partial:** hot-path logging now defaults
OFF. Two matched-workload, detail-OFF 90-second screens reached **123.2863%**
and **125.8208%**, with no loop/note text and zero sampled stream underruns,
console RX drops or ISR log attempts. Functional checks pass; the callback
budget still fails. See the [logging comparison, images and evidence](callback-performance-log.md#2026-09-27--hot-path-logging-disabled).
Repeat stage/IRQ attribution with logging OFF, then remediate burst/render work
before the complete 019a/019b gates. Physical/listening, true entry-latency,
long soak and active-import checks remain open.

**2026-09-27 placement follow-up — still partial:** logging-OFF stage/IRQ
captures confirm a deadline breach without overlapping handlers. Refined scopes
locate substantial sequencer-driver and batch work. The concrete-driver ITCM
candidate reduces a comparable no-overlap burst from 626,833 to 536,905 cycles,
still above the deadline. Two detail-OFF repeats peak at **108.5129% / 108.8279%**
with zero sampled stream underruns and console drops; these short screens do
not close the capacity gate. See the [attribution and placement evidence](callback-performance-log.md#2026-09-27--logging-off-attribution-and-sequencer-driver-placement)
for exact images, workload, detail-OFF comparison and limitations. Repeat full
019a/019b after remaining CPU/IRQ remediation; listening, true event-entry
latency, runtime memory and active USB import remain open.

**2026-09-27 filter-inlining follow-up — still partial:** two matched detail-OFF
screens pass their functional checks but peak at **109.1752% / 105.3942%**.
Average cost falls slightly; peak ranges overlap the preceding image. See
[filter evidence](callback-performance-log.md#2026-09-27--filter-kernel-inlining)
for image identities and limitations. All full HV-019 gates remain open.

**2026-09-27 base-2 math follow-up — still partial:** replacing callback base-2
powers with libm `exp2f` reduces the two short-run means by about 3.2%. Peaks
are **105.3544% / 98.4008%**: one remains above deadline, and the passing short
repeat does not close capacity acceptance. Functional checks and final sampled
underrun/drop counters pass. See [math evidence](callback-performance-log.md#2026-09-27--base-2-exponential-library-trial)
for image identities, numerical limits and remaining full-load/listening gates.

**2026-09-27 foreground-pitch follow-up — still partial:** prepared Track
snapshots remove pitch conversion and temporary copying from callback
application. Two matched detail-OFF screens pass functional checks, but peak at
**109.3085% / 100.8819%**. Mean cost falls about 0.24%; neither the variable peaks
nor zero sampled underrun/drop counters close capacity acceptance. See
[prepared-pitch evidence](callback-performance-log.md#2026-09-27--foreground-live-pitch-preparation)
for image identities, memory cost and unrun listening/runtime-memory/soak gates.

**2026-09-27 lock-cache trial — rejected, gates still partial:** a two-entry
exact-value cache passed functional checks but increased short-run mean cost
about 0.30–0.37%, with peaks **104.8979% / 107.5650%**. The candidate was not
adopted; production retains the prepared-pitch build. See
[trial evidence](callback-performance-log.md#2026-09-27--exact-cutoff-and-pitch-lock-cache-trial-rejected)
for experimental image identities and comparison limits. Full 019a/019b,
physical listening, runtime memory and active-import validation remain open.

**2026-09-27 concrete live-drain follow-up — still partial:** the named ITCM
drain/observer lowers short-run mean callback cost about 4.0%. Functional checks
pass, but peaks **96.2419% / 103.1119%** still include a deadline breach. See
[placement evidence](callback-performance-log.md#2026-09-27--concrete-live-note-drain-placement)
for image identities, memory use and limits. Full 019a/019b, physical listening,
runtime memory and active-import gates remain open.

**2026-09-27 shared-batch trial — rejected:** a shared ITCM batch with named
function-table callbacks passes functional tests but increases short-run mean
callback cost about 0.73–0.79%. Peaks **97.6921% / 101.4221%** overlap the
concrete-drain reference and retain a breach. See the
[trial record](callback-performance-log.md#2026-09-27--concrete-shared-trigger-batch-trial-rejected).
The candidate is not adopted; all full HV-019 and physical gates remain open.

**2026-09-27 forced batch-inlining trial — rejected:** both short-run means
increase about 0.51%, with peaks **102.3179% / 97.8865%**. The verified ITCM
placement costs another 9,720 bytes and is not adopted. See the
[trial record](callback-performance-log.md#2026-09-27--forced-trigger-batch-inlining-rejected).
Full capacity, runtime memory, listening and active-import gates remain open.

**2026-09-27 named render-slice follow-up — still partial:** verified ITCM
placement lowers matched mean callback cost about 0.21–0.25%, while peaks
**102.4998% / 98.4840%** retain a deadline breach. Scratch accumulation is
unchanged; see [trial evidence](callback-performance-log.md#2026-09-27--named-render-slice-placement).
Full capacity/soak, runtime memory, physical listening and active-import gates
remain open.

**2026-09-27 direct accumulation — still partial:** 216 focused host tests and
all three builds pass. Two clean combined screens reduce mean callback cost
about 0.64%, with peaks **99.0794% / 93.7225%**, zero sampled stream underruns
and zero console/USB drops or ISR-log attempts. An earlier attempt aborted
before timing with four console RX bytes dropped; cause remains unisolated.
See [image identities and all evidence](callback-performance-log.md#2026-09-27--direct-voice-accumulation).
Scratch removal frees 384 normal AXI bytes; no runtime-memory or capacity gate
is closed. Host sample comparisons do not replace 019e below.

**2026-09-28 SAI dispatch placement — still partial:** all three ELF checks
verify the selected vendor chain in ITCM and early dependencies in QSPI. Matched
detail-ON screens reduce peak-associated median dispatch **22.22 → 8.87 µs**,
with an unattributed **26.47 µs** outlier. Per-IRQ attribution starts after
callback entry, so earlier preemption is not identified. Detail-OFF means are
effectively flat; peaks **101.4569% / 100.7275%** both breach 1 ms. All four
functional screens pass with zero sampled stream underruns/console drops and
final zero USB drops/ISR logs. See
[identities and comparison limits](callback-performance-log.md#2026-09-28--vendor-sai-dispatch-placement).
Neither complete IRQ service time, 019a/019b capacity, runtime memory nor
independent event-to-IRQ latency is accepted.

**2026-09-28 exp2f code-only trial — not retained:** all three builds and ELF
checks pass; two combined functional screens pass with zero sampled stream
underruns/console drops and final zero USB drops/ISR logs. Means are effectively
flat (0.045–0.075% lower); peaks **97.9079% / 99.4742%** do not establish
worst-case improvement or capacity acceptance. See
[startup audit, identities and evidence](callback-performance-log.md#2026-09-28--exp2f-code-placement).
The accepted SAI reference is retained; table placement is separate.

**2026-09-28 exponential table placement — still partial:** all three builds
and ELF checks pass, with identical coefficient bytes. Two combined functional
screens lower mean callback cost **0.68–0.70%**, with peaks **99.9667% /
99.8458%** and zero sampled stream underruns/console drops or final USB drops/
ISR logs. Retain the 328-byte ITCM table placement; code remains QSPI. See
[identities and evidence](callback-performance-log.md#2026-09-28--shared-exponential-table-placement).
The almost-full callback budget excludes dispatch/post-conversion; no capacity,
runtime-memory or physical-listening acceptance follows.

**2026-09-28 direct scheduler output — still partial:** all three builds and
31 focused host tests pass, including buffer boundaries, truncation, transport
transitions and clock-only calls. Matched combined screens lower mean callback
cost **0.40–0.41%** with peaks **98.6425% / 100.2960%**; the latter breaches
the deadline. Both functional runs have zero sampled stream underruns/console
drops and final zero USB drops/ISR logs. See
[identities, lifetime proof and evidence](callback-performance-log.md#2026-09-28--direct-scheduler-event-output).
Retain the staging removal; capacity, runtime stack and physical gates stay open.

**2026-09-28 prepared-map publication gating — still partial:** all three
builds and 39 focused tests pass, including same-address Mono refresh, null
invalidation and reset. Two combined functional runs reduce mean callback cost
**0.74–0.78%**, but peaks **100.9175% / 100.4365%** both breach 1 ms. Sampled
stream underruns/console drops and final USB drops/ISR logs are zero. See
[ownership proof, identities and evidence](callback-performance-log.md#2026-09-28--prepared-map-publication-gating).
Retain the gating; full capacity/soak, runtime memory and physical gates stay open.

**2026-09-28 region-fade cache trials — not retained:** both candidates pass
all three builds and 120 focused host tests. Ten new functional screens pass,
including a matched fade-enabled baseline and two workloads per candidate.
Borrowed caches regress both workloads; local copies improve fade-enabled means
**1.03–1.04%** but regress ordinary crossfade means **0.37–0.38%**, with 384 bytes
of extra DTCM. Restore the accepted renderer. Peaks include **106.9638%** on the
baseline and **113.2592%** on a candidate, despite zero sampled stream underruns/
console drops and final USB-drop/ISR-log counters. See
[identities, rejected patches and evidence](callback-performance-log.md#2026-09-28--per-source-region-fade-preparation).
Capacity, runtime memory, physical listening/MIDI and active-import gates stay open.

**2026-09-28 global LFO preparation — still partial:** all three builds and
18 focused tests pass, including tempo corrections and settings/reset transitions.
Two combined functional screens lower mean callback cost **0.70–0.72%**, with
peaks **99.6985% / 99.5413%**. Sampled stream underruns/console drops and final
USB-drop/ISR-log counters are zero. See
[identities and evidence](callback-performance-log.md#2026-09-28--global-lfo-invariant-preparation).
Retain the preparation; near-full budget, dispatch/output conversion, full-load
soak, runtime memory, HV-032 physical controls/listening and active import remain open.

**2026-09-28 arp rounded-boundary fix — still partial:** all three builds
and four focused arp tests pass, including a reproduced missing onset at frame
6,000 with 48 kHz / 120.001 BPM. Two combined functional screens pass with mean
cost **0.19–0.22% higher**, peaks **97.9788% / 98.5904%**, and zero sampled stream
underruns/console drops or final USB-drop/ISR-log counters. See
[identities, inlining guard and evidence](callback-performance-log.md#2026-09-28--arp-rounded-block-boundary-admission).
Retain the correctness fix; this 120 BPM screen does not validate physical
fractional-tempo onset timing. HV-031, capacity/soak and active import stay open.

**2026-09-28 shared scheduler/arp timebase — still partial:** all three
builds and 36 focused scheduler/arp tests pass, including exact frames at three
sample rates and fine/coarse tempo changes. Two 48 kHz combined screens have
flat mean cost (**+0.006% / -0.012%**) and peaks **96.8665% / 100.2115%**;
the latter breaches the deadline. Sampled stream underruns/console drops and
final USB-drop/ISR-log counters are zero. See
[identities and evidence](callback-performance-log.md#2026-09-28--shared-scheduler-and-arp-rate-preparation).
Retain the single timebase and remove the duplicate sample-rate assumption;
no speed, capacity or physical MIDI/onset acceptance is claimed.

**2026-09-28 Pattern idle experiment — rejected, gate still partial:** all
three builds and 16 focused Pattern/Song tests pass. Two combined functional
screens pass, but mean cost rises **0.49–0.53%**, with peaks **98.9629% /
99.6792%**. Sampled stream underruns/console drops and final USB-drop/ISR-log
counters are zero. See [identities and evidence](callback-performance-log.md#2026-09-28--idle-pattern-exchange-fast-path).
The original implementation is restored; no capacity, soak or physical
acceptance is implied. Active USB import remains untested in these screens.

**2026-09-28 reusable event/selection arrays — still partial:** all three
builds and 61 focused scheduler/arp/map/admission tests pass. Two combined
functional screens reduce mean cost **1.17–1.18%**, with peaks **98.8485% /
98.1442%** and zero sampled stream underruns/console drops or final USB-drop/
ISR-log counters. See [ownership proof, memory costs and image evidence](callback-performance-log.md#2026-09-28--reusable-callback-event-and-selection-storage).
Retain the arrays: normal AXI static margin is now **9,280 bytes** and detailed
margin **3,768 bytes**, with DTCM static use unchanged at **62,208 bytes**.
The smaller callback stack is a separate memory region and cannot compensate
for AXI exhaustion. Full runtime memory/soak, physical acceptance and active
USB import remain open; include these tighter margins in 019b checks.

**2026-09-28 inline timestamp trials — rejected, gate still partial:** plain
and compiler-barrier inline reads build in all three configurations and pass
four combined functional screens. Means regress **0.20–0.22%** / **0.13–0.14%**;
plain-inline peaks are **100.6290% / 97.6004%**, barrier peaks **98.7029% /
99.1333%**. Sampled stream underruns/console drops and final USB-drop/ISR-log
counters are zero. See [compiler-boundary limitations, hashes and evidence](callback-performance-log.md#2026-09-28--inline-dwt-timestamp-experiments).
The original out-of-line timestamp is restored. The over-budget peak, full
capacity/soak/runtime memory and active-import gate remain open.

**2026-09-28 empty command guard — rejected, gate still partial:** all three
builds and three queue tests pass. Two combined screens raise mean cost
**0.13–0.14%**, with peaks **97.6412% / 100.5190%**. A fresh byte-identical
accepted-reference control returns within **0.052%** of the earlier means,
with a **98.8360%** peak. All sampled stream underruns/console drops and final
USB-drop/ISR-log counters are zero. See [durations, image identities and evidence](callback-performance-log.md#2026-09-28--empty-command-queue-initialization).
Restore the original queue path. No capacity, soak, physical or active-import
acceptance is claimed; the new deadline breach remains recorded.

**2026-09-28 sine-code placement — rejected, gate still partial:** all three
builds and 32 LFO tests pass; the linked kernel moves to ITCM with the table
unchanged in QSPI. Two combined screens show no useful mean gain (**+0.10–0.11%**
against the paired reference), with peaks **97.6158% / 99.9860%**. Sampled stream
underruns/console drops and final USB-drop/ISR-log counters are zero. See
[startup audit, table identity, image hashes and evidence](callback-performance-log.md#2026-09-28--cmsis-sine-code-placement).
The kernel remains in QSPI. No capacity, soak, listening or active-import
acceptance is claimed; sine-table placement remains independently unmeasured.

**2026-09-28 sine-table placement — still partial:** all three builds and
32 LFO tests pass, with byte-identical lookup data in ITCM and the kernel in
QSPI. Two combined screens reduce mean cost **0.27–0.32%** depending on paired/
fresh reference, with peaks **94.4079% / 92.8802%**. Sampled stream underruns/
console drops and final USB-drop/ISR-log counters are zero. See
[startup proof, memory budgets, hashes and evidence](callback-performance-log.md#2026-09-28--cmsis-sine-table-placement).
Retain the table, using **56,856 / 56,976 / 56,864 bytes** of ITCM in normal/
detail-OFF/detail-ON builds. AXI and static DTCM are unchanged. These short
screens do not pass capacity/soak, physical acceptance or active USB import.

**2026-09-28 mixer-ramp preparation — still partial:** 28 shared mixer tests
preserve exact gain values and settling across sample rates, changing/zero block
sizes, target changes and reset. All three Daisy builds fit. Paired combined
screens reduce mean cost **0.23–0.24%**, with peaks **94.3973% / 97.6965%**.
Sampled stream underruns/console drops and final USB-drop/ISR-log counters are
zero. See [identities, memory and evidence](callback-performance-log.md#2026-09-28--exact-mixer-mute-ramp-preparation).
Retain the cache; mute/Scene listening remains under HV-006 and the existing
019e comparison, and capacity/soak/active USB import remain open.

**2026-09-28 recorder batching — still partial:** ten recorder tests include
480 partition cases and concurrent block publication; all three builds fit
without RAM/ITCM growth. Paired combined screens lower whole-run mean cost
**0.38–0.40%**, with peaks **95.7635% / 94.5721%**. Each captures 960,000 internal
mix frames with zero capture errors; sampled stream underruns/console drops and
final USB-drop/ISR-log counters are zero. See [durations, hashes and evidence](callback-performance-log.md#2026-09-28--contiguous-recorder-copies).
Retain batching. Recording content/listening remains HV-030; these screens do
not pass capacity/soak, runtime memory or active USB import.

**2026-09-28 disabled-CV guard — rejected, gate still partial:** all three
standard builds, a separate enabled-CV compile and thirteen mailbox/envelope
tests pass. Matched combined means regress **0.63–0.67%**; peaks are
**100.6462% / 96.9052%**. Sampled stream underruns/console drops and final USB-drop/
ISR-log counters are zero. See [hashes, workload and evidence](callback-performance-log.md#2026-09-28--disabled-analog-cv-mailbox-work).
Restore the existing callback path. The deadline breach remains recorded;
no capacity/soak, physical analog or active-import acceptance is claimed.

**2026-09-28 SVF preparation — both variants rejected, gate still partial:**
42 filter tests and all three builds pass for each variant. Refresh-on-selection
lowers means 0.37–0.41% across SVF/ladder, but raises paired run peaks (ladder
**99.7329% / 99.4015%**) and grows ITCM by about 1.2 KiB. The smaller cached-g
variant regresses SVF means **0.45–0.46%** and adds 64 DTCM bytes. Six candidate
screens capture 960,000 frames each with zero capture/stream/console errors;
final USB-drop/ISR-log counters are zero. See [image identities, window maxima
and limitations](callback-performance-log.md#2026-09-28--inactive-svf-stage-and-ladder-retune-experiments).
Original filters remain. No capacity/soak, physical listening or active-import
acceptance is claimed. The linked ladder already elides the duplicate loop
calculation; no source rewrite or gain is claimed for that existing behavior.

**2026-09-28 hot-state DTCM trials — not retained, gate still partial:**
43 focused mixer/master/meter tests and all three builds pass. Combined placement
uses 624 more DTCM bytes and regresses means **0.25–0.35%**; master-only means are
flat. Four candidate screens pass their functional checks with zero capture,
stream, console, USB-drop and ISR-log counters. The fresh reference peak of
**100.7467%** remains a deadline breach; candidate peaks are **98.7819% / 96.1887%**
and **92.9206% / 98.3521%** respectively. See [identities, initialization proof,
budgets and limitations](callback-performance-log.md#2026-09-28--callback-private-mixer-state-in-dtcm).
Original AXI placements remain. Short timing screens do not establish improved
tails or pass continuous metering, physical listening, runtime-memory,
capacity/soak or active USB import acceptance.

**2026-09-28 modulation-table views — both rejected, gate still partial:**
Each variant passes 109 voice-manager tests and all three builds, preserving
per-slice sources/destinations and LFO-rate feedback. Generic and concrete
provider means regress **0.43–0.47%** and **0.83–0.88%** respectively. Observed
peaks are **88.9158% / 97.7588%** and **90.1988% / 96.9702%**; lower short-run
maxima do not prove a reliable tail benefit. All four screens pass functional
checks with zero capture/stream/console errors and final USB-drop/ISR-log
counters. See [identities, stack costs, workload limits and evidence](callback-performance-log.md#2026-09-28--one-modulation-table-view-per-track-per-callback).
Existing resolution is restored. The reference **100.7467%** breach and all
capacity/soak, runtime-memory, physical/listening and active-import gates remain.

**2026-09-28 CPU telemetry consolidation — retained, gate still partial:**
Four statistics tests and all three builds pass; linked callback code removes
both duplicate TIM2 reads and static DTCM falls eight bytes. Matched outer-zone
means are effectively flat (**0.040% / 0.017% lower**), with candidate peaks
**95.9856% / 98.3817%**. Both exceed the fresh controls; neither tail improvement
nor a meaningful headroom gain is established. All four control/candidate screens
pass functional checks with zero capture/stream/console errors and final
USB-drop/ISR-log counters. See [interval boundary, image identities and evidence](callback-performance-log.md#2026-09-28--cpu-telemetry-from-the-existing-dwt-interval).
Retain the single-counter accounting with existing 1 Hz smoothing/min/max.
Earlier deadline breaches and capacity/soak, runtime-memory, physical/listening
and active-import gates remain open; use outer profiling for cost comparisons.

**2026-09-28 powf logarithm-table trial — rejected, gate still partial:**
All three builds preserve the original 296-byte coefficients in aligned ITCM
and pass first-use ordering audits. Matched means regress **0.356% / 0.345%**;
peaks are **95.3615% / 99.3983%**. Both screens pass functional checks with zero
capture/stream/console errors and final USB-drop/ISR-log counters. See
[identities, placement and evidence](callback-performance-log.md#2026-09-28--original-powf-logarithm-table-in-itcm).
The table returns to QSPI. Earlier deadline breaches and capacity/soak,
runtime-memory, physical/listening and active-import gates remain open.

**2026-09-28 powf code-only trial — rejected, gate still partial:**
All three builds and startup audits pass; the 840-byte implementation reaches
ITCM while its logarithm table stays in QSPI. Matched callback means regress
**0.252% / 0.283%**, with peaks **92.1146% / 98.5487%** and no repeatable tail
gain. Both screens pass functional checks with zero capture/stream/console
errors and final USB-drop/ISR-log counters. See [identities and evidence](callback-performance-log.md#2026-09-28--isolated-powf-code-in-itcm).
Restore the QSPI implementation. Earlier deadline breaches and capacity/soak,
runtime-memory, physical/listening and active-import gates remain open.

**2026-09-28 tanf wrapper/kernel — retained, gate still partial:**
Three builds and linked startup audits pass. Matched means fall
**0.150% / 0.185%** (0.89 / 1.10 µs); peaks are **91.7173% / 97.3492%**.
Both screens pass functional checks with zero capture/stream/console errors
and final USB-drop/ISR-log counters. See [image identities, placement and evidence](callback-performance-log.md#2026-09-28--tanf-wrapper-and-kernel-in-itcm).
Retain unchanged math in ITCM, with range helpers still in QSPI. The repeat
remains near the deadline; no dependable tail or full capacity gain is proved.
Earlier breaches and capacity/soak, runtime-memory, physical/listening and
active-import gates remain open.

**2026-09-28 foreground RMS roots — rejected, gate still partial:**
Three builds pass with unchanged static RAM and 112–136 fewer ITCM bytes.
Matched callback means regress **0.572% / 0.583%**; peaks are
**96.5767% / 92.8250%**. The original normal path already uses hardware roots,
with QSPI calls only as error fallbacks. Both screens pass functional checks
with zero capture/stream/console errors and final USB-drop/ISR-log counters.
See [image identities, linked-code evidence and measurements](callback-performance-log.md#2026-09-28--output-rms-roots-in-the-foreground).
Restore callback RMS calculation. Earlier breaches and capacity/soak,
runtime-memory, physical/listening and active-import gates remain open.

**2026-09-28 concrete voice LFO placement — retained, gate still partial:**
Fourteen focused tests, three builds and linked startup audits pass. Clean
paired means fall **0.371% / 0.365%** (2.20 / 2.16 µs), with peaks
**97.5962% / 96.9981%**. Both clean screens pass with zero capture/stream/
console errors and final USB-drop/ISR-log counters. The first attempt failed
before timing with **three console input bytes dropped**; preserve that finding
and its clean-flash repeats, not just successful captures. See [all attempts,
identities and evidence](callback-performance-log.md#2026-09-28--concrete-voice-lfo-code-in-itcm).
Retain placement with unchanged math and state. Console-input attribution,
earlier deadline breaches and capacity/soak, runtime-memory, physical/listening
and active-import gates remain open.

**2026-09-28 concrete global LFO placement — retained, gate still partial:**
[Paired placement screen](callback-performance-log.md#2026-09-28--concrete-global-lfo-tick-in-itcm)
records unchanged DSP/state with linked Tick in ITCM in all three builds.
Four focused tests and startup audits pass. Two 90-second combined ladder runs
reduce mean callback cycles 2.224% / 2.228% (13.12 / 13.14 µs); peaks are
97.6894% / 94.2317%, with no consistent paired peak improvement. Each completes
135 MIDI bursts, one Pattern file cycle and 960,000 captured frames without
capture errors; stream/console/USB/ISR counters are zero. All image identities
and raw capture paths are in the linked record. Prior deadline breaches and the
separate console-input setup failure remain recorded. Full capacity/soak,
runtime-memory, physical/listening and active-import gates remain open.

**2026-09-28 firmware-target LTO — rejected, gate still partial:**
[Linked audits and paired screens](callback-performance-log.md#2026-09-28--firmware-target-link-time-optimization)
record three successful builds and intact startup/strong HAL/vector/wrapper
behavior, but concrete hot code moves back to QSPI. Mean callback cycles
regress **6.435% / 6.439%**, with peaks **145.7544% / 148.3190%**.
Clean repeats complete the workload with zero capture/stream/console errors
and USB-drop/ISR-log counters; the functional pass is not deadline acceptance.
An initial untimed setup failure with one console-input byte dropped is also
preserved. Restore non-LTO. Prior breaches, console-input attribution, full
capacity/soak, runtime-memory, physical/listening and active-import gates stay open.

**2026-09-28 foreground recording normalization — rejected, gate still partial:**
[Snapshot model, identities and paired evidence](callback-performance-log.md#2026-09-28--recording-normalization-in-foreground-snapshots)
record eight passing focused tests and three builds. Linked Process loses two
64-bit divisions, but larger snapshots add 64 bytes to the recording session.
Paired whole-workload means regress **0.482% / 0.488%**; peaks are
**94.2169% / 96.7744%**, with opposing paired changes. Both runs complete with
zero capture/stream/console errors and USB-drop/ISR-log counters. Capture runs
for its 20-second limit within the 90-second screens; this is not continuous
recording acceptance. Restore original code/storage. Prior breaches, console
attribution, capacity/soak, runtime-memory, physical/listening and active-import
gates remain open.

**2026-09-28 scheduler anchor conversion cache — rejected, gate still partial:**
[Exact cache model, identities and measurements](callback-performance-log.md#2026-09-28--scheduler-frame-anchor-conversion-cache)
record 78 passing scheduler/transport tests and three builds. Linked conversion
sites decrease, but paired whole-callback means are flat (**+0.021% / +0.020%**);
peaks **97.2577% / 96.4571%** do not establish a consistent improvement.
Both runs complete with zero capture/stream/console errors and USB-drop/ISR-log
counters. Restore the original scheduler state. Event/gate-deadline caching is
a separate experiment requiring complete invalidation. Prior breaches,
console-input attribution, capacity/soak, runtime-memory, physical/listening
and active-import gates remain open.

**2026-09-28 tanf range-reduction placement — rejected, gate still partial:**
[Linked placement, startup audits and paired evidence](callback-performance-log.md#2026-09-28--tanf-range-reduction-code-in-itcm)
record 51 passing focused tests and three builds. Mean callback cycles rise
**0.177% / 0.192%** for 608 more ITCM bytes. Peaks are **97.3700% / 87.6548%**,
but the worst is essentially unchanged from the reference's 97.6894%; two
short screens do not establish dependable worst-case headroom. Both runs have
zero capture/stream/console errors and USB-drop/ISR-log counters. Restore only
the range helper to QSPI; accepted wrapper/kernel placement remains. Large-angle
paths are unmeasured. Prior breaches, console-input attribution, capacity/soak,
runtime-memory, physical/listening and active-import gates remain open.

**2026-09-28 cutoff exp2 mapping — rejected, gate still partial:**
[Numerical sweep, image identities and fresh controls](callback-performance-log.md#2026-09-28--cutoff-lock-exp2-mapping)
record eight passing tests and three builds. Candidate means are effectively
flat (**-0.001% / +0.011%**) against fresh controls; peaks **88.4102% / 95.4675%**
versus **88.0421% / 96.8946%** change in opposite directions. All four screens
have zero capture/stream/console errors and USB-drop/ISR-log counters. Restore
the original cutoff mapping; host numerical coverage does not establish physical
response/listening acceptance. Earlier breaches, console-input attribution,
capacity/soak, runtime-memory, physical/listening and active-import gates remain open.

**2026-09-28 modulation exponential polynomial — rejected, gate still partial:**
[Numerical/placement evidence, identities and paired measurements](callback-performance-log.md#2026-09-28--scalar-modulation-exponential-polynomial)
record 136 passing focused tests and three startup-audited builds. Means rise
**0.280% / 0.285%**, with mixed peaks **95.5652% / 90.8067%**. Numerical sweeps
meet the existing 1.2e-7 bound; this does not establish target-wide numerical or
listening acceptance. Both screens have zero capture/stream/console errors and
USB-drop/ISR-log counters. Restore libm and retain its accepted ITCM table.
Earlier breaches, console-input attribution, capacity/soak, runtime-memory,
physical/listening and active-import gates remain open.

**2026-09-28 bounded sine polynomial — rejected, gate still partial:**
[Numerical bounds, linked placement, identities and timing](callback-performance-log.md#2026-09-28--bounded-lfo-sine-polynomial)
record 140 passing focused tests and three startup-audited builds. Means rise
**0.307% / 0.311%** for 208 more ITCM bytes; peaks **96.9169% / 94.3725%** show
no consistent improvement. Both screens have zero capture/stream/console errors
and USB-drop/ISR-log counters. Restore CMSIS and retain its accepted ITCM table.
The numerical sweep does not replace listening or full-load validation. Earlier
breaches, console-input attribution, capacity/soak, runtime-memory, physical/
listening and active-import gates remain open.

**2026-09-28 Mono capacity count — rejected, gate still partial:**
[Ownership, linked code, identities and matched comparisons](callback-performance-log.md#2026-09-28--mono-held-key-capacity-count)
record 22 passing focused tests and three builds without static RAM growth.
Callback means rise 0.163% / 0.169%; the worst peak rises from 96.15% to 97.78%.
Both screens complete MIDI bursts, file cycling and 20-second internal capture
with sampled/final counters zero. The candidate is restored. Full 64-key ledger
behavior is host-tested only; this workload does not fill that ledger. A future
full-ledger timing comparison needs matched controls. Earlier breaches and all
full-load, physical/listening and active-import acceptance remain open.

**2026-09-28 LFO sample-rate limits cache — rejected, gate still partial:**
[Ownership, linked code, identities and pitch-follow comparisons](callback-performance-log.md#2026-09-28--voice-lfo-sample-rate-limits-cache)
record 121 passing focused tests and three builds. With pitch-follow verified
ON in every LFO, means rise **0.174% / 0.193%**. Peaks **88.7858% / 95.9194%**
are both lower, but worst-case headroom is effectively unchanged from 96.1458%.
All four candidate/reference screens have zero capture/stream/console errors
and USB-drop/ISR-log counters. Restore the cache implementation; retain the
optional benchmark flag with default OFF. Earlier breaches, console-input
attribution, capacity/soak, runtime-memory, physical/listening and active-import
gates remain open.

**2026-09-28 committed release summary — rejected, gate still partial:**
[Ownership, boundary tests, identities and timing](callback-performance-log.md#2026-09-28--committed-sequence-release-summary)
record 65 passing focused tests and three builds without static RAM growth.
Means rise **1.559% / 1.554%**; peaks rise to **98.2340% / 98.5704%**. Both
screens complete bursts, file cycling and internal capture with zero sampled/
final error counters. Restore the row scan. Pending edits must remain inaudible
until their existing commit boundary in any future summary. Earlier breaches
and all full-load, physical/listening and active-import acceptance remain open.

**2026-09-28 inline LFO idle paths — rejected, gate still partial:**
[Scope, linked code, identities and fresh controls](callback-performance-log.md#2026-09-28--inline-voice-lfo-idle-paths)
record 121 passing focused tests and three builds. Means rise **0.166% / 0.164%**
against fresh controls; peaks **94.6290% / 97.0325%** have opposing changes.
All four screens complete bursts, file cycling and internal capture with zero
sampled/final error counters. The supported workload uses enabled LFOs, not a
user Off mode. Restore the existing ITCM Advance. Earlier breaches and all
full-load, physical/listening and active-import acceptance remain open.

**2026-09-28 guarded arp insertion — rejected, gate still partial:**
[Ordering contract, linked code, identities and timing](callback-performance-log.md#2026-09-28--bounded-arp-insertion-with-original-tie-ordering)
record 43 passing focused tests and three builds. Means rise **0.442% / 0.429%**;
peaks **91.7223% / 91.4935%** improve the observed worst but have mixed paired
changes. Both screens complete bursts, file cycling and internal capture with
zero sampled/final counters. Restore the existing sort. Full 64+16 event bounds
are host-tested, not measured with sixteen active arps on device. Any future
burst comparison must preserve equal-key admission order and use matched
controls. Earlier breaches and all full-load, physical/listening and active-
import acceptance remain open.

**2026-09-28 arpeggiator order cache — rejected, gate still partial:**
[Invalidation, linked state, identities and timing](callback-performance-log.md#2026-09-28--cached-arpeggiator-pitch-ordering)
record 43 passing focused tests and three builds. Means rise **0.081% / 0.063%**;
peaks **94.7298% / 87.6485%** are slightly lower, without dependable tail
qualification. Both screens complete bursts, file cycling and internal capture
with zero sampled/final counters. Restore the original sort. The workload uses
one active arp; any full-chord/sixteen-arp comparison needs matched controls.
Earlier breaches and all full-load, physical/listening and active-import
acceptance remain open.

**2026-09-28 primary-event deadlines — rejected, gate still partial:**
[Mapping rules, linked code, identities and timing](callback-performance-log.md#2026-09-28--cached-primary-event-frame-deadlines)
record 110 passing focused tests and three builds. Means improve **0.185% /
0.187%**, but both paired peaks worsen to **97.7133% / 91.6675%**. Restore
original scheduling. Both clean screens finish bursts, file cycling and capture
with zero sampled/final counters. An earlier untimed setup dropped five console
input bytes; its failed capture/counters are preserved separately. Any revisit
must compare bursts and external-MIDI-servo timing as well as internal-clock
means. Earlier breaches, console-input attribution and all full-load,
physical/listening and active-import acceptance remain open.

**2026-09-28 voice gate deadlines — rejected, gate still partial:**
[Ownership, linked state, identities and melodic timing](callback-performance-log.md#2026-09-28--cached-voice-gate-deadlines)
record 230 passing focused tests and three builds. Fresh controls use two
four-lane Poly Tracks with 96-tick gates, rather than ungated drum rows.
Candidate means rise **0.719% / 0.720%**, with worse paired peaks **93.4783% /
94.5731%**. All four screens complete bursts, file cycling and capture with
zero sampled/final counters. Restore original gate calculations and DTCM
usage. Exact release timing is host-tested; external MIDI timing and all
full-load, physical/listening and active-import acceptance remain open.

**2026-09-28 prepared source fades — rejected, gate still partial:**
[Rate/lock semantics, ARM layouts, identities and timing](callback-performance-log.md#2026-09-28--foreground-source-fade-frame-preparation)
record 307 Daisy and six shared tests plus three builds. Fresh controls show
mean regressions **1.494% / 1.536%**; lower observed peaks **96.8554% / 87.2685%**
do not qualify reliable tail savings. All four screens finish bursts, file
cycling and capture with zero sampled/final counters. Restore callback
conversion and original 312-byte records. The measured workload has active
crossfades and zero fade-in/out; any revisit after record compaction needs both
ordinary and fade-enabled comparisons. Earlier breaches and all full-load,
physical/listening, external-MIDI and active-import acceptance remain open.

**2026-09-28 compact prepared zones — rejected, gate still partial:**
[Ownership, equivalence, ARM layouts and matched timing](callback-performance-log.md#2026-09-28--compact-prepared-zone-records)
record 292 focused tests and three builds. Four maps save 799,744 SDRAM bytes,
but means rise **1.553% / 1.559%**. Observed peaks **92.3073% / 93.1817%**
do not establish reliable tail savings. Both screens complete bursts, file
cycling and capture with zero sampled/final counters. Restore original records;
direct output accumulation remains active. Any record-split revisit must avoid
the extra full-template/source copy and repeat timing before adding derived DSP
state. Earlier breaches and all full-load, physical/listening, external-MIDI
and active-import acceptance remain open.

**2026-09-28 typed compact composition — rejected, gate still partial:**
[Typed ownership, linked copies, identities and fresh controls](callback-performance-log.md#2026-09-28--typed-compact-trigger-composition)
record all 976 Daisy tests passing and three builds. Four maps save 814,080
SDRAM bytes, but means rise **0.974% / 0.961%** and paired peaks are mixed
(**86.6388% / 90.7575%** versus **97.9406% / 85.5121%**). All four screens
finish bursts, file cycling and capture with zero sampled/final counters.
Restore original records; direct accumulation remains active. The one-layer
workload does not qualify full-zone pressure, and zero stream underruns/internal
recording do not establish output continuity. Earlier breaches, independent
output capture/listening, external-MIDI, full-load/soak and active-import gates
remain open.

**2026-09-29 sample-memory diagnostic — gate still partial:**
The [byte-controlled source comparison](callback-performance-log.md#2026-09-29--byte-controlled-resident-sample-memory-comparison)
passes four interleaved 90-second screens and 998 Daisy tests. SRAM reduces
mean about 0.54%, but peaks remain 86.90% / 86.58%. The diagnostic reserves and
copies one 512-frame fixture per boot; it is not retained as a production cache.
No new SSL acquisition was made. Output continuity, the provisional D2 fault,
longer/full load, physical listening and complete HV-019 acceptance stay open.

**2026-09-29 batch grouping/frame arithmetic — gate still partial:**
The [integrated independent trials](callback-performance-log.md#2026-09-29--owned-batch-group-cache-and-integrated-exact-frame-arithmetic)
pass four 90-second screens. Group-cache peaks are 83.89% / 84.89%; exact-frame
peaks are 75.05% / 88.86%. No candidate reaches repeatable sub-80% peaks, and
neither is adopted. Combined/longer timing, output capture, the provisional
SRAM fault, listening and full capacity acceptance remain open.

**2026-09-29 source reset/cache retention — rejected, gate still partial:**
The [independent reset/memo trials](callback-performance-log.md#2026-09-29--source-reset-and-retained-exponent-cache-trials)
pass four 90-second screens and 998 Daisy tests per candidate. Peaks remain
86.9–88.7%, with negligible mean change. Original behavior is restored; there
is no new independent output acquisition. Longer/full load, output continuity,
physical listening and the provisional SRAM fault remain unresolved.

**2026-09-29 render-offset trial — rejected, gate still partial:**
The [loop-start comparison](callback-performance-log.md#2026-09-29--starting-the-render-loop-at-the-active-offset-rejected)
passes 997 Daisy tests and two workload screens, but mean rises about 5.04%
and peaks are 92.00% / 79.70%. Original code is restored. No output acquisition
was made; the 80% target and complete output/listening/capacity gates stay open.

**2026-09-29 combined burst trial — gate still partial:**
The [group-cache/exact-frame combination](callback-performance-log.md#2026-09-29--combined-group-cache-and-exact-frame-arithmetic-not-retained)
passes 998 Daisy / 514 shared tests and two workload screens. Peaks remain
86.65% / 83.10%, with no mean gain. It is not retained; longer/full load,
independent output, physical listening and the provisional SRAM fault stay open.

**2026-09-29 runtime-helper placement — promising short pair, gate partial:**
The [matched runtime-helper comparison](callback-performance-log.md#2026-09-29--address-controlled-runtime-helper-sram-placement)
reduces mean about 0.33% and repeats at 75.30% / 75.66% peaks. The padded
diagnostic is not adopted: integrated and longer-load timing, independent
output, the provisional SRAM fault and full capacity/listening gates remain
open. The initially unsafe shared constructor dependency was excluded before
any flash; retain the startup and narrow unwind-descriptor constraints.

**2026-09-29 two-body ITCM trial — not retained, gate partial:**
The [matched live-batch placement](callback-performance-log.md#2026-09-29--matched-two-body-live-batch-itcm-placement-not-retained)
passes four workload screens and all build/address checks. Mean changes only
about -0.03%, and candidate peaks remain 82.81% / 94.18%. The layout is not
retained. Independent output, longer/full load, listening and full HV-019
acceptance remain open.

**2026-09-29 integrated runtime helpers — partial gain, gate open:**
The [unpadded retest](callback-performance-log.md#2026-09-29--integrated-runtime-helper-placement-partial-gain)
passes two screens at 74.96% / 85.68% peaks, with about 0.61% lower mean than
the earlier D2 pair. This does not qualify the 80% target. No SSL acquisition
was made; the debugger fault, independent output, longer/full load and human
listening remain open. Placement is still provisional.

**2026-09-29 specialized render loops — longer qualification fails target:**
The [Mono/stereo specialization](callback-performance-log.md#2026-09-29--specialized-monostereo-sample-loops)
passes 998 Daisy tests and two short screens at 74.66% / 74.75%, but a fresh
600-second run reaches 86.37%. Seven of 600,000 inner callbacks are >=80%,
none overruns; all 120 windows are present and workload assertions pass.
The additional 4.2 KiB of ITCM is not adopted on this evidence. No independent
output capture was made; the debugger fault, output, full capacity and human
listening gates remain open. Continue with longer burst attribution.

**2026-09-29 longer burst attribution — diagnostic evidence, gate open:**
The [600-second focused capture](callback-performance-log.md#2026-09-29--longer-focused-burst-attribution)
passes 895 bursts, nine Pattern cycles and all 120 timing windows. Eleven
selected >=80% callbacks contain 19/35 admissions and 12/16 starts, with no
recorded IRQ overlap; the worst inner callback is 458,008 cycles. Detail timing
does not qualify normal-image capacity. Output, debugger fault, full-load and
human listening checks remain open.

**2026-09-29 debugger controls — original fault remains unresolved:**
The [matched attach/halt/read/resume checks](callback-performance-log.md#2026-09-29--debugger-sequence-control-and-sram-readback-repeat)
complete five times on the unchanged image and five times on the provisional
SRAM image. Both respond after each resume; all five SRAM code dumps match the
ELF. A control-side probe connection failure succeeds on retry. The original
UNALIGNED fault neither recurs nor gains a demonstrated cause; recovery and
full hardware acceptance remain open.

**2026-09-29 held-key bitmap — rejected, gate open:**
The [free-slot bitmap](callback-performance-log.md#2026-09-29--held-key-free-slot-bitmap-rejected)
passes 999 tests and both 90-second screens, but mean rises about 1.07% and
peaks remain 88.51% / 87.54%. Original scans are restored. No independent output
capture was made; peak margin, recovery, full load and human listening stay open.

**2026-09-29 held-policy reuse — rejected, gate open:**
The [immutable policy cache](callback-performance-log.md#2026-09-29--immutable-held-policy-reuse-rejected)
passes 998 tests and both 90-second screens, but mean is unchanged and peaks
remain 89.71% / 90.05%. Original lookup is restored. No output acquisition
was made; peak margin, recovery, full load and human listening remain open.

**2026-09-29 combined burst candidate — target unmet:**
The [group/render/runtime combination](callback-performance-log.md#2026-09-29--combined-group-cache-specialized-render-and-runtime-placement)
passes 999 tests and both short screens. Mean improves about 1.27% versus the
provisional D2 pair, but peaks are 74.24% / 81.93%; no longer qualification or
SSL acquisition follows this pair. Recovery, output and full acceptance remain open.

**2026-09-29 cached validation — not retained:**
The [private proof reuse](callback-performance-log.md#2026-09-29--reusing-private-batch-validation-not-retained)
passes 999 tests and both short screens, but mean rises about 0.44% against the
group-cache comparison and peaks remain 86.60% / 85.55%. No output acquisition
was made. Independent output, recovery and full capacity remain open.

**2026-09-29 validation-cache combination — not retained:**
The [combined proof-cache trial](callback-performance-log.md#2026-09-29--validation-cache-combination-not-retained)
passes 1,000 tests and both short screens but peaks at 73.86% / 83.87%. Mean
changes only -0.09% against the preceding combination. No independent output
capture was made; longer capacity, output, recovery and listening remain open.

**2026-09-29 matched prefetch — qualification failed:**
The [PLD/NOP comparison](callback-performance-log.md#2026-09-29--address-matched-next-layer-prefetch-target-failed)
keeps all addresses fixed and passes 997 tests. Short PLD peaks are 76.76% /
76.72%, but fresh longer qualification reaches 91.01% and is deliberately
interrupted after the target failure. Saved evidence has 43 complete windows /
215,000 inner calls, two >=80% and one >=90% callback, no >100% callbacks and
zero sampled SD underruns/drops. This is not a completed ten-minute soak.
Hints are not retained; independent output, recovery and full acceptance remain open.

**2026-09-29 deferred DSP — isolated candidate not retained:**
The [owned pending-DSP experiment and address-matched control](callback-performance-log.md#2026-09-29--deferred-voice-dsp-with-an-address-matched-eager-control)
pass 999 host tests, three device builds and all four short workload screens.
Deferred peaks are 81.25% / 86.30%, eager 88.46% / 87.87%; mean is unchanged
and >=80% counts are four versus three. Extra state consumes 2,760 DTCM bytes.
This does not establish repeatable headroom; no matching SSL capture or longer
qualification is claimed. Exact image identities, erase-error/retry evidence and
all workload/window counts are in the linked record. Combined/accepted-placement
trials, recovery, output/listening and full capacity acceptance remain open.

**2026-09-29 deferred combination — not retained:**
The [combined pending-DSP trial](callback-performance-log.md#2026-09-29--deferred-dsp-combined-with-grouping-render-and-runtime-changes)
passes 1,001 tests and both complete short workloads, but outer peaks are 81.62%
/ 80.93%. Mean rises about 0.18% versus the combination without pending DSP.
No longer qualification or matching output capture is claimed; recovery,
accepted-placement testing, output/listening and full capacity remain open.

**2026-09-29 accepted-placement deferred DSP — rejected:**
The [accepted-placement pair](callback-performance-log.md#2026-09-29--deferred-dsp-on-accepted-placement-not-retained)
passes both complete workloads but peaks at 83.06% / 99.66%, with mean about
0.38% higher than the accepted reference. Eleven inner calls reach >=80%, three
reach >=90%, none exceed budget; SD underruns/drops and missing windows remain
zero. The candidate is not retained. Accepted source is restored and its three
binaries reproduce prior reference hashes; final detailed attribution/device
restoration are separate. Output/listening, recovery and full capacity stay open.

**2026-09-29 final attribution and accepted-image restoration:**
The [final diagnostic and iteration decision](callback-performance-log.md#2026-09-29--final-deferred-dsp-attribution-and-iteration-decision)
confirm eight skipped DSP setups in the worst selected callback, with admission,
queue and rendering costs still dominant. The detailed image reaches 102.76%
and one over-budget callback; no independent output capture was made on it.
The concrete experiment round is exhausted without repeated <80% acceptance.
All 997 accepted-source tests and three builds pass; restore normal image
`0750670d5d0a2110b560fdb43962bae2573ec5a604595ec5e4522ab1f953d33d`.
Both boards pass readiness and task loggers stop afterward. This restoration is
not a new capacity run. The accepted reference's recorded peaks remain 98.68%
/ 98.76%. Keep full capacity/soak, earlier partial-block attribution, listening
and the original SRAM/debugger fault open; do not adopt archived experiments.

**2026-09-29 user acceptance — combined candidate retained:**
The user accepts **81.62% / 80.93%** as sufficient and requests the exact combined
candidate be committed. This supersedes the rejection/restoration decisions
above for that bundle. [Retained components, identities and evidence](callback-optimization-notes.md)
remain explicit; the original two short screens are not relabeled as longer
qualification. Profile SHA256:
`435ea62f2b9fab241db645207ea0919dcda4c3f9e4dcfcaf9ac24c4fbb684147`;
normal SHA256:
`ee5c8febfd6805323dbe55539434243d671a2de7eccf2a57710f78e8f08a9703`.
Keep the unreproduced SRAM/debugger fault, longer/mixed capacity and soak,
exact-image output checks, earlier partial-block findings and listening open.
The clean SSL capture on the prefetch image does not qualify this bundle.
Continuation is authorized; none of these validation checks is marked passed.

**Output continuity during sporadic overruns — open (2026-09-28):**
The [profiling guide](performance_monitoring.md#callback-overruns-versus-stream-starvation)
distinguishes stream-ring starvation from output deadlines. Existing zero
`underruns` reports and internal-mix WAV captures do not establish gap-free SAI
output. Repeatable bench procedure (automated capture now available; listening
and full acceptance remain deferred):

1. Record both firmware image identities, audio rate/block size and exact load.
   Use the [profiling-only output probe](performance_monitoring.md#independent-output-probe)
   for downstream handoff checks, or feed a known resident signal when checking
   rendered mix correctness. Independently capture the codec output, or capture
   SAI with frame alignment.
   Establish the same signal/capture chain at low callback load first.
2. Repeat the matched burst/modulation/file/recording workload and preserve
   detail-OFF DWT peaks, callback counts and stream counters alongside capture.
   Include previously observed near/over-budget transitions where reproducible;
   do not substitute internal recording for independent output capture.
3. Compare continuity against the low-load signal: detect repeated, missing or
   corrupted frames with SAI capture, or discontinuities with codec capture;
   listen for clicks/gaps and record equipment, duration and evidence. Keep
   capture-clock drift and analog noise separate from discontinuities.
4. Pass only when the complete capacity/soak gate meets its timing criteria and
   the independent output check finds no discontinuities. An inaudible sparse
   overrun does not waive the existing timing gate. A negative short capture
   only bounds the tested workload and duration.

**2026-09-29 independent SSL acquisition — partial pass:**
The [idle and loaded output checks](callback-performance-log.md#2026-09-29--independent-ssl-output-check-after-prefetch-trial)
record zero detected suspect events over 20 seconds idle and 330 seconds bracketing
186.054 seconds of the complete workload. Direct ALSA capture returns exact frame
counts, no errors/overruns or clipping; all 275 bursts, three Pattern cycles and
960,000 recording frames pass. Daisy diagnostic image SHA256 is
`ce70f416be0d37192ba2920109e1b3051cff1d71bb5fbfffd1f76561f59b6c02`;
ESP reports 0.5.0 / Sep 22 2026 23:07:33 / ELF prefix `64237e057`.
The final-left-channel probe bypasses the musical mix. Threshold/sensitivity,
excluded edges and the earlier synthetic eight-frame miss limit this result;
earlier physical partial-block findings are not explained or closed. Peak timing
is 88.67%, so capacity, longer qualification, listening and full acceptance remain
open. Exact setup, identities and evidence are in the linked performance record.

**Remaining gate:** the user confirmed Daisy-to-SSL cabling on 2026-09-28.
Automated physical capture is available; preserve its image, equipment and
analysis evidence separately from callback timing. Listening, rendered-mix
correctness, exact SAI/DMA attribution and complete capacity/soak acceptance
remain open in HV-019.

**Introduced:** Whole-note admission foundation, 2026-09-18.
**Design / gate:** [Phase 2.5 polyphony](roadmap.md#phase-25--sampler-instrument-layer),
[allocation model](features/project-menu-and-voice-model.md#voice-and-kit-allocation-policy).
**Setup:** Matched persistent QSPI `-O2` profiling images, both boards, mono and
stereo resident WAVs, an Instrument with overlapping layers, audio capture and
the existing DWT logger. Preserve source fixtures and record exact image hashes.

- [ ] **019a — Before-integration baseline:** Use the replacement card with
  restored WAV fixtures. Run the existing full channel-budget stereo/Mono scenarios
  with both oscillators, modulation, locks, sequencing, streaming and file
  operations for at least ten minutes each. Separately exercise repeated-note
  and layered trigger bursts at capacity. Record complete profiling windows,
  event/render zones, UART pressure and stream underruns per scenario.
  **Pass:** Repeatable workload and image identity, zero underruns, callback
  maximum below the continuation threshold in [performance monitoring](performance_monitoring.md).
  An idle capture or host planner duration cannot pass this gate.
- [ ] **019b — Matched group integration:** After the callback owner and complete
  trigger handoff are implemented, repeat 019a unchanged. Add cap=1/4/Auto,
  Own only/Own first/Any, stereo and layered pressure, release tails, binding
  replacement and rejected triggers with choke groups.
  **Pass:** Whole notes admit or refuse; no partial layer steals/chokes, stale
  note-offs or ownership leaks. Capture audible steal/retrigger transitions,
  worst callback cost and stack/memory headroom; preserve the global budget.
- [ ] **019c — Saved policy and controls:** After persistence/Apply/Revert/UI
  integration, save/load/new/reboot Instrument and Project policies, including
  old files with explicit legacy values and Track inheritance. Change caps
  during held/releasing notes and test Mono fallback/repeated-key identity.
  **Pass:** Saved defaults and overrides follow the documented legacy policy,
  edits apply at a callback boundary, and lowered caps act at the next admission.
  Pad overrides are tested only if separately adopted.

- [ ] **019d — Peak cause and entry latency:** With the same 019a setup, use a
  separate detail image to capture `callback_peak`, `peak_stage`, `peak_dispatch`
  and `peak_irq` records. Verify same-window identity, overflow/skipped-window
  status and live NVIC priorities; identify peaks with and without USB overlap.
  Repeat capacity timing on detail-OFF images after remediation. Separately
  correlate an independent audio-event timestamp/logic trace with IRQ entry
  under USB/link/storage load; IRQ-to-callback dispatch alone cannot measure
  pending/masked delay. **Pass:** identifiable peak causes, bounded event-to-IRQ
  delay and the complete 019a/019b timing/underrun criteria. **Blocker:** no
  independent event-to-IRQ trace or post-remediation capacity result yet; the
  90-second trace above only partially covers this procedure.

- [ ] **019e — Direct-accumulation mix/listening:** Use the named-render and
  direct-accumulation normal images identified in the performance log, identical
  resident stereo fixtures, streamed audition, stereo audio capture and monitors.
  Capture/listen to silence → resident onset, stream-only → stream-plus-voices,
  split-frame retriggers/steals, release tails, both filter topologies, Track
  mutes and master ramps. Repeat with opposite-polarity channels and quiet
  content under a louder stream. **Pass:** no new clicks, missing/duplicated
  frames, channel leakage, stale output or audible mix change; capture alignment
  preserves event onset and Track peak meaning. Record exact image identities
  and capture files. **Blocker:** physical capture/listening not run; host
  numerical fixtures and the short DWT screens cover only part of this check.

**2026-09-20 saved policy / Mono integration:** Instrument/Kit defaults and
Track overrides now reach the immutable callback map and round-trip through
WXI/Bank/Project codecs. Host tests cover legacy defaults, invalid policy bytes,
retained completion/revisions, independent undo, ledger exhaustion, repeated
keys, global stealing, mode/binding retirement and one-shots. Static DTCM is
61,288 B, below the 64 KiB static cap that preserves the other 64 KiB for stack.

Two-board `tests/hil/test_polyphony.py` passes (17.14 s): Mono fallback,
FIFO repeated pitch, a Poly two-group Track cap, inheritance, Apply/Revert and
unique Project save/new/load restoring both sound defaults and Track override.
Evidence: `logs/polyphony-hil-final.log/.xml`; normal Daisy SHA256
`95dd34cf715e35625409cf9273f06dc9503fe1d76f838ac5659639eebfaa88bd`,
ESP32 `09c527f75ba21eef9ce24b03a5372e47418724cba99bccbd636e50c76577c936`.
Final normal-image regression: **10/10 passed in 69.59 s** across
`test_polyphony`, `test_live_note_identity`, `test_sequencer_tracks` and
`test_note_groups` (`logs/polyphony-final-image-hil.log/.xml`). Images: Daisy
`0982375b0b21044b3511db483094ffc42c6bb08ecf0dca336f08a2325d917fb2`, ESP32
`3d17b704ca294b0e9f6db15d4bf17bb5a3aad6d852a513e7486967b259754e91`.

Earlier fixture/setup and save-wait failures are preserved in
`logs/polyphony-hil*.log`; the final test waits for backend-confirmed save identity
and starts with a reset bench Pool. This checks injected touch events/readback,
not physical MIDI, reboot recovery or audible transitions. The actual LVGL
Track Polyphony snapshot (`logs/polyphony-track.png`, 1280×800) was inspected:
labels/values, focused field, guidance and softkeys fit without clipping. This
is framebuffer-content evidence, not a physical panel/touch or frame-time gate.
Those portions of 019c remain open. The short Mono fallback pressure screen
passes with 36.5081% average / 69.5417% maximum callback load and zero queue
refusals or stream underruns (131 injected note-ons, 81.14 s, one Pattern cycle).
See [the exact images and capture](callback-performance-log.md#saved-policy-and-mono-held-key-fallback--2026-09-20);
the same-image Poly screen is 36.1145% average / 66.3496% peak, zero refusals
(68 note-ons, 80.09 s, one Pattern cycle). Extended timing acceptance is still open.

**2026-09-20 admission-batch result:** Same-frame events now plan from compact
prepared zone metadata and materialize only surviving layers. The former
16-Track/four-layer overrun passes 605.86 seconds / ten Pattern cycles at
35.35% average and 66.0025% maximum; boot/setup maximum is 66.8390%, with zero
stream underruns and sampled console RX drops. Candidate Daisy SHA256
`ac4f254f5d2b1b3570ab37da041701a36cac47a9d79b11fde7ece401002cb736`,
ESP32 `82fbc61818891bfaf1885f52213e6a67d09c277f3c7a8a21761a0bcb16b38a1a`.
779 host tests and 22 targeted sanitizer cases pass, including sequential/batch
voice and rendered-audio equivalence, channel/choke metadata and sample offsets.
See [the measured workload and captures](callback-performance-log.md#same-frame-admission-batching--2026-09-20).
This resolves the reproduced layered deadline failure only. Preserve the earlier
mixed-channel transition evidence below; final-image one-hour soak, physical
MIDI/listening and saved-policy acceptance remain open. The user permits
continuation with these residual checks recorded in the roadmap.

**2026-09-20 compact live-input result:** The matched 80.024-second screen
with 68 MIDI fan-out bursts and one Pattern cycle has zero queue refusals,
zero stream underruns, 34.8683% average and 62.1127% peak. The preceding version
refused 540 notes in this same scenario. See
[the image identities and capture](callback-performance-log.md#compact-live-note-admission--2026-09-20).
Eight new host cases exercise FIFO repeats, source isolation, old/stolen/refused
presses, routing changes, overflow offs and pending-event invalidation on Track
replacement. The focused 35-case host selection and normal firmware build pass;
DTCM statics use 59,712 bytes, below the 64-KiB stack-preserving link cap.
Long-duration capacity, physical MIDI, Mono fallback and saved-policy gates
remain open.
Normal image SHA256 `14f03ea100319f9cf065258366ee63f6bcf412014b686938b1ea086da2266552`
passes the three new two-board key-identity checks (repeated/source-separated
keys, MIDI routing change, and old release after binding replacement), both
layer-group checks and the selected sequencer retirement checks. The initial
ready-board selection had eight passes and one old test assumption: a live
off used to release a sequencer voice. The corrected sample-edit test preserves
existing scheduler-owned snapshots and verifies subsequent hits finish at the
edited bounds; it passes separately in 4.01 s. Evidence:
`logs/live-notes-hil-ready.xml` / `.log` and
`logs/live-notes-edit-retest.xml` / `.log`. An immediate post-flash attempt
skipped all nine tests before USB re-enumeration and supplies no validation.

The same candidate also passed a 605.2-second rapid rotation through all five
channel mixes, switching every ten seconds with ten Pattern cycles. Average
30.3113%, maximum 59.9650%, zero stream underruns and sampled console RX drops;
`logs/stereo-0-ladder-20260920-150155.log` / `.json`. This did not reproduce the
earlier transition peak and does not close the final-image one-hour soak.

**2026-09-18 result:** Ten host planner tests pass, including exhaustive
four-slot feasibility/resource checks and the 64-slot mask boundary. The
default eight-slot planner compiles for Cortex-M7 with C++17, `-O2`, exceptions
and RTTI disabled. Daisy build/test hooks pass. It is not linked into the live
allocator. The user replaced the empty formatted card with a sample-filled card;
`/03 Lips of Ashes.wav` is readable and the current audio path was flashed as a
profiling image for 019a. Group lifetime/held-note integration, saved policy and
controls are not implemented. Physical acceptance remains open pending the
recorded complete workloads below.

**2026-09-18 baseline — 019a partial / REVIEW:** The replacement card ran
`/03 Lips of Ashes.wav` with eight Mono render voices at the complete eight-channel
budget, two oscillators, ladder/drive, modulation, four locks per hit, sequencing,
stereo streaming and ten unique Pattern save/load cycles. The workload completed
in 608.77 s; 122 captured DWT windows span 610.2 s. Zero stream underruns and zero
sampled console dropped bytes. Callback average 175,783 cycles (36.6%); maximum
336,019 / 480,000 cycles (**70.0040%**), so the automatic gate is **REVIEW**, not
STAY. The same window reports event-zone maximum 164,825 cycles and render-zone
maximum 164,303 cycles; these window maxima do not establish coincident costs.
Review/profile event handling and repeat the matched workload before adding
allocator work. Stereo/mixed scenarios and layered/repeated-note bursts remain
unrun in this session.

Image: Daisy persistent QSPI `-O2`, profiling On, SHA256
`778b0c77d07ae328733568199b41b1e69ab9960c49b76723fecacaf32b41242f`;
ESP32 running ELF prefix `1ede590a3` (2026-09-18 17:50:39 build).
Evidence: `logs/stereo-0-ladder-20260918-233158.log` and `.json`,
`logs/polyphony-baseline-run2.log`, and the recorded
[performance gate row](callback-performance-log.md). The earlier 60-second
attempt ended on stale harness navigation and is excluded from acceptance.

**2026-09-18 group integration — functional checks, capacity pending:** The
callback now admits complete layer groups and owns their stable IDs and Track
binding generations. Foreground note queues publish all layers atomically;
sequencer hits use the same group admission. Host coverage includes partial
layer completion, whole-group stealing, rejected-trigger choke isolation,
stale releases, one-shot layers and local cap accounting. The group integration source passed 771 Daisy tests and 37 selected
ASan/UBSan cases; both output configurations compile.

`tests/hil/test_note_groups.py` passes both live-key and sequenced cases on the
two boards (45.20 s): construct four overlapping keyboard zones, fire the
four-layer note, fill the remaining channels with four independent notes,
then trigger one more note. All four old layers retire together: the active
count falls from eight to five. Scoped note-offs leave unrelated notes intact.
Daisy profiling image SHA256
`d86a89be2a289118e72561879b9753c9bd64575ae12329909726128e04b97f27`;
frontend SHA256
`be9965b1aa45707366d352c21ef4f4386b51dc01a1a080df2b08900f8cfdfb4e`.
Evidence: `logs/note-groups-first.xml` and `logs/note-groups-first-run.log`.
This image's short capacity screening reached 73.90% and was interrupted for
planner placement work; functional passes do not clear that performance gate.
Saved policies, held-key fallback, listening and the full 019b/019c checks remain
open. Repeat the four-layer procedure with stereo layers and under burst/load
pressure before closing 019b.

**2026-09-18 final capacity repeat (UTC Sep 19):** The eight-Mono workload
completed 610.5 seconds / 122 DWT windows and ten Pattern file cycles, with zero
stream underruns and console RX drops. Weighted mean 174,512 cycles (36.4%),
maximum 338,778 (70.5787%, **REVIEW**); setup maximum 348,202 (72.5421%). This
covers only the eight-Mono subset of 019a; mixed/stereo and burst workloads,
listening, interrupt-entry latency and the one-hour phase soak remain open.
The candidate includes whole-note admission, prospective choke priority,
startup pitch lookup, LFO configuration reuse and planner/filter ITCM placement.
Daisy SHA256 `386259b62c24a2dd338e441026be99b939b739fd3729fe1655fb830a29eb0e5c`;
ESP32 unchanged as above. Evidence:
`logs/stereo-0-ladder-20260919-033711.log` / `.json` and
`logs/callback-final2-run.log`. See [timing evidence](callback-performance-log.md)
for the earlier candidates; no net peak improvement or complete gate is claimed.

**2026-09-18 correlated profiling and final regression (UTC Sep 19):** Build
with both `WAVEX_PROFILING_ENABLED=ON` and `WAVEX_PROFILE_CALLBACK_DETAIL=ON`,
then run the eight-Mono benchmark for 185 seconds including three Pattern
save/load/restart cycles. Inspect `callback_peak` and all `peak_stage` records
with the same window ID, including setup; repeat acceptance with detail off.
Diagnostic pass criteria are intact correlated records, eight matching trigger
calls in the peak, zero reported stream underruns, and no use of this overhead-
bearing image as normal timing-gate evidence. These diagnostic criteria passed;
[the stage table](callback-performance-log.md#correlated-peak-attribution-diagnostic-image)
records the setup and workload peaks. No capacity or phase gate closes here.
Image SHA256 `c65fe60a19cbb3d36d8a88b6d46bfe22d47502ddbdc01504fe0187d0a454a716`;
`logs/callback-detail-boot.log`, `logs/callback-detail-peaks.json`, and
`logs/stereo-0-ladder-20260919-035249.log` / `.json` retain the evidence.

Normal profiling-off Daisy image SHA256
`afa12b533956996e4ccb1a0af720f1b195c62f4aa4118b37066608b5ded959ec`
was restored afterward. The final source passes **773 Daisy host tests**, **40
selected ASan/UBSan cases**, and both report-helper tests; Stage A, Stage B and
the optional detailed profiling image compile. The combined two-board HIL
rerun is **incomplete**: three Daisy sequencer cases passed, twelve UI-dependent
cases skipped because a concurrent frontend session changed its console to
USB; the retry reached the first group test but lost its console acknowledgement
during a further ESP32 reflash. This is not a new group-allocation failure or a
passing final regression. Preserve `logs/callback-final-hil.xml`,
`logs/callback-final-hil-retry.xml` and their `*-run.log` files. Repeat the
15-case group/stereo/sequencer selection with stable exclusive bench access.
The earlier two group passes above remain valid for their recorded image.

**2026-09-19 sequencer ITCM iteration:** Retain the measured placement of
scheduler start/step and transport hot paths in ITCM (35,680 / 65,536 bytes).
The full control and candidate each captured 605.2 seconds, and a subsequent
185.1-second unchanged-control return check reproduced the higher cost.
Candidate average/peak were 35.1% / 64.76%, versus 36.7% / 71.15% for the full
control; setup improved from 72.98% to 65.99%. No stream underruns were observed.
See [the exact images, counters and comparison](callback-performance-log.md#sequencer-placement-trial--2026-09-19).

The candidate harness failed in its tenth Pattern cycle: the UI performed Back
navigation, but native-USB console ACK 940623 was absent. Nine cycles were
confirmed and the full timing capture is retained, but this is **not** a complete
workflow/phase pass. The short control repeat completed all three file cycles.
The native-USB console issue remains open in the roadmap; do not silently replay
mutating commands when their acknowledgement is missing. Repeat the full
workload on the exact clean commit before using it for a phase/release decision.

Normal profiling-off Daisy image restored:
`155a07258a991511524c92eab1a93f6310661e5dd30f23919d9752147a2c8982`.
Frontend image:
`2c1f693d3a0dfdbd369b36e74cedc06ee22c4b55c0d1e9d3e574a742ba5a5403`.
All 773 Daisy host tests and the repository build/test hooks pass; Stage B also
compiles. Normal-image HIL initially stopped on a missing `STATE` ACK before
its first audio assertion (`logs/seq-final-hil.xml`). A read-only probe recovered;
the retry passed nine group/stereo cases, then failed when the frontend rejected
`PAGE MUTE 0` as unknown (`logs/seq-final-hil-retry.xml`). The separate sequencer
selection passed all four cases in 22.37 seconds (`logs/seq-final-tracks.xml`).
These partial results do not complete the combined regression or capacity gate.
Resolve the console failures and finish the remaining stereo workflow checks;
mixed/stereo capacity, repeated-note bursts, interrupt-entry latency, listening
and the one-hour soak stay open.

**2026-09-20 follow-up:** The previously interrupted normal-image regression
now passes in the 26-case selection recorded at HV-020/HV-021 below. The unchanged
profiling image `f6c8a1957f89e08a590d989462aac553dd8cfd3a559914ba532068b8bb3c04fa`
also passes the full two-stereo/four-Mono workload: 605.3 s of DWT windows,
ten Pattern save/load cycles, zero stream underruns, average 30.2%, workload
peak 56.0135% and boot/setup-inclusive peak 56.85%. See
[the capture and image identities](callback-performance-log.md#mixed-channel-sequencersampler-validation--2026-09-20).
This closes that functional regression and mixed-channel capture, not HV-019:
other mixes, burst/latency checks, listening, the one-hour soak and clean-commit
repeat remain open. A Daisy-only reflash also exposed a peer-restart/browse
failure; restarting the frontend recovered it, with later fixes/results at HV-022.
After restoring normal profiling-off Daisy firmware and restarting the frontend,
the final smoke check found ten root browse entries, a ready stopped Sequencer,
zero voices/streams/underruns and zero dropped replies; the UI was left at the
main menu (`logs/seq-sampler-final-smoke.log`).

**2026-09-20 full-mix follow-up — 019a capacity failure:** All five mixes and
a return-to-Mono segment now have more than ten minutes of DWT windows in the
61-minute zero-stream-underrun run linked at HV-005. Its final transition/file
cycle raised the overall peak to 74.5896%; this supersedes the earlier lower
steady-state peaks for capacity acceptance. Detailed transition attribution
did not reproduce that high window. The two four-layer repeated-note runs
subsequently pass ten minutes each (Mono peak 57.1544%, stereo peak 43.4917%;
20 combined Pattern cycles and 1,009 foreground-injected MIDI notes).
A separate 16-Track/four-layer pressure screen fails the deadline: 114.5108%
workload peak, 118.0392% including setup, with only eight render channels.
Zero stream underruns do not clear that failure. Saved policy, held-key
ownership, listening, interrupt-entry latency and clean-commit repeat remain
open; the full 019b/019c gates are not satisfied by the soak.

## HV-020 — Complete kit and pad-pattern workflow

**Introduced:** Full-kit HIL, 2026-09-18.
**Design / gate:** [Phase 2.5 kit workflow](roadmap.md#phase-25--sampler-instrument-layer),
[Track/Instrument model](features/track-and-patch-model.md),
[sequencer](features/sequencer.md).
**Setup:** Both boards, two short distinguishable WAVs on a backed-up card,
unique Instrument/Pattern names, serial and audio capture. The automated case
replaces the live session and preserves saved source files.

**2026-09-20 regression:** The complete 16-pad WXI/Pattern round trip passes
in the combined 26-case console/group/stereo/sequencer selection
(`logs/seq-sampler-final.xml`, 192.37 s). This includes all four routing/retirement
cases, live and sequenced four-layer stealing, all five channel mixes, Mono
changes while held, WXI Mono recall, Project gain/pan/mute and Solo preserving
manual mutes. These are digital meters and state assertions, not listening or
reboot/failure-recovery acceptance. Daisy normal image SHA256
`155a07258a991511524c92eab1a93f6310661e5dd30f23919d9752147a2c8982`;
ESP32 SHA256
`78c63611b1f5425d41639b0211d5969b83eb25925655e1fc54ffe4ebd6dfbffe`.
The kit case took 60.22 s and recalled `HIL16 74033046462253` at directory
index 90, providing another populated-directory result for 020d.

**2026-09-20 final normal-image regression:** Daisy profiling/detail/RTT Off
image `0e5ed82752a443dbc1cfae35f3d175045c06ab28334d53427d0a5737600e87aa`
and frontend `82fbc61818891bfaf1885f52213e6a67d09c277f3c7a8a21761a0bcb16b38a1a`
ran the final console, group, stereo, sequencer, kit and pagination selection.
The initial run had 26 passes and one kit-test failure in 176.25 seconds:
the test redundantly touched Saved while already in that directory, then
selected before the asynchronous touch refreshed the list. The test now skips
that redundant navigation and requires the selected filename alongside Load
readiness. The focused full-kit repeat passed in 60.70 seconds.
A second full-kit repeat with Saved already restored passed in 60.39 seconds,
exercising the previously failing branch without a second Saved touch
(`logs/batch-kit-restored-retest.xml` / `.log`).
Evidence: `logs/batch-final.xml`, `logs/batch-final-hil.log`,
`logs/batch-kit-retest.xml`, and `logs/batch-kit-retest.log`. Preserve the failed
attempt; these functional checks do not close listening, reboot or failure
recovery. The same source passes 779 Daisy and 450 shared host cases, four Python
checks with nine subtests, and both output configurations compile.
Final cleanup stopped sequencing/streaming, cleared the bench's RAM Tracks and
samples, and returned the frontend to Main Menu: zero active voices, stream
underruns, console drops and reply drops; root listing has ten entries and the
Sequencer reports ready/stopped (`logs/batch-final-smoke.log` / `-result.json`).

- [ ] **020a — Complete kit:** Run `tests/hil/test_kit_sequence.py`. Assign all
  16 pads, alternating two resident samples and setting choke on even pads.
  Save a WXI copy, load it onto another Track and inspect every pad assignment
  and choke value while a separate Track retains its held note.
  **Pass:** Every mapping survives the copy; the other Track remains bound
  and sounding. Duplicate-save and cancel behavior is additionally covered by
  `tests/hil/test_kit_editor.py`.
- [ ] **020b — Pad-addressed pattern:** Program 16 steps on the recalled Kit's
  Track, addressing pads 1 through 16. Save/New/Load the Pattern and inspect
  all enabled bits and note values. Start/Stop and listen through a full loop.
  **Pass:** The expected alternating sounds play in order, choke affects only
  the intended Kit, Pattern recall preserves Track bindings, and no underruns
  or stuck notes occur. Automated voice-count readback is not a listening test.
- [ ] **020d — Populated saved directory:** With more than 50 WXI entries,
  save a uniquely named Kit after the first 50 directory positions, browse to
  it, select it and recall all pad assignments. Re-enter the browser and repeat.
  **Pass:** The later Kit remains reachable; loading preserves other Tracks.
  Host pagination also covers index 255 and the final partial page. The
  500-entry target remains outside this protocol limit.
- [ ] **020c — Recovery:** Reboot both boards, reload the Kit and Pattern and
  repeat 020b. Exercise missing dependencies, card removal during Save and
  insufficient staging memory, preserving the earlier saved copies.
  **Pass:** Successful copies reload; failure never installs a partial Kit or
  overwrites source files. Record image identities and per-case evidence.

**2026-09-18 browser and supporting regressions:** The replacement card exposed
a real 50-entry frontend cutoff: 86 saved Instrument entries existed, but only
50 were reachable. Both browsers and the Daisy index cache now use the existing
256-entry listing limit. A host regression pages through all 256 entries and
selects index 255 without wrapping. Both firmware builds and 1,570 host tests
(450 shared, 362 frontend, 758 backend) pass. No 500-entry support is implied.

On normal QSPI `-O2` Daisy firmware with profiling Off, eight supporting HIL
cases pass: kit save/recall/overrides, parameter locks, Track routing/retirement
and grid editing. `logs/kit-sequencer-final.xml` also retains the full-kit test's
initial failure: it pressed Load during reference inspection. That harness
now waits for Load to become enabled, in addition to waiting for paginated
entries and save completion; no load command is retried blindly.

The corrected full-kit case passes in **117.95 s** (`logs/full-kit-final.xml`):
`HIL16 75321629692998` was selected at directory index **88**. All 16 alternating
sample assignments and choke values survive WXI recall onto Track 3; another
Track retains its binding, with its held voice preserved during kit editing.
All 16 enabled steps and pad notes 60–75 survive Pattern Save/New/Load, followed
by two loops at 120 BPM, Start/Stop and zero reported underruns/dropped bytes.
Together with the eight supporting cases, all nine selected HIL cases pass.
These are automated readback/playback checks; 020a/b/d have supporting bench
evidence, while listening and 020c recovery remain unverified.

Tested images: Daisy SHA256
`69228096000d06074a22a5561173e93662816e1025e1b2a27a47677fa1ff729c`;
ESP32 app SHA256
`be9965b1aa45707366d352c21ef4f4386b51dc01a1a080df2b08900f8cfdfb4e`.
Build/flash and checks: `logs/kit-browser-precommit.log`,
`logs/kit-browser-precommit-final.log`, `logs/kit-hil-python-checks-final.log`,
`logs/kit-final-text-checks.log`, `logs/kit-browser-daisy-flash.log`, and
`logs/kit-browser-esp32-flash.log`. Formatting findings from intermediate runs
were corrected; all affected checks subsequently pass. Physical audio capture,
reboot/failure recovery and the complete Phase 2 gate remain open.

## HV-021 — USB console and Daisy RTT

**Introduced:** Debug transport experiment, 2026-09-19.
**Design / gate:** [Logging](logging.md), [Phase 2 timing gate](roadmap.md),
[debug console architecture](architecture.md#debug-console-transport-as-built-2026-09-19).
**Setup:** ESP32-P4 native USB Serial/JTAG, Daisy USB CDC, ST-Link V2
(firmware V2J29S7), devcontainer, both serial loggers. Save normal images;
build the optional RTT QSPI image using the pinned source in `logging.md`.

**2026-10-11 screenshot integrity:** the full-run ROM screenshot failed when a
periodic IDF status message entered its base64 payload. The capture script now
ignores only recognized complete log records; strict base64, length, CRC and
nested-frame checks remain. Eleven container unit tests and offline replay of
the unchanged frame pass (1280×800, 122,787 bytes, CRC `ec2985a9`). The live
ROM-only retest still failed: **1 failed in 24.66 s** (real **24.79 s**). Its raw
log already lacks 396 decoded bytes, equivalent to six 88-character base64
lines: declared length 121,251, actual 120,855, with no interleaved logs. The
cause is upstream of the parser and remains unisolated. Evidence:
`logs/hil-triage-20261011/rom-screenshot/` and
`logs/hil-20261011-195032.log`. Reopen 021a while retaining its historical passes;
repeat capture integrity and console/reconnect checks before closing it. These
checks do not establish physical rendering or listening acceptance.

**2026-10-11 checked-writer candidate:** following the host parser fix at
`dec08e2f`, the firmware sends each screenshot line through the existing
checked, bounded console USB driver writer. A failed line aborts capture
without an END marker. Four C++ tests, eleven Python parser tests and the
ESP32 build pass. The selected live console/ROM HIL run passed **9 tests in
50.14 s** (real **50.28 s**, exit 0). Five additional 1280×800 captures all
passed in **2.07 / 2.05 / 2.06 / 2.07 / 2.07 s**; these were repeat screen
captures after ROM-test teardown, not five additional ROM workflow tests.

Both images were built from the working tree over `dec08e2f`. The ESP32 boot
reported ELF prefix `c60398e80`, matching the built ELF; Daisy reached
`BOOT COMPLETE` after flashing the BIN listed below. These are flashed build
identities, not an independent Daisy flash readback.

| Candidate artifact | SHA-256 |
|---|---|
| Daisy BIN | `4d6b3f54c279248fc331f8b8c974c657b113177ed1d865bebaaca704f46b5a34` |
| Daisy ELF | `8436dde93204d380353f8da27fa7ad907d7288328c023edc5a235f544c4066fe` |
| ESP32 BIN | `95d29d4d7478ccb0a11190df22489fd0b107c5cf94efbb7a677c56a75eb12e0f` |
| ESP32 ELF | `c60398e80b6d6a20b196c7204a1678ff0579508c36563bb189c6bcc9ab9dfb96` |

Evidence: `logs/hil-triage-20261011/candidate/20261012T013733Z/`, including
`FLASHED-SHA256SUMS`, `console-rom/` and `repeat-screenshots/`. These selected
passes preserve the earlier payload-loss evidence and leave 021a open for its
complete bridge/native capture, reader-pause and reconnect checks. No full HIL
rerun has completed on this candidate; physical rendering, listening and
loaded timing acceptance remain open.

- [ ] **021a — ESP32 console:** Resolve the native USB port, flash with a
  managed logger running, then run `tests/hil/test_console.py`. Capture and
  decode the same main-menu screenshot over bridge UART and native USB.
  **Pass:** Commands, logs and CRC-checked screenshots work; logger resumes
  after flashing. Pause its reader, request a screenshot, resume and verify
  fresh PING/STATE replies without resetting the board.
- [ ] **021b — RTT integrity and delivery:** Run `scripts/bench_daisy_rtt.py`
  for 100 bursts with the documented OpenOCD server; repeat after reboot.
  **Pass:** Every USB/RTT payload matches, loss counters remain unchanged,
  and complete-burst latency is recorded. **Failed** on the current probe.
- [x] **021c — Absent RTT reader:** Stop RTT polling, issue 80 `LOG ?`
  commands via USB, and compare LOGSTATS/STATE before and after.
  **Pass:** RTT loss increases without USB loss or stalled callbacks.
- [ ] **021d — Active audio:** Repeat 021b/c during resident and streaming
  playback, capturing callback timing and listening for faults.
  **Pass:** No new underruns, command stalls or audio faults; callback timing
  remains within the phase gate. **Deferred:** resolve 021b before promotion.
- [ ] **021e — Fixed CDC class storage (DP-001):** Use the normal QSPI image
  and record its SHA256. While resident notes and an SD-backed audition run,
  disconnect/reconnect USB and issue at least 100 host USB reset/configuration
  cycles; distinguish host port reset from MCU reboot. After every cycle,
  require fresh PING/STATE replies, advancing callbacks, balanced note releases
  and no new stream underruns. Compare heap usage before/after and inspect the
  linked CDC object: only `wavex_cdc_acquire`/`wavex_cdc_release` may supply its
  class state, with no malloc/calloc/free references. Verify software DFU entry
  and return to the same normal image. Repeat HS-device operation if fitted;
  FS/HS state must remain separate. Listen/capture output during the resets;
  host lifecycle tests alone do not establish physical continuity.

**2026-10-01 DP-001 host/build evidence:** Three tests compile the real pinned
CDC driver against the fixed-storage adapter, covering independent FS/HS state,
100 reconfigurations, invalid release/owner/size and incomplete-init retry.
The normal Daisy build passes; the CDC object references the fixed adapter and
no general allocator.

**2026-10-01 selected DP-001 board evidence:** On the DP-002 normal BIN identified
in HV-016n, 100 Linux USB host reset/reconfiguration cycles each recovered
acknowledged PING/STATE replies during resident kick retriggering and SD
audition. Callback blocks advanced 146,078 → 248,604 without MCU reboot;
underruns stayed zero and heap used/peak stayed 40 bytes. Reserved stack free-min
ended at 60,332 bytes. The console reader counted 100 dropped bytes during
reset/retry traffic; this is not a lossless-console claim. Evidence:
`logs/dp001-usb-reconfigure-complete.log`. Full-load timing, independent output,
listening, physical disconnect/reconnect and HS hardware acceptance remain open.

**2026-09-19 bench:** Native ESP32 JTAG detected both HP cores without halting
or resetting. Native USB console firmware flashed successfully, including an
app reflash while the managed logger was active. Seven console HIL cases
passed. A 1280x800 main-menu screenshot took **16.071 s via UART** and
**1.568 s via native USB** (repeat **1.564 s**), approximately 10.3 times faster
end to end. These are capture timings, not CPU or raw transport benchmarks.
Reader-pause/reconnect PING and STATE checks passed.

The SRAM RTT build exceeded D2 by **22,888 bytes** (285,032 / 262,144) and
DTCM by **528 bytes** (98,832 / 98,304, with stack space reserved). The separate
QSPI RTT build fits without changing linker limits. It used 474,960 bytes AXI
SRAM, 28,808 bytes D2 DMA, 69,568 bytes general D2, 9,376 bytes DTCM and
28,792 bytes ITCM in this dirty-tree test image.

RTT readout failed with OpenOCD 0.12.0 HLA and newer native ST-Link DAP, also
after explicitly enforcing the M7 publication barrier. At requested 400 kHz
(actual **240 kHz**) SWD and 10 ms polling, **32 identical 331-byte bursts**
completed before corruption. Their median complete-burst delivery was
**USB 2.499 ms / RTT 49.951 ms**. RTT loss stayed at 5,562 and USB loss at zero
during this trial. A direct RTT RAM dump contained correct text missing from
the received stream, suggesting a probe/readout-path fault; the cause is not
proven. RTT therefore remains opt-in; the USB ring is retained.

With polling stopped, RTT loss rose **5,562 → 31,945**, USB loss and ISR-log
attempts stayed zero, callback blocks advanced **248,624 → 250,380**, and
underruns stayed zero. This was **idle audio (zero voices/streams)** and does
not satisfy 021d. The saved normal Daisy image was restored after testing.

Tested image SHA256 identities (working tree; includes concurrent audio work):

- ESP32 USB app: `0dfd8024303395c249d7e94f929e886e4b830c06cdeb76a71c340bad312c0317`.
- ESP32 UART baseline: `be9965b1aa45707366d352c21ef4f4386b51dc01a1a080df2b08900f8cfdfb4e`.
- Daisy QSPI RTT: `0643bdeca640b54f56e8412f46d84f506eef0615c0ea89aafdb2440adc4e723e`.
- Daisy normal restored: `afa12b533956996e4ccb1a0af720f1b195c62f4aa4118b37066608b5ded959ec`.

Evidence is retained locally under `logs/usb-rtt-20260918/`: build/flash and
restore logs, `esp32-jtag.log`, `uart.png`, `usb.png`, `usb-final.png`,
`rtt-400khz.json`, `rtt-400khz-error.log`, `rtt-buffer.bin`, and
`rtt-no-reader.json`. These generated artifacts are gitignored. Repeat RTT
integrity with a different probe/host stack before removing any USB buffering.

**2026-09-20 sustained reply regression:** The prior frontend image
`2c1f693d3a0dfdbd369b36e74cedc06ee22c4b55c0d1e9d3e574a742ba5a5403`
lost one of 400 consecutive Key Map STATE acknowledgements
(`logs/console-state-baseline.log`), reproducing the workload blocker without
replaying any mutation. The replacement image
`78c63611b1f5425d41639b0211d5969b83eb25925655e1fc54ffe4ebd6dfbffe`
enqueues each reply as one driver write and reports rejected enqueues through
`reply_dropped`. Both successive HIL attempts passed 400 Instrument STATE replies
interleaved with 400 PING replies, with no rejected enqueue. The complete final
selection passes 26 cases; ESP32 build and all 362 host tests pass.

The earlier `PAGE MUTE` rejection was a test readiness race, not a missing
command: the test sent its next edit before confirmed mixer readback. A second
race issued cutoff immediately after entering Filter. Both tests now wait for
readiness and the confirmed value. Preserve failed attempts in
`logs/seq-sampler-pass.xml` and `logs/seq-sampler-usb.xml`, and the successful
`logs/seq-sampler-final.xml`. This evidence does not establish arbitrary USB
disconnect recovery or close the Daisy RTT gates.

## HV-022 — Peer restart and browse delivery

**Introduced:** Restart/backpressure recovery, 2026-09-20.
**Design / gate:** [UART transport](features/inter-mcu-protocol.md),
[Phase 2](roadmap.md#phase-2--groovebox-core-sequencer-and-pads).
**Setup:** Both boards, managed USB loggers, a persistent Daisy image and the
replacement card fixtures: `/` (10 entries), `/Drums/Kicks` (51) and
`/Drums/Loops` (28). The bench script replaces the current unsaved session.

- [x] **022a — Isolated restarts:** Run `scripts/bench_peer_restart.py --image
  firmware/daisy/build-recovery/wavex-daisy.bin --cycles 3` inside the hardware
  devcontainer. It leaves the other MCU running, completes each paginated
  listing, loads the kick fixture, checks note admission/release and waits for
  Sequencer readback after each reset.
  **Pass:** All six restarts recover without restarting the other board; exact
  fixture counts, sample load, note release and Sequencer readiness succeed.
- [x] **022b — Browse pressure and selection:** Repeat the capacity harness
  setup, which generates status traffic, and select an early-page sample while
  later pages arrive. **Pass:** The listing arrives after TX backpressure;
  pagination preserves the selection and Load addresses that file.

**Initial failures:** The earlier empty-root capture explicitly reports
`Failed to send browse response (queue full?)`; its combined overflow count
was not evidence of Daisy RX loss. A retained main-loop response now retries
that enqueue. Subsequent reset testing exposed selection reset on final-page
arrival and an ESP32 hardware FIFO overrun (`UART overflow (3)`) that lost a
root listing. Preserve `logs/peer-restart-20260920-041252.*` (selection) and
`logs/peer-restart-20260920-041751.*` (FIFO loss). The logger-restart test also
exposed a host tailer stuck past EOF after in-place truncation; that is a
harness failure, with board replies present in the raw log.

**2026-09-20 restart result:** All six isolated resets passed after the transport
and selection fixes. Capture `logs/peer-restart-20260920-042644.log` / `.json`
records exact 51/10/28/10 entry counts on every cycle, successful sample load,
note admission/release and Sequencer readiness. Daisy profiling image:
`bbb29c9e2ef70a4708829871344ce5076c777f6c7a568b0670cd0d58146495ac`;
ESP32 image: `82fbc61818891bfaf1885f52213e6a67d09c277f3c7a8a21761a0bcb16b38a1a`.
No ESP32 FIFO-overflow log occurs in that final capture. Daisy host tests:
776 pass; ESP32 host tests: 362 pass. Both Stage A and Stage B compile.
The two log-tail restart/rotation tests pass. Earlier failed attempts remain
preserved rather than counted as successful resets.

**Normal-image regression:** Daisy profiling-Off/detail-Off/RTT-Off SHA256
`45fed7701b849639d4d911a5f13fef7ef997b2d8b6e83b3fe600087ae39d0660`,
with the same ESP32 image, passes all 26 existing console, note-group,
stereo/Mono, sequencer, Solo and complete-kit cases in 192.48 seconds
(`logs/recovery-capacity-final.xml`). The new pagination case initially skipped
because STATE polling missed the early selection. Its ordered UI event log
showed selection before the final page; the focused test now requires that
ordering and verifies the selected file's successful load and Track binding.
It passes in 2.82 seconds (`logs/recovery-browse-selection.xml`). Thus all 27
selected cases have passed across the combined run and focused rerun.
The repeated capacity setups also completed their full listings under normal
status traffic. Host coverage separately forces outbox enqueue failures and
checks that later successful enqueue preserves the complete response.

**Final state:** Normal firmware remains installed. The bench session was
cleared, root browsing returned ten entries, and the Sequencer reported ready
and stopped. Daisy reported zero voices, resident samples, streams, underruns
and console RX drops; the frontend reported zero rejected replies. The UI was
left at Main Menu. Evidence: `logs/recovery-capacity-final-smoke.log` and
`logs/recovery-capacity-final-smoke-result.json`. No source WAV was modified.

The browse wire format still lacks request/path correlation. These checks
finish each paginated request before navigating again; they do not establish
correct cancellation under overlapping directory changes or recovery from
arbitrary dropped/late packets.

## HV-023 — Stream read recovery cursor

**Introduced:** 2026-09-20. **Gate:** [streaming CRC recovery](roadmap.md#streaming-crc-recovery).
**Setup:** disposable/read-only WAV fixture, trimmed region with an internal loop,
Daisy logs and a foreground FatFs read-failure injection build. Preserve the
source file and record the tested binary hashes.

- [ ] Start streaming a region whose end precedes the end of the WAV data chunk.
  Record the absolute offset before a regular slot read. Inject enough failed
  reads to enter the existing reopen/retry path, without consuming their bytes.
- [ ] Verify the recovery log seeks to that failed read's exact offset, retries
  the same frames, and retains channel order. Repeat after a loop rewind, with
  stereo PCM16 and PCM24 fixtures and a loop start inside the selected region.
- [ ] Force reopen/seek failure and confirm bounded abort and responsive controls.
  Record stream underruns, ring low-water and foreground service latency.

**Pass:** no skip to the full-file tail, no stale or duplicated slot publication,
correct region/loop continuation, and no unbounded retry. A compile or an ordinary
error-free playback run does not satisfy fault-injection or latency acceptance.
**Current result:** code retries the captured `read_at` position instead of
subtracting region-relative bytes remaining from full-file data size. The
injected-failure bench procedure is unrun; a deterministic injection build is
still required. The broader CRC-recovery deadline decision remains open.

## HV-024 — Melodic sequencing

**Introduced:** 2026-09-20. **Design / gate:**
[melodic sequencing](features/melodic-sequencing.md),
[Phase 2.5](roadmap.md#phase-25--sampler-instrument-layer).
**Setup:** Both matching images, the current SD fixtures, one looped keyboard
Instrument and a short drum sample, MIDI keyboard, audio capture and DWT logger.
Use unique Pattern/Project save-copy names; preserve source assets.

- [ ] **024a — Lane/editor/persistence:** Open Sequencer → Notes; edit all four
  lanes including MIDI note zero, velocity-zero clearing, finite gates and Hold.
  Switch drum/melodic, edit hidden steps, save/new/load Pattern and Project.
  Verify old files default to drum/empty lanes. Exercise reconnect and Pattern
  replacement while reads/edits are pending. **Pass:** confirmed values and
  ownership remain correct; no stale editor changes a replacement Pattern.
- [ ] **024b — Gate/ownership:** Sound a four-note chord with positive gates,
  then holds. Change tempo, overlap positive gates, mute/unmute, Stop/restart,
  locate, launch Patterns and advance Song sections. Add an independent held
  live key and force stealing/rebinding. **Pass:** exact gate timing in capture,
  bounded release tails, no stale releases and no stuck melodic notes; the
  independent live key survives sequence Stop.
  Include a Song whose melodic/enabled rows differ from the previously edited
  Pattern and change between sections: held notes must survive beyond one audio
  block and release only at their gate or section boundary. Capture DWT peaks
  for the same Song before/after the 2026-09-22 cleanup fix (not yet measured).
- [ ] **024c — Recording:** Record a two-bar four-note progression over drums
  from physical MIDI. Check quantize on/off, first-note shared microtiming,
  repeated pitches, a fifth-note replacement, step-record cursor advancement,
  held-pitch erase and mode/target changes. **Pass:** correct saved pitches,
  velocities/durations, deterministic replacement and matching source releases.
- [ ] **024d — Soak and UI:** Loop the recorded progression for ten minutes,
  inspect/listen to the physical panel/audio and capture DWT maxima. Run the
  full-load `--melodic` callback bench separately with streaming, edits and file
  cycles. **Pass:** no underruns/stuck notes, readable responsive panel, and
  callback acceptance under the documented capacity workload. Short screens
  and preprogrammed progressions do not pass the physical recording gate.

Automated coverage is `tests/hil/test_melodic.py`; its slow test runs a
preprogrammed four-note progression plus drums for ten minutes. Physical MIDI,
listening and the full Phase 2.5 gate remain separate from these checks.

**2026-09-20 initial functional result:** `test_melodic.py -m "not slow"`
passed in 20.14 s on Daisy
`cd988297778beb0e411dc8e3af14b6e6e214a1a1c2c5f18f2e798a6227286fdf`
and ESP32
`8f76bc763cc9ef2ce3992262ea92e99f519b207c8e7b414594364f53af5468d8`.
Evidence: `logs/melodic-hil3.log/.xml`. This covers four-note gates/holds,
sequence Stop preserving a live key, step/live capture, erase and Pattern
recall via the real UI/UART/SD. The first attempt found an ambiguous Play/mode
button label (fixed). Its unbalanced test key caused the next attempt to
consume that older press's FIFO release; the harness now balances owned keys
even after assertion failures. Neither failed attempt is counted as a pass.

The initial framebuffer inspection caught a clipped gate-unit label; the label
was shortened before final visual verification. Physical MIDI, listening,
Project reboot recovery and the full acceptance checkboxes remain open.

**2026-09-20 first normal-image regression:** **11/11 passed in 91.25 s** across
melodic, saved polyphony, live-note identity, note groups and sequencer Tracks.
Evidence: `logs/melodic-final-hil.log/.xml`. Normal firmware SHA256 identities:
Daisy `2ec52b185dfa4bd956ec49212b8e6cfaa2ccf3d40f56236111ff7dff767194b6`,
ESP32 `7fe03c7e5758375427784250a5dc00353ebe3f4486958e79cb110f80688c6d12`.
This source also rejects pre-rebind recording events and prevents old
held-capture releases from overwriting manual lane replacements. Shared 457,
Daisy 807 and ESP32 367 host tests pass; both Stage A and B firmware build.

The corrected Notes and parent Sequencer framebuffer captures are
`logs/melodic-notes-final.png` and `logs/melodic-sequencer-final.png`.
[UI profiling](ui-latency-notes.md#step-notes-follow-up--2026-09-20) measured
zero idle redraws and no full-screen refreshes for lane edits/selections;
local edits average 53.40 ms per submitted refresh. Profiling is disabled in
the final normal firmware. This is not physical touch or audible timing proof.

**2026-09-20 musical soak:** the preprogrammed four-note progression plus drum
test passed in **606.08 s** (600 s playback), using the same normal images as
the 91.25 s regression above, before the later half-step/feedback additions.
There were 304 state replies, a maximum of six voices, zero reported stream
underruns and console RX drops, and zero voices after Stop. Evidence:
`logs/melodic-soak.log/.xml`, `logs/hil-20260920-181630.log` and
`logs/melodic-soak-summary.json`. Parent-grid and Notes navigation were also
exercised during the loop. No physical MIDI, listening, audio recording or
DWT deadline proof is inferred from this resident-sample soak. UART TX-pressure
warnings occurred in the combined session; zero console RX drops does not
mean lossless inter-MCU telemetry.

**Half-step/feedback completion:** the final-source melodic HIL passed in
20.64 s (`logs/melodic-halfstep-hil2.log/.xml`) on profile images Daisy
`a462346519a7783734f854f63e1dbc1b18ccdfa6445bf96a33f128e926a99730` and ESP32
`74ceed7265be9f51b5b70eae9cb1285a21ada9dc5d03f60106175acb3728432f`.
It verifies the half-step readback/control cycle and transient confirmed-step
feedback in addition to the earlier melodic workflow. The first attempt
incorrectly toggled Shift again after a shifted softkey automatically cleared
it; the harness was corrected, with no firmware change for that failure.
The final source passes 457 shared, 808 Daisy and 367 ESP32 host tests, both
normal builds and the alternate Stage B compile check. Scale-constrained entry
still depends on the Phase 5 tuning/mask model; current entry is chromatic.

**Final normal images:** all **11 hardware regressions passed in 92.56 s**,
including half-step controls and feedback (`logs/melodic-final2-hil.log/.xml`).
Daisy SHA256 `c344a6699144bdfa290e997636281ffd2d0da6862d8ea3ab36f17ecd5ebc21c7`;
ESP32 `0b71e8aae8037f214ec785c20ebcc65a6b3d5d3e0ea6cc8ab2a45659f636027b`.
The final-source eight-note DWT screen averaged 44.1541%, peaked at 77.1698%
and leaves capacity deferred; see the [complete pressure evidence](callback-performance-log.md#melodic-chord-pressure--2026-09-20).
The boards were left on normal firmware at Main Menu with an empty bench RAM
session, zero voices/streams/samples, zero reported stream underruns/console
drops, and profiling disabled. Final readback: `logs/melodic-final-state.json`.
Source WAVs and existing saved assets were preserved; tests used unique save
copies. The final-source physical recording/audio and extended capacity gates
remain open; the earlier musical soak is not silently reassigned to new images.

## HV-025 — Standalone sample saves

**Status:** partial; automated two-board save/recall checks passed. Listening,
power-loss recovery and loaded audio timing remain open.
**Scope:** [Phase 1.5](roadmap.md#phase-15--sample-editing) and the
[standalone save model](features/offline-sample-editing.md#standalone-edits-as-built).

**Setup:** both updated boards, serial logs, audio monitoring, a disposable or
backed-up FAT card with a multi-minute PCM16 WAV that fits available resident
RAM and short mono/stereo fixtures. Record both image hashes. Use unique copy
names; recovery tests require a disposable copy, never the only source asset.

- [ ] **025a — Save/reboot/reload:** load the long WAV, edit start/end/loop/gain
  and fades, Shift → Save → Save edits. Confirm completion, reboot both boards,
  reload and audition. Metadata and audible region match; UI remains responsive.
- [ ] **025b — Save As:** save a unique new basename. During the copy navigate
  and query status. Confirm unchanged source WAV hash and byte-identical copied
  WAV, independent sidecar, unchanged Track bindings and no automatic reload.
  Reusing the name fails without changing either file.
- [ ] **025c — Ownership:** compare fresh Instrument dependency import and
  standalone audition with saved defaults. Save a Project, alter the standalone
  sidecar, recall the Project and verify its captured edits still win.
- [ ] **025d — Failure/recovery:** use a disposable card/copy to interrupt each
  publish stage and simulate full/removal cases. Reboot and verify valid old/new
  edits or an explicit failure; no false success, source loss or silent reset.
  Record orphan files and recovery steps; FAT power-loss behavior remains open
  until this passes on the tested card/filesystem.
- [ ] **025e — Link loss and audio:** drop/restart each peer during Save As,
  restore the link and verify no duplicate copy request. An unknown outcome
  stays unconfirmed. Under resident playback verify responsive Stop/note-off,
  no added stream underruns and the current callback timing limits.

**2026-09-20 bench result (UTC logs dated 2026-09-21):** final normal QSPI
images pass all five Sample Edit HIL tests in **64.84 s** and the standalone
save/copy/reload test using `/03 Lips of Ashes.wav` in **202.41 s**. This is
12,312,576 stereo frames at 44.1 kHz (4 min 39 s, 49,250,304 PCM bytes).
The long-file test copies the entire WAV under a unique name, rejects a second
copy to that name, reloads the saved markers/gain, changes them, saves the
sidecar and verifies a second fresh Pool load. It checks unchanged Track
bindings during Save As and continuously polls UI state during the copy.
Source WAVs and existing sidecars are preserved; unique `HIL Edit ...` copies
remain on the card. Physical byte hashes were not measured; byte-for-byte copy
is covered by the host storage test.

A separate software restart of both images restores
`/HIL Edit 20260921 015309.wav` through **nonresident streaming** with start/end
256/4096, loop 512/2048, gain Q15 11626 (−9 dB), zero Pool records and repeated
loop rewinds. The stream reports zero underruns. This verifies persisted
standalone defaults without a surviving RAM record; it does not simulate a
power cut or certify audio quality. The final long-file test's copy is
`/HIL Edit 20260921 020049.wav`.

Evidence: `logs/sample-edit-hil.log/.xml`,
`logs/sample-edit-long-hil.log/.xml`, `logs/sample-save-reboot-result.json`,
`logs/sample-save-reboot-console.log`, and the real-LVGL layout capture
`logs/sample-save-as.png`. Early bench attempts exposed test setup races:
overlapping browse requests, too-short resident-load timeouts, stale retained
save completion and setup cleanup. The HIL helpers now serialize browsing,
wait for a changed completion ID and clean up after setup failure. Those
attempts are not counted as passing firmware checks.

Final images from base `7fbee5ed21d189ae0e762f27db5b86de6630712f` plus this
uncommitted sample-save change:

- Daisy SHA256 `d80648569de03caf65e041182aab3727cb953c183aeba6183a565e39478db0f9`.
- ESP32 SHA256 `11b082ec034abd8b166b53e854f44333471eb1498adf82acda4c8bb6646f7ab1`.

All pre-commit checks pass, including both firmware builds and **462 shared,
815 Daisy and 371 ESP32 tests** (`logs/sample-edit-approved-checks.log`).
The audio callback was not changed; this run adds no DWT capacity result and
does not close any existing soak/callback gate. Project sidecar precedence,
short writes, close/rename failures and backup fallback were host-tested;
physical fault injection and listening remain unrun, so the full boxes above
stay open.

**Remaining Phase 1.5 blockers:** stereo snap/seam and crossfade acceptance
(now tracked in HV-026), and complete
stream/RAM channel and gain parity. These are not covered by a sidecar pass.
File-backed editing was removed from scope on 2026-09-21; editing requires a
complete resident sample.

### SD write-clock comparison, 2026-09-21

The inserted 60,906 MiB card reads the 49,250,304-byte PCM payload in
`/03 Lips of Ashes.wav` at about five seconds at 25 MHz / 4-bit, but a unique
Save As failed after **1,155,072 copied bytes**, FatFS output error 1 and
HAL SD error `0x00000002` (data CRC). A matched 12.5 MHz / 4-bit image passed
the complete unique-copy Save As, pool unload/reload, sidecar edit-save and
second reload check in **82.47 seconds**. Original WAV and sidecar untouched;
no formatting was performed. Evidence: `logs/sample-save-125-hil.log`,
`logs/sample-save-25-hil.log`, their flash/build logs and the `SAMPLE_FILE`
line in `logs/daisy.log`.

- Diagnostic 12.5 MHz Daisy SHA256:
  `90611c3214c0b1b6b792bd5baf7bd7c25976616dbb266d3aa42c90fd448b68f8`.
- Diagnostic 25 MHz Daisy SHA256:
  `9ea7c9bed4a954448144da74ea58dfb95b3bfac762eb0e8fb76b55de4b19385e`.
- ESP32 SHA256: `36aa058a2cfbe77da5a922e93de1902766a51706ed7f94a711976319b4a6f93c`.

The implementation now downshifts after a sample-file job reports an SD
peripheral I/O failure and has closed its handles. It retains 4-bit mode and
the failed operation result; retry is an explicit user action. Boot/insertion
still starts at 25 MHz. A read-only mount does not certify write reliability.
The final-image retry test failed: a 25 MHz write CRC after 4,923,392 copied
bytes triggered the 12.5 MHz attempt, but `HAL_SD_Init` returned command timeout
`0x00000004`; subsequent browse was unavailable, so explicit retry could not
start. Read load immediately before this failure took **5.172 seconds**.
Evidence: `logs/sample-save-auto-first.log`, `logs/sample-save-auto-retry.log`
and `logs/daisy.log`. Images match HV-028 below. Automatic write recovery remains
**failed/open**; a successful fixed-clock run does not establish recovery after
a bus fault. Physical power-loss/listening and whole-phase acceptance remain open.

## HV-026 — Stereo snap, seams and crossfade

*Note (2026-10-08): the oscillator-2, oscillator-mix and Wavetable steps in this entry are retired by Stage 1 of [the Voice/Preset roadmap](voice-preset-roadmap.md) (single-oscillator Instrument); the original acceptance history is kept below.*

**Status:** Partial; software checks pass, physical acceptance remains open. **Source:**
[Phase 1.5](roadmap.md#phase-15--sample-editing),
[stereo edit semantics](features/offline-sample-editing.md#stereo-markers-seam-checks-and-playback-crossfade).

**Setup:** matching protocol-7 images, stereo monitoring/capture, normal SD
card, a stereo PCM16 source with independent L/R phase and an anti-phase/DC
fixture; mono, 44.1/48 kHz and PCM24 fixtures for streaming. Use unique Save As
copies. Keep profiling disabled in the final functional images.

- [ ] **026a — Panel and snap:** Select each marker with touch and encoder,
  invoke Shift → Snap, and inspect raw stacked L/R seam halves. Both native
  channels must cross at the accepted frame; a no-crossing result leaves the
  marker unchanged. Moves stay within the search radius, trim and loop bounds.
  Move a marker while a deliberately delayed request is in flight; stale
  expected edits must not overwrite newer state. Repeated entry/exit must not
  replay requests or retain waveform listeners. Readout and action labels fit.
- [ ] **026b — Audition and note audio:** On a copy, try crossfade off, 1 ms,
  20 ms and a loop short enough to clamp the effective overlap. Capture repeated
  streamed auditions and resident notes at unity and fractional pitches. Verify
  linked L/R weights, no out-of-region reads, the documented shorter period,
  matching transition shape and no unexplained click/dropout. Check opposite
  phase and correlated material; check secondary oscillators and Mono mode.
- [ ] **026c — Persistence:** Save and Save As, unload and reload; repeat after
  software restart and power cycle. Nonresident streaming and Project recall
  must retain crossfade, with Project snapshots overriding external sidecars.
  Older sidecar 1.0/Project 1.3 files must load with overlap off.
- [ ] **026d — Callback budget:** Capture before/after DWT with full channel
  reservations, two oscillators, filters, modulation, locks, note bursts,
  sequencing and SD audition. Include short loops with the maximum legal
  overlap, mono and stereo. Each accepted workload needs at least ten minutes,
  zero stream underruns and peak callback below 70%; 70–80% requires profiling
  and >=80% requires backend-upgrade planning. Preserve binary hashes and logs.
  The full mixed-channel one-hour gate remains HV-019.

Listening, physical touch/encoder, PCM capture and power-cycle checks remain
unrun until explicit evidence is recorded. Host and console tests do not
replace these checks.

**2026-09-21 UTC — software validation and interrupted timing comparison:**

Base `7fbee5ed21d189ae0e762f27db5b86de6630712f` plus uncommitted sample-save
and stereo seam/crossfade changes. Container builds pass for ESP32, normal
Stage A Daisy and alternate Stage B Daisy. All **471 shared, 818 Daisy and
375 ESP32 tests** pass. Coverage includes stereo zero-crossing rejection,
bounded linked-channel mixing, fractional-pitch resident PCM against a baked
reference, streaming chunk boundaries, region fades, stale request handling,
real LVGL page lifecycle and old/new sidecar/Project formats.

Before the callback change, the full eight-channel/four-stereo-voice workload
ran 606.2 seconds (121 windows), with two oscillators, ladder filtering,
modulation, locks, 16-Track note bursts, sequencing, SD audition and Pattern
save/load. The one-second loop baseline averaged 28.9% and peaked at
**320,513 cycles / 66.7735%**, with zero stream underruns. It passes only that
baseline workload. Evidence: `logs/stereo-4-ladder-20260921-023156.log/.json`;
see [callback performance log](callback-performance-log.md).

The subsequent 512-frame stereo baseline stopped around 541 seconds after
unexpected page navigation (`logs/stereo-4-ladder-20260921-024417.log/.json`).
The Mono baseline failed setup after unsolicited marker and Stop/Play events
changed the workload (`logs/stereo-0-ladder-20260921-025723.json`). Neither is
a qualifying timing run. Controlled measurements were paused; their cause
was not established. **No candidate DWT result or performance improvement is
claimed, and 026d remains open.**

Baseline profiling SHA256:
`4adb9f177a1048ccbc66ac9d0c3f22ca995ffe2ba05b0f84b2724f2f820d1ab4`.
Final candidate profiling binary, built but not measured:
`a4b9981c1d14f86d36053731e00c9cecca311ba022bd06edf91056a7e3f08ea0`.

Matching normal images were flashed with Daisy profiling disabled:

- Daisy SHA256 `dede6386b1c5e710afefc1633d25f64bec49f9be8c49ecdfc44280120476f4bd`.
- ESP32 SHA256 `3ffa6ffe93eba3fb4fbb54e3d37776b7ce8c80d9a972987ebdf8c79b4ca718a2`.

All pre-commit checks pass (`logs/sample-seam-final-approved-checks.log`). On
these images, the six short-fixture two-board Sample Edit tests pass in 73.58 s
(`logs/sample-seam-hil.log`, `logs/hil-20260921-030802.log`). This includes
crossfade Save As at 13 ms and subsequent Save at 5 ms with unload/reload,
collision rejection, correlated seam/snap controls at 20 ms, audition rewinds,
resident held-note playback, unchanged unrelated streams and repeated page
exit during waveform traffic. The default kick fixtures are mono; this run
does not establish native stereo audio quality.

The Save/Save As and seam-control cases also pass with the 49,250,304-byte
native-stereo `/03 Lips of Ashes.wav` fixture: **2 passed in 244.99 s**
(`logs/sample-seam-stereo-hil.log`, `logs/hil-20260921-030929.log`). The copy
is `/HIL Edit 20260921 031008.wav`; the source WAV was not modified. Reload
restores 13 ms and subsequently 5 ms, while the control case checks 20 ms,
bounded snapping, audition rewinds and resident note lifetime. The capture
contains seven UART TX-queue pressure warnings; these passing functional
checks do not certify transport capacity or audible stereo seam quality.

Real-panel framebuffer captures on stereo `kickatb.wav` were inspected:
`logs/sample-seam-panel.png` and `logs/sample-seam-panel-shift.png`. Stacked
raw L/R seam halves, the 20 ms tile, effective 768-frame overlap, separate
L/R source-jump readouts and shifted Check Seam action are visible without
clipping. This verifies rendering, not physical finger/encoder behavior.

**2026-09-21 UTC — 026a input regression follow-up:** The user's report of
inert drags reproduced on the tile fill/knob: their decorative LVGL objects
were separately clickable and intercepted pointer events. Loop-handle focus
also hid the held handle by switching to the seam view. The page ignored the
navigation encoder's `ButtonPress` event and did not select tiles on touch.
Five new real-LVGL regressions cover these paths and stable tile positions.
The fix makes decoration transparent to hit-testing, keeps the continuous
view while any marker is held, selects touched tiles and accepts navigation
encoder pushes. Physical encoder behavior remains deferred until the user's
two-encoder protoboard wiring is ready; injected events do not validate wiring.

The **380 ESP32 unit/widget tests** and **7 two-board Sample Edit tests** pass.
The new board case touches each tile, drags every fill bar, moves each of the
four held handles twice, verifies backend readback, and exercises encoder-push
selection (`logs/sample-input-hil.log`, `logs/hil-20260921-034002.log`). The
remaining sample-edit/persistence cases pass too; zero sampled stream
underruns. The marker input case also passes on the multi-minute stereo WAV
in **44.66 s**, including its load and all eight drag targets
(`logs/sample-input-long-hil.log`, `logs/hil-20260921-034411.log`). This is
eight passing board cases across the two fixture runs. All pre-commit checks
pass (`logs/sample-input-approved-checks.log`). ESP32 SHA256 is now
`a4dbb2b269ad490660609799098dc9e2935ff5a50bf06e68696ebb66b78b644b`;
Daisy is unchanged from the normal image above. The new ESP32 image is flashed.

The initial comparison used two captures already running the slow fallback:
49,250,304 PCM bytes read in **32.966 s / 1493 KB/s**, versus **33.002 s /
1492 KB/s** in the earlier pre-sample-save/crossfade
`logs/polyphony-card-daisy.log`. Current end-to-end Load-to-ready was
**33.365 s**, and switching to Edit took **0.224 s**; browsing from the prior
directory to the selected root entry took **1.954 s**. Evidence:
`logs/sample-load-timing-check.log` and
`logs/sample-load-timing-transcript.log`. Both captures report the existing
12.5 MHz, one-bit SD configuration; no storage clock or read path was changed.
This comparison covers that fixture and setup, not every card/directory.
**Correction after the user's five-second recollection:** seven September 16
captures load the same 49,250,304 PCM bytes in **5.160–5.161 s**. For example,
`logs/hil-20260916-052607.log` reports **9544 KB/s** and STANDARD/25 MHz.
The previous wider bus was replaced by the narrow, slower defaults during the
September 18 write-failure investigation documented in HV-001. Thus the load
slowdown is real (about 6.4 times), and predates sample-save/crossfade; the
initial conclusion that it did not reproduce missed that earlier baseline.
The current boot starts at the conservative setting and mounts there, rather
than trying the old faster setting first. Restore faster/wider operation only
with read and write validation against the unresolved HV-001 failure.
An initial timing script stopped at an occupied-Track replacement prompt; it
was interrupted, corrected to use an empty Track, and excluded from timings.

## HV-027 — Sample playback channel selection

*Note (2026-10-08): the oscillator-2, oscillator-mix and Wavetable steps in this entry are retired by Stage 1 of [the Voice/Preset roadmap](voice-preset-roadmap.md) (single-oscillator Instrument); the original acceptance history is kept below.*

- [ ] **Gain parity regression (2026-09-22):** Use a quiet reference tone,
  compare streamed audition with unity-velocity resident playback at -24,
  -12, 0, +6 and +12 dB, then repeat with a full-scale signal. Expect matching
  gain before output clipping, no mute at -24 dB, and saturation without wrap
  at positive gain. Measure refill duration and callback DWT peaks before/after
  the foreground CMSIS scale change. Physical listening/timing remain unrun.

**Introduced:** 2026-09-21. **Gate:** [Phase 1.5](roadmap.md#phase-15--sample-editing).
**Design:** [playback channels](features/offline-sample-editing.md#playback-channels).
**Setup:** matching protocol-8 images; asymmetric stereo PCM16 sample and a mono
sample; both serial loggers, panel/audio capture and Daisy DWT profiling.

- [ ] **027a — Channel/control mapping:** Load stereo, open Edit and select
  CHANNEL using touch and the navigation encoder. Cycle Recorded, Left, Right,
  Mono Sum and back. Confirm matching metadata, waveform revision and lane
  labels after each change; exit/re-enter and repeat while auditioning. Check
  mono source audition on both outputs. **Pass:** channel identity agrees with
  source PCM, labels and output; no stale waveform or stuck audition.
- [ ] **027b — Resident ownership:** Trigger held stereo notes, change sample
  mode, then retrigger. Check both oscillators, oscillator Mono, sequencer/live
  admission and fractional-pitch crossfaded loops. **Pass:** old notes keep
  their selection; new notes use the confirmed mode; channel reservations
  match mono/stereo results without expanding the configured budget.
- [ ] **027c — Persistence:** On write-validated media, Save As to a unique name,
  Save changed modes, unload/reload, power-cycle and recall a Project override.
  **Pass:** saved modes and Project authority survive; original PCM remains
  intact. **Blocker:** current four-bit Save As failure recorded in HV-001.
- [ ] **027d — Timing/soak:** Compare before/after DWT at full channel capacity
  with both oscillators, filters, locks, modulation, streaming and file jobs.
  Exercise local tile adjustments and idle redraws with UI profiling. Apply
  HV-019/HV-026 thresholds; short diagnostic screens do not close the soak gate.

**2026-09-21 automated results:** 473 shared, 819 Daisy and 381 ESP32 host
checks pass (1,673 total), including channel polarity/sum limits, selected
channel reservation counts, fractional-pitch crossfades, complete edit/seam
wire snapshots, Project waveform-revision invalidation and real-LVGL controls.
ESP32, normal Daisy and alternate Stage B builds pass.

The new two-board stereo-channel case passes in **15.27 s** on Daisy profiling
image `081cbdb317abba2740fe2d8a28dc7609245bac4577763f702a9d0cd7e59d9be0`
and ESP32 `24cf4077f5a8e78db8aa60050340530a492d060910b6ba443b22f58e43dd0f66`.
It cycles all modes through the editor's injected encoder event, confirms
backend metadata/revision and stereo output meters, and verifies eight mono
notes versus four stereo notes at the fixed channel budget. Evidence:
`logs/sample-channel-hil.log` and `logs/hil-20260921-044437.log`. This does not
validate physical encoder wiring or listening.

The isolated 40-second [DWT screens](callback-performance-log.md#sample-channel-selection--diagnostic-screen-2026-09-21)
show 61.2458% baseline / 60.7585% candidate peak, with zero sampled underruns
or dropped events. Average cost increases from 39.9541% to 42.9408%. Different
SD settings limit comparison; no performance improvement is claimed. Both
screens stop before any file cycle, so neither closes the full timing gate.
The initial candidate setup with a cumulative dropped count of one was
excluded and followed by a fresh reset. Write recovery remains blocked by
HV-001. Physical touch, listening, power-cycle recall, UI profiling and extended
mixed-channel/file-operation soaks remain unrun.

**Final normal-image checks:** six non-writing Sample Edit regressions pass
in **70.35 s** (`logs/sample-channel-normal-hil.log`,
`logs/hil-20260921-045030.log`). Standalone Save/Save As was deliberately
excluded because HV-001 already records the current write failure. The final
framebuffer capture `logs/sample-channel-mono-sum.png` shows the CHANNEL tile,
a single summed waveform and a legible `(L+R)/2` label. The initial capture
showed poor label contrast over PCM; a compact opaque label background fixes
it, followed by another ESP32 build, all 381 frontend tests and recapture.
This is framebuffer inspection, not physical-panel or touch-latency evidence.

Final flashed normal images, profiling disabled:

- Daisy SHA-256 `fddfee625d5bc294236cb7722bcf49f58b519a2fa5a647d53c4c1f94e6d9dd57`.
- ESP32 SHA-256 `36aa058a2cfbe77da5a922e93de1902766a51706ed7f94a711976319b4a6f93c`.

Build/host evidence: `logs/sample-channel-{host-tests,final-checks,stageb-build}.log`;
formatting fixes rechecked in `logs/sample-channel-final-lint.log` and the
final label change in `logs/sample-channel-label-checks.log`. Screenshot
transcript: `logs/sample-channel-screen-final.log`. No firmware release bump
or phase-gate closure is implied.

## HV-028 — MIDI expression

**Status:** Partial; host and console-injected checks pass, physical acceptance open. **Source:**
[Phase 2.5](roadmap.md#phase-25--sampler-instrument-layer),
[MIDI modulation ownership](features/param-locks-and-modulation.md#midi-source-ownership-as-built).

**Setup:** matching current debug images, resident mono/stereo loops, a DIN/USB
controller with mod wheel and channel pressure, stereo monitoring/capture.
Physical DIN wiring is still a prerequisite. Use a profiling image only for
DWT capture; restore profiling-disabled images afterwards.

- [ ] In Instrument Mod, choose Mod Wheel → Pan and Pressure → Cutoff. Change
  each source on a held note and listen for the assigned change; zero returns
  to the unmodulated base. Verify Apply/Revert and a uniquely named WXI recall.
- [ ] Set separate Tracks to MIDI 1, MIDI 2, Omni and Off. Each physical port
  reaches only matching/Omni Tracks; Off ignores expression. Held/releasing
  and newly triggered notes use the same Track values. DIN/USB share channels.
- [ ] Send CC121; both supported sources return to zero on matching Tracks.
  Change routing or replace a Track's Instrument; its old expression clears.
  Reboot starts at zero. A removed port does not invent a reset message.
- [ ] Measure MIDI-to-audio latency and DWT under the full voice/modulation,
  sequencer, streaming and file-operation workload, then complete the one-hour
  zero-underrun soak. Controller floods must not block notes or clock output.

**2026-09-21 software and board evidence:** 475 shared, 822 Daisy and 382 ESP32
host tests pass; both MCU builds and Stage B compile. The two-board expression
check passes in 9.35 seconds on normal images, exercising frontend byte parser,
wire forwarding, UI source selection, matching/nonmatching channels, Omni,
Off, CC121 and routing resets against codec-bound stereo meters. A first
attempt used a drum one-shot that expired during observation; the passing
fixture uses a sustained looping keyboard Instrument. These are digital meter
observations, not external audio listening or physical port validation.

Evidence: `logs/midi-expression-normal-hil.log`;
[matched and active-expression DWT screens](callback-performance-log.md#midi-expression--diagnostic-screen-2026-09-21).
Normal Daisy SHA256 `24c854d762624c341a9b6914d1202643fb8cc7590fb51de56bbc08656b991918`;
ESP32 SHA256 `99240dc27371d6c099ea0013a7c12cb62620c6de30f203ce4468da963f4c92ac`.
Profiling is disabled. No physical checkbox is closed by these checks.

Host/parser/forwarder and console-injected checks are partial evidence only;
they do not establish physical MIDI timing or listening acceptance.

## HV-029 — Expanded modulation and live locks

*Note (2026-10-08): the oscillator-2, oscillator-mix and Wavetable steps in this entry are retired by Stage 1 of [the Voice/Preset roadmap](voice-preset-roadmap.md) (single-oscillator Instrument); the original acceptance history is kept below.*

**Introduced:** working changes after `90b7329`, 2026-09-21.
**Gate:** [Phase 2.5](roadmap.md#phase-25--sampler-instrument-layer).
**Behavior:** [modulation and live lock capture](features/param-locks-and-modulation.md).
**Setup:** matching images, two distinguishable resident oscillator samples,
MIDI wheel/channel pressure, panel controls, audio capture/listening and DWT logs.

- [ ] Route wheel to Osc mix; sweep both extremes including a base mix of zero.
  Confirm independent levels, zone gain and an OSC2-only primary source remain
  correct. Clear routes and Apply/Revert without a retrigger or stuck mix.
- [ ] Route envelopes/LFOs to each LFO rate. Check Hz and Sync, ±4-octave depth,
  0.01–100 Hz limits, phase continuity and stable self/cross modulation. Save an
  Instrument and power-cycle/reload; settings and audible movement must return.
- [ ] Step Notes → Live rec → Play, then move Play-page cutoff/resonance/ADSR.
  Inspect Locks for the armed Track: repeated parameters replace their slot;
  the fifth distinct parameter evicts the first slot. Other Tracks, stopped
  transport, Song playback and Play/Step/Erase modes must not capture motion.
- [ ] Play back captured locks and compare with live motion. Save Pattern/Project,
  power-cycle/reload and verify the overrides. Confirm that note gates, swing,
  note quantization and a queued Pattern replacement remain correct.
- [ ] Repeat the full callback workload, file operations and one-hour mixed-channel
  soak on final images. Meet the unchanged capacity threshold and zero-underrun
  requirements; short diagnostic runs do not pass this gate.

**Partial evidence, 2026-09-21:** protocol destination/persistence tests and
Daisy mapping, phase/lifetime, lock timing/ownership tests pass. The two-board
`tests/hil/test_live_locks.py` check passed (9.74 s): captured five controls,
confirmed UI feedback, four-slot eviction, wrong-Track/stopped protection and
no added notes. Evidence: `logs/live-lock-hil.log`. This is console-injected
control traffic, not physical knob or MIDI latency/listening evidence.

**Final normal-image recheck:** both new HIL cases passed (15.93 s), covering
live capture/readback and selection/preview/Apply/Revert of all three added
modulation destinations. Evidence: `logs/modulation-ui-final-hil.log`.
The complete container pre-commit suite passed both firmware builds and shared,
ESP32 and Daisy host tests (476, 382 and 832 respectively). Stage B also compiled;
it was not flashed. The subsequent header layout fix passes all 382 frontend
tests and the ESP32 build (`logs/ui-header-checks-final.log`).

HIL profiling-disabled image SHA256:
Daisy `b01d214d3621a5f1ae05b667f4d385c7dcb218468b9ae543d87c2aa13de801bd`;
ESP32 `b01c43e9b162dcf58e01cadecd0004155f51accdea989d27b0510779aa246ecd`.
The final Songs-only disabled-style correction also passes the ESP32 build and
all 382 frontend tests (`logs/ui-song-contrast-final-checks.log`). Final flashed
ESP32 image: `f56a1b535240b5c370e694d9f1e18e16db488f01bd091223ef3cea323f39e91e`.
Daisy is unchanged; this UI-only correction does not repeat the feature HIL.
The sparse-publication DWT image was
`1da8f16001f04a5e578f3ba32acec67b8d16aef2a6518aff22d333981af442c4`.

DWT images, workload details and the over-threshold live-lock result are in
[the callback report](callback-performance-log.md). Extended timing, physical
controls, listening and save/reboot acceptance remain open.

## HV-030 — Codec and internal-mix recording

*Note (2026-10-08): the oscillator-2, oscillator-mix and Wavetable steps in this entry are retired by Stage 1 of [the Voice/Preset roadmap](voice-preset-roadmap.md) (single-oscillator Instrument); the original acceptance history is kept below.*

- [ ] **030a — Direct assignment:** after a successful codec/internal Save,
  use Shift → To Voice (the TO VOICE card names the cursor Voice; tap it to
  choose another), select an empty and an occupied destination,
  then Assign take. Confirm the same Pool sample is assigned, existing ranges
  and sound settings survive, and other Tracks keep playing. Cancel/back must
  leave maps untouched; unsaved takes disable the shortcut. Disconnect during
  Done must not navigate or replay the action after reconnect. Save/reload the
  resulting Instrument and listen. Host acknowledgment tests and frontend
  build cover the implementation; this physical check remains open because
  the card write CRC currently prevents reliable save/reload acceptance.


**Design:** [Sampling and recording](features/sampling-and-recording.md).
**Status:** partial; implementation continuation authorized on 2026-09-21.

Setup: matched normal images, writable card, a stereo codec-input test signal and
resident sequenced material for internal resampling. Record tested image hashes.

- [ ] **030b — Batched capture content:** on the matched normal images above,
  feed a known stereo signal with distinct channels and a clear threshold onset;
  repeat codec stereo, left, right and internal mix with manual/threshold arming
  and short preroll that wraps before onset. Stop, audition and inspect the WAV.
  Pass: chronological preroll, exactly one onset frame, no duplicated/dropped or
  swapped-channel spans at ring wraps, correct maximum length and preserved
  prefix after injected overflow. Check selected-source RMS/peak/clip feedback
  and monitoring without internal feedback. Host partition/publication tests and
  short internal-mix HIL pass; physical signal/content/listening remain unrun.
- [ ] Stop, audition within 100 ms, save under a unique name, Done, assign to an
  Instrument/Track, sequence, reboot and reload. Verify stereo content and markers.
- [ ] Inject full/failed media, allocation refusal, ring overflow, stale take IDs,
  reconnect and delayed callback acknowledgements. Preserve the contiguous RAM
  take on failure; no replayed mutation or freed sounding buffer.
- [ ] Measure capture/save with eight Mono and four stereo voices, both oscillators,
  modulation/locks and streaming. Complete capacity and zero-underrun soak gates.

2026-09-21 partial: host capture, writer, ownership, protocol and UI checks pass.
Both codec-stereo and internal-source board flows pass capture, audition, Save,
Done, Track assignment and unload (`logs/recording-shorttemp-hil.log`, two tests).
Long temporary names produced `FR_NO_FILE` at sidecar publication at both 25 and
12.5 MHz; short transaction names passed with normal clock negotiation restored.
A real-FatFs RAM-disk reproduction passed with long names, so the precise target
cause is not established. A subsequent matched-image retry hit `FR_DISK_ERR`
during WAV data write at 25 MHz (`logs/recording-task3-hil.log` and
`logs/recording-task3-retry-hil.log`); the RAM take remained available.
Full-workload short screens captured 960,000 frames per source: internal mix
with eight Mono voices (peak 9,299, no clipped frames) and codec stereo with
four stereo voices (background input peak 9). Both had zero capture errors and
sampled stream underruns, plus one Pattern file cycle after discarding the take.
A 90-second take was correctly refused for insufficient resident memory.
See [DWT evidence](callback-performance-log.md#recording-arpeggiator-and-performance-controls--2026-09-21).
Physical input signal/content, listening, reboot recovery, latency, loaded WAV
saving and soak remain open. Final image evidence follows below.

## HV-031 — Arpeggiator

**Design:** [Arpeggiator](features/arpeggiator.md).
**Status:** partial; host and selected board checks do not close physical acceptance.

Setup: matched images, a gated keyboard Instrument, DIN/USB MIDI chord input and a
DAW clock source; enable Play → Arp. Record both image hashes (protocol 12).

- [ ] After the 2026-09-22 publication fix, enable Arp from its default-off
  state, change every setting and disable it again while holding a chord.
  Verify audible generated timing follows the published settings, including
  rapid edits; capture before/after callback DWT peaks on the matched workload.

- [ ] **Rounded block-boundary onsets:** with the 2026-09-28 fix, use a short
  transient Instrument and record audio onset timestamps for free-run and running
  arps. Exercise fractional tempos near 120 BPM and small external MIDI-clock
  corrections, including stopped/running transitions. Compare onset count and
  spacing against the generated grid. **Pass:** no skipped/doubled note where an
  onset rounds to a block boundary; no new gate or restart discontinuity.
  Host reproduction and matched workload identities are in the
  [callback log](callback-performance-log.md#2026-09-28--arp-rounded-block-boundary-admission);
  physical MIDI/audio capture remains unrun.

- [ ] Hear every mode, octave range, division, gate, velocity and latch behavior;
  repeated pitches and stale releases must preserve the current chord/group.
- [ ] **Track performance ownership (031-owner):** edit all eight fields from
  Play → Arp and toggle from Pads/Keys with Shift. Change Track and verify
  independent settings. Instrument Apply/Revert, sample assignment, WXI/Bank
  recall and Program Change must preserve performance; loading legacy WXI must
  not enable it. Save/New/Load a Project: New disables all Tracks, Load restores
  every field. Old Projects without performance default Off. During Project
  jobs GET stays available, SET returns busy and cannot change the saved/live
  configuration. Drop/delay replies and reconnect; show confirmed Track state
  without replaying a mutation or applying an old Track's snapshot. **Pass:**
  no stuck generated group, wrong Track, unintended enable or lost saved value.
- [ ] Verify rebind, disable, Stop/Continue, reconnect and live recording of
  generated notes with the performance-owned settings.
- [ ] Run ten minutes against MIDI slave clock without grid drift; measure physical
  note latency and full callback workload, then complete the one-hour soak.

2026-09-21 host evidence: golden modes/latch/identity and ten-minute exact sample
clock tests pass (`logs/arp-core-tests.log`, `logs/arp-runtime-tests.log`).

2026-09-21 board evidence: Instrument Arp edits, shared Apply/Revert and generated
voice admission pass (`logs/arpeggiator-hil.log`, one test). Physical MIDI,
listening, generated-note recording and persistence combinations remain open.

**2026-10-01 Track-performance checks — partial:** host tests cover independent
sound/performance revisions, retained busy outcomes, sound replacement/Revert,
Project Save/New/Load and missing/invalid performance chunks. Play widget tests
cover deferred Arp controls, Track changes, reconnect and timeout recovery
through GET without replaying SET. Paired console-driven HIL passes one test
(`logs/arp-performance-hil.{log,xml}`): Play edits enable/mode/octaves/latch,
sound Revert preserves them, Project Save/New/Load restores them, and generated
voice admission is observed. The framebuffer capture
`logs/arp-play-panel.png` shows all eight controls and softkeys without content
clipping; it does not qualify physical scanout, touch or encoders.

Tested normal protocol-12 binary SHA-256 identities:

- ESP32: `107a38efbde347686675a79f7f0d4aae0defa4a0445c6a9dad5b4baae4ffbb34`
- Daisy: `7508ca8c9cbeb8358126d0c674a22672baa773d752158854e384853ed4915706`

Build/flash evidence is in `logs/arp-firmware-build.log`,
`logs/arp-final-backend-{build,flash}.log` and `logs/arp-tested-images.sha256`.
After the timing comparison, the same normal images were restored; fresh Daisy
STATE and Play Arp readback report zero underruns/drops and confirmed default
Off (`logs/arp-restored-normal-{flash,probe,commands}.log`,
`logs/arp-restored-images.sha256`). The final tree also links in the repaired
SRAM debug profile (`logs/arp-final-sram-build.log`).
The remaining 031-owner combinations, delayed/lost packets, loaded recovery,
physical MIDI/listening, generated-note recording and one-hour soak are unrun.
The matched eight-Mono Arp-Off diagnostic screen is recorded in the
[callback log](callback-performance-log.md#2026-10-01--track-owned-arp-and-sram-startup);
it does not cover active-Arp edits, full load or the SRAM debug timing gate.
The updated runner's confirmed Track-Arp setup/reset/disable smoke passes.
A separate 20-second eight-Mono modulation/streaming screen retains confirmed
enabled Arp and zero sampled underruns/drops. Its raw sample-region setup is
unconfirmed because the harness omits boot-session identity; the initial
fade-readback failure and limited retry are preserved in the callback log.
This remains diagnostic evidence, with the full ownership and physical gate open.

**2026-10-02 final formatted pair — partial:** the final frontend build was
flashed, then both consoles answered fresh probes. The Arp workflow initially
failed in Project setup after the frontend-only restart; Daisy reboot restored
authoritative Track/Arp readiness. The repeated undo/Project-persistence/generated
voice HIL then passes one test in 15.94 seconds
(`logs/arp-paired-reboot-hil.{log,xml}`), with fresh readiness evidence in
`logs/arp-paired-reboot-{probe,commands}.log`. Final normal binary identities:

- ESP32: `71f1e773cf31a51e824156256a41458641c107adb06d390f26ab10962239cca8`
- Daisy: `7508ca8c9cbeb8358126d0c674a22672baa773d752158854e384853ed4915706`

The frontend-only failure remains recorded under HV-034; this selected workflow
pass does not close recovery or other physical acceptance.

## HV-032 — Global LFO, held locks and diagnostics

**Design:** [Modulation](features/param-locks-and-modulation.md) and
[UI architecture](ui-architecture.md).
**Status:** partial; selected console-driven checks do not close physical acceptance.

Setup: matched images, a modulated Instrument, wired encoders, MIDI input and a
one-step Pattern. Preserve image hashes and console/render logs.

2026-09-28 invariant-preparation update: host tests preserve all waveform/division,
rate/tick, settings/restore, restart and fine/coarse tempo transitions. Two combined
board screens cover steady ticking, not every physical transition. Repeat the
checks below with the [recorded candidate identities](callback-performance-log.md#2026-09-28--global-lfo-invariant-preparation),
including small MIDI-clock servo corrections while synced; pass requires unchanged
phase/restart behavior and no audible stale rate. These checks remain open.

- [ ] Exercise global waveform/Hz/sync/restart/reset; navigate away and back,
  Apply/Revert/Save an Instrument, and confirm the session settings stay separate.
  Listen to free/transport/note restart and MIDI-tempo following.
- [ ] Short-tap and hold steps; turn each encoder while held. No hold toggles a
  note. Release/lost touch, Track change, navigation, reconnect and Pattern
  replacement cancel the hold and reject stale edits. Check physical feel/latency.
- [ ] Record five distinct controls into one step. Hear/inspect four resulting
  locks and see the named eviction notice on Play and Sequencer; repeated updates
  to one parameter do not report eviction. Check a burst and return to normal header.
- [ ] Send known MIDI note/CC/clock counts per interval; compare diagnostics with
  the source, excluding UI/generated notes. Reopen diagnostics without boot-count
  spikes and disconnect without stale values. Verify clock/transport readback.
- [ ] Capture changed pages and measure entry/idle/edit rendering; repeat the
  callback workload and retain all capacity and soak requirements.

2026-09-21 board evidence: four tests pass for global-LFO edit/reset/re-entry,
held-step editing without toggling and cancellation on Track change, actual
received MIDI counters, and fifth-lock eviction notice/readback
(`logs/task3-controls-hil.log`). Console injection does not establish panel or
physical MIDI behavior. Image and render evidence is recorded below.

### Recording and controls image provenance — 2026-09-21

Final normal, profiling-disabled images over `90b7329+`:

- Daisy SHA256 `bb4502317c87549b523f402e60c5d7f0017869d3218b4b0337a8da73fd00f822`.
- ESP32 SHA256 `af3073b1f3b0202962c1b131f737a9ce25d3fb84f57a5565a7e6c4a6b4076510`.

484 shared, 863 Daisy and 388 ESP32 host tests pass; normal Stage A and alternate
Stage B output/CV configurations compile. These are software checks, not whole
phase gates. DWT and rendering use separate explicitly identified profile images.

Normal-image HIL used ESP32
`46202818710dd705337bd27b2b08a01d7cc8f8ab8e3af31a4bcb6c13060c2b52`
before the final unit-label/recorder-help text cleanup. Five controls/arpeggiator
tests pass; both recorder
workflows capture and audition, then fail Save with `FR_DISK_ERR` (first at WAV
payload write (phase 3), then directory setup). RAM take retention was confirmed and the
bench take discarded afterward. Evidence: `logs/task3-final-hil.log`,
`logs/hil-20260921-182530.log`. These failures keep HV-030 Save/recovery open.

[Render measurements](ui-latency-notes.md#recording-and-performance-controls--2026-09-21)
confirm partial individual edits and retain the 243.52 ms Locks-entry redraw
as open follow-up. All 68 native gallery views were refreshed and their
1280×800 PNG dimensions verified: `logs/ui-pages-20260921/index.html` and
`logs/ui-pages-20260921.zip`. Final-image global-LFO edit/reset/re-entry passes
(`logs/task3-final-global-hil.log`, one test); screenshots verify the corrected
Global LFO unit labels and state-specific recording help.

## HV-033 — Instrument tags and filtering

**Status:** Pending; host tests and both firmware builds only (2026-09-21).
**Behavior:** [Instrument tags](features/track-and-patch-model.md#34-tags).
**Setup:** matched protocol-9 images, several WXI sounds with overlapping tags,
SFZ imports, folders and more than one page of Instrument entries. Record image
identities. SD save/reboot checks remain blocked by the unresolved write CRCs.

- [ ] **033-discover — Visible Instrument browsing** (superseded by Stage 7b: the
  Browse button is gone; Voice import is Browse, Voices, Import, From file, see
  050j): use current paired images
  containing the Browse-button change. Open Instrument from the main-menu card
  labelled Browse / Edit sound and from the panel Instrument jump. On Osc, Env,
  Amp, Filter, Mod, LFO and Tags, tap the visible Browse button; require the
  Instrument Browser, unchanged selected Track and no load on entry. Back must
  return to the editor with correct tab/content geometry and no clipped controls.
  Repeat after a sound edit and during a pending update: navigation waits for
  the existing leave guard, and Load still asks before occupied-Track replacement.
  Verify the existing panel shifted Browse route from a non-Osc/non-Tags stage,
  and retain Osc playback and normal Tags controls. **Status:** unrun; physical
  touch, rendering and panel verification required. Scroll-and-try audition is
  not implemented by this navigation change.

**2026-10-04 frontend flash / selected navigation check:** ESP32 commit
`98e1d606`, version 0.5.0 debug app SHA256
`de1e6c3cef4b20177f4e3f7aa3042efd67ba95ffe5a106acd072523b1734da77`
was flashed over USB/JTAG with esptool hash verification. PING/STATE pass;
console TAP at the visible Browse button opens Instrument Browser from all
seven editor tabs, Back returns to Instrument, and selected Track stays 1.
Evidence: `logs/instrument-browse-98e1d606-navigation.log` and the reviewed
1280×800 screenshot `logs/instrument-browse-98e1d606.png`. Physical finger/panel,
pending-edit guards and occupied-Track loading remain unrun. Daisy was left
running unchanged (image identity not established for this check); it answers
USB PING, but frontend sound readback remains unavailable (`tstate=unknown`,
`editready=0`, `oscready=0`). This repeats the frontend-only restart recovery
symptom tracked in HV-034 and blocks patch loading/audio acceptance; it does not
close 033-discover or any phase gate.

- [ ] Stage multiple categories, Revert, then Apply while notes sound. Confirm
  tags change only on Apply and sounding voices continue without interruption.
- [ ] Save a new Instrument copy, reload it and reboot; categories must persist.
- [ ] Cycle every browser filter; only matching WXI and folders remain, All
  includes SFZ, and returning to the page preserves the chosen filter.
- [ ] Browse beyond one page, select/load a matching sound and enter/leave a
  folder; labels, selection, paging and loaded identity must agree. Account for
  the documented 256-entry prefilter cap.
- [ ] Change Track, replace its Instrument, disconnect/reconnect the peer and
  delay replies while editing; stale edits must not overwrite the new sound.
- [ ] Interrupt metadata reads with card loss, malformed WXI and a busy storage
  job. No crash or audio underrun; filtering resumes or can be refreshed after
  recovery, without loading sample PCM just to classify a sound.

## HV-034 — Frontend note, browser and load recovery

- [x] **034-lock-reboot — Eviction notice after backend-only reboot:** on
  identified images, run `test_live_locks.py` to create an eviction and require
  a positive ESP32 `lockevictions` count. Reset only Daisy through ST-Link,
  leaving ESP32 running. After its new backend identity is observed, require
  `lockevictions=0` and retirement of the old header notice. Run the same HIL
  case again; require fresh feedback, a new positive count and the four expected
  lock values. Repeat without resetting ESP32. **Pass:** no previous boot's
  cached count/notice survives, and recording/lock readback passes each time.
  This does not close the wider reconnect/load/held-note recovery checks.

**2026-10-12 counter recovery:** the full post-card-repair run exposed a stale
ESP32 count after Daisy-only reboot (HV-001 above). The frontend now associates
received notices and the displayed count with the observed backend boot. All
808 ESP32 host tests pass, including the real-LVGL header regression; the ESP32
build and repository hooks pass. The app flash verified its hash. Three
successive normal-fixture live-lock HIL runs passed (8.25 / 8.11 / 8.10 s), each
followed by a Daisy-only reboot that reset the frontend count from 1 to 0.
Expected recorded lock values and feedback passed, with zero new underruns or
dropped events during each test. The header's old notice is retired by the
same state reset; physical panel appearance is not asserted by these console
checks.

An earlier direct-function probe omitted pytest's counter baseline. Its first
two cycles passed; the third reached the lock readbacks but failed on a raw
`dropped=1`. The normal-fixture repeat recorded one boot already at
`dropped=1` before test entry, then no increase during the test. Preserve that
startup-counter observation; this check does not qualify zero-drop startup or
the broader reconnect gate. Daisy is unchanged at SHA256
`c95a683a415fd39ff3df723edcbc96214e6c97a5be28c3f95087a78baff045bc`;
ESP32 SHA256
`23e2e8984aed832fd0a597ecb5db9f03feb0a3809dc5f6678928fcd1618a0c82`.
Evidence under `logs/post-recovery-20261012/`: `notice-images.sha256`,
`notice-flash.log`, `notice-host.log`, `notice-hooks-final.log`,
`counter-reboot.log`, `counter-reboot-console.log`, `counter-round-*.xml` and
the preserved `counter-reboot-direct*` logs. A final full HIL rerun is pending.

- [ ] **034-inst-result — Instrument load completion:** On identified paired
  images, enter Instrument Browse after boot; require `/wavex/instruments`.
  Leave/re-enter after confirmed folder navigation and require restoration.
  Load a multi-WAV Instrument onto a disposable Track, then repeat replacement;
  require `Instrument loaded`, no spinning overlay, correct Track identity and
  audible notes. Stress browsing/status traffic during load; terminal results
  must survive backend TX-queue refusal without another load mutation. Suppress
  the completion reply on a test link; at 120 seconds require an unconfirmed
  result and a dismissible explanation. No automatic replay or inferred success.
  Inspect the Track before an explicit retry. **Status:** open; queue-refusal
  regressions are host-testable; panel, audio and wire-loss checks remain physical.

**2026-10-05 Instrument result check (034-inst-result, partial):** Before the
change, the backend had bound `Saw_Synth_Bass.sfz.wxi` (seven Samples, 2,708,454 B)
to Track 1, while the browser still said Loading minutes later. Both firmware
builds and 1,068 Daisy / 582 ESP32 host tests pass after the change. New loader
tests refuse status queue admission, start a separate cursor probe, and verify
the original completion/failure is retained, sent once when admitted and
discarded by Reset. A refused new load cannot overwrite the retained result.

The ESP32 app was flashed with esptool verification; the Daisy SRAM ELF was
loaded with ST-Link (persistent QSPI unchanged). The initial paired update left
Track state unknown and directory entries unavailable, repeating the existing
restart symptom. A second Daisy SRAM reload with ESP32 running recovered the
link after navigation/request refresh. This is a workaround, not a restart
recovery pass. Afterwards console touch navigation confirmed the initial
`/wavex/instruments` path, loading the seven-Sample Instrument onto Track 1,
`Instrument loaded`, folder/selection restoration and one occupied-Track
replacement. Both completions arrived; sampled Daisy underrun/drop counters
were zero. Reviewed screenshot has the loaded hint and no busy overlay.

- Source: `a03b9b97` plus the Instrument result/default-folder changes;
  firmware 0.5.0 debug, UART link.
- ESP32 app SHA256:
  `a57a9078bd5c59ca2fba1af13f8557fb4b72967bac6f0efe54a886e7382c28fd`.
- Daisy tested SRAM ELF SHA256:
  `818e527ef203cf237c9b948828a0730fcdab370f3d0833e193f53a2ab1b31b18`.
- Evidence: `logs/instrument-load-recovery-check.log`,
  `logs/instrument-load-recovered.png`; build/test/flash output in the
  logger-owning devcontainer's `/tmp/instrument-load-*.log`.
- Physical touch/listening, busy-link stress, suppressed-wire-result timeout
  and persistent/reboot behavior remain unrun. Queue admission retries cannot
  acknowledge a result lost after transmission. Keep 034-inst-result, 034-fe-restart
  and full phase/capacity gates open.

- [ ] **Frontend-only restart (034-fe-restart):** identify both images and keep
  Daisy running while resetting/reflashing ESP32. Require fresh backend
  heartbeat, Track/mix/Arp readiness and current sample metadata without a Daisy
  reset. Repeat with held notes, a pending edit/load and sequencer/SD/UI pressure;
  record UART counters and recovery time. **Pass:** authoritative state returns
  without replaying mutations, losing release identity or restarting Daisy.

**2026-10-02 frontend-only restart — failed; cause unresolved:** after flashing
the final formatted protocol-12 frontend, the immediate HIL attempt skipped
before its console was ready (`logs/arp-post-commit-hil.{log,xml}`). A retry after
fresh PING/STATE on both consoles failed waiting for Project `trackready=1`;
Track state remained unknown and Track/mix readiness stayed zero
(`logs/arp-post-commit-fresh-probe.log`,
`logs/arp-post-commit-hil-retry.{log,xml}`). Reflashing/rebooting the same Daisy
binary restored Track/mix/Arp readiness, followed by the selected Arp HIL pass
recorded in HV-031. The recovered Daisy had zero sampled underruns/drops and
18,914 received UART bytes with zero overflow. UART counters before the failure
and its transport/root cause were not captured; the backend reboot is a recovery
workaround, not frontend-only acceptance. Image hashes are in the HV-031 final
pair record and `logs/arp-post-commit-images.sha256`; deployment logs are
`logs/arp-post-commit-{esp32-flash,daisy-reflash}.log`.

- [x] **EP4-001 manual backend-only reboot:** keep ESP32 powered while resetting
  Daisy with Sample Edit open. The frontend remains responsive, retires the old
  waveform/selection and requires fresh selection. Exit/re-entry must not revive
  the retired selection. Load another sample and verify its waveform, marker
  edits and audition. Repeat during a marker drag, pending Snap and browser Load;
  release/exit must not apply the old sample's pending edits to the new sample.

**2026-10-01 manual reboot recovery — passed (user report):** the user reported
successful HV-034 checks after the manual checklist above. Tested pair: the
protocol-11 `c594706e` images identified by SHA-256 in the paired-deployment
record below. Evidence is the user's bench report in this session. Recovery
duration, boot nonces and detailed counter measurements were not supplied;
the advanced recovery checks and other HV-034 procedures remain open.

- [ ] **EP4-001 advanced recovery:** record paired protocol-12 image IDs.
  Load A and cache its waveform; leave ESP32 on with Edit open and reboot Daisy.
  Load a different B with the same Pool ID, waveform revision and geometry.
  Repeat during a marker drag, pending Snap, page exit/re-entry and browser load.
  The old selection/markers/preview and pending load/bind intent must retire;
  controls require a new selection and current metadata. Release the drag and
  inject retained A edit/seam/envelope packets before and after the first new
  heartbeat: no A command may alter B and no A chunk may fill B's waveform.
  Re-select B and verify fresh waveform/readback and edits. Also disconnect for
  longer than `WAVEX_LINK_STALE_MS`, reconnect to the same boot and require
  reselection. Exercise a reboot shorter than the heartbeat interval and repeat
  under sequencer/SD/UI load. Record boot IDs, UART traffic, actual B markers,
  recovery time and audio underruns; use a clock-injection image for rollover.

**2026-10-01 EP4 host verification — partial:** protocol round trips preserve
all session bits; real Daisy dispatcher tests reject stale edits/seams/envelopes
before engine calls. Frontend tests cover same-ID/revision/geometry waveforms,
delayed chunks, page re-entry, timeout/reconnect, missing metadata and drag
release/exit after retirement. Both normal images compile. No physical reboot,
RNG startup timing, listening or congested recovery result is claimed here.

**2026-10-01 paired deployment smoke — partial:** flashed the normal protocol-11
images from `c594706e` persistently with `make flash-all` (ESP32 USB Serial/JTAG,
Daisy QSPI/DFU). Both transfers succeeded and both boards answered fresh `PING`
and `STATE` requests after boot. Daisy initialized SD and the audio callback on
the 4 Mbaud UART link. Its sampled state reported one resident sample, zero
underruns and zero dropped commands; UART RX advanced from 5,028 to 5,234 bytes
over one second with zero RX overflow. Frontend state resolved Track 0 to sample
1024 and reported zero input/reply drops. This checks deployment and basic
communication, not the backend-only reboot procedure above, listening or soak.
BIN SHA-256 identities:

- ESP32: `cfe4c140529093eafcbc9ee0ce84191b84ac45951d2a960da9b225dc366a06f1`.
- Daisy: `6ae9ef453636c3b82657c5e1961f65dfc9de030a5058be26054e726716b90be6`.

Evidence: `logs/ep4-flash-20261001.log`,
`logs/ep4-flash-smoke-20261001.log` and
`logs/ep4-postflash-{esp32,daisy}-20261001.log`. Deployment alone does not close
the recovery acceptance checks.

**DP-003 UART handoff follow-up (open):** On matched identified normal/profile
images, exercise 4 Mbaud RX bursts up to a full 4 KiB pending span during SD
activity. Require unchanged frame order/resynchronization, no unexpected RX
loss, balanced notes and continuous output. Record `UARTSTATS` masked-body
maximum and associated bytes; separately measure total IRQ-off duration and
event-to-SAI-entry delay, which this counter does not cover. Include DMA wrap,
pending/scanner overflow and recovery. Retain HV-019's full-load and listening
criteria; a short screen does not close them.

**2026-10-01 selected DP-003 evidence:** Three host tests cover held-buffer
ownership across producer overflow, alternating reuse and 100 fragmented
frames through the real scanner/CRC. Normal/profile builds pass; D2 DMA remains
22,268 B and normal DTCM 65,152 B. Profile BIN SHA-256
`1e97e3d34c1ad28670be5c0bedf55e8a2cd135fc52e39f49621a2a8a2aafc457`
passed a 90-second eight-Mono combined-load screen (135 injected MIDI bursts,
SD audition, internal capture and one Pattern save/load copy). Sampled underruns
and console drops stayed zero. Afterwards `UARTSTATS` reported 33,078 RX bytes,
zero RX overflow and a 925-cycle maximum timed handoff body associated with an
18-byte span. This is an observed body cost, not a measured before/after win or
full 4 KiB burst qualification. The callback screen's outer peak was 362,453
cycles (75.5110%); 18 inner windows contained 90,000 calls with no missing
windows or >=80% calls. The outer profiler's DP-008 window caveat still applies.
Evidence: `logs/dp003-screen.log`,
`logs/stereo-0-ladder-20261001-150137.{json,log}`. Hardware DFU entry from the
fixed CDC image also succeeded; USB physical/listening acceptance remains open.

- [ ] FA-007 / HV-043f: admit a Process mutation, discard it before Daisy while
  continuing heartbeat and GET replies. After five seconds the UI reports an
  unconfirmed outcome and obtains a new authoritative read before edit readiness.
  Verify no automatic replay. Repeat lost replies with retained completion,
  a slow confirmed active render/save, page re-entry and disconnect/reconnect.
  Active jobs retain ownership; a command never received differs from a completed
  command. Record image IDs, request IDs, target/sample/revision and elapsed time.


- [ ] FA-004: delay/drop Track binding replies in Sample Manager and Browser.
  Unknown/stale and loading targets cannot authorize an assignment. Confirm an
  empty target without a replacement prompt, then occupied sample/Instrument
  targets with a prompt. Change Track, row, binding or its name while the prompt
  is open and while the sample loads; old consent cannot replace the new sound.
  Cancel/exit/re-enter and inject TX refusal. The loaded sample remains in Pool
  if post-load target freshness/identity fails. Record images and binding logs.


- [ ] FA-003: with identified paired images and TX queue instrumentation,
  admit held notes, fill TX, pause LVGL/UI servicing, then free TX capacity.
  Repeat with LCD startup disabled and under display contention. Pass requires
  original-address release without a UI pass, no lock inversion/deadlock and
  measured congested note-off latency/cadence. Record initial-send latency
  separately; repeat Device/Host cleanup (HV-035) and MIDI timing (HV-014).
  The configured UART idle wait is 10 ms; this is not measured acceptance.


- [ ] FA-002: audition more than 128 distinct Track/note addresses in Pad Map
  and Pad Sound, including repeats, gated/looping samples, rejected TX and
  backpressured expiry. Every admitted audition releases on its original Track;
  leaving or changing Track transfers release ownership without stuck notes.


**Status:** Open; host regressions and builds do not establish physical acceptance.
**Design:** [frontend remediation](roadmap.md#esp32-frontend-audit--2026-09-22),
[UI ownership](ui-architecture.md#cross-task-updates), Phase 2.
**Setup:** paired current images, sustained Instrument on two Tracks, DIN/USB
MIDI source, SD folders exceeding 20 entries, two resident samples and UART
fault/queue-pressure instrumentation. Record image identities and transport logs.

- [ ] F1/F2: hold/latch notes, switch Tracks, transpose, change tabs and leave
  Play while producing MIDI bursts and rejected TX admissions. After recovery,
  every accepted note-on releases on its original address; All Off releases
  pending notes and rejected note-ons never replay.
- [ ] F3/F5: rapidly change folders/filter/page while delaying directory replies,
  then leave/re-enter Browse. No stale labels, incorrect paths, crash or mixed
  metadata; old replies cannot satisfy a new request. Repeat with card removal.
- [ ] F4/F7: select resident A, fail a new load by enqueue/SD/RAM rejection and
  open Edit. A remains selected. Reuse a resident file larger than the remaining
  free block on another Track; identity is shared and allocation does not grow.
- [ ] F6: give two Tracks different filter/envelope values, enter/re-enter Play,
  switch Tracks and interrupt readback. First adjustments start from confirmed
  values; stale/disconnected values cannot authorize edits or cause jumps.
- [ ] F8: reject the bind send after successful loading and delay binding replies.
  Do not report success until matching readback; recover while the page remains
  active without another load or duplicate mutation. Page exit and disconnect
  stop UI retries; reconnect cannot resubmit an admitted binding. Verify the
  actual Track state because an admitted mutation may already have applied.
- [ ] Audit follow-up: delay load A progress/completion/failure, leave Browse,
  reopen it and start load B. Deliver A's messages, including duplicates and
  legacy uncorrelated statuses. B's progress, selected sample, overlay and Track
  binding must remain unchanged until B's matching reply. Repeat with resident
  reuse, busy refusal and TX pressure; capture the distinct request/Pool IDs.
- [ ] **HV-034 browser progress bursts:** on paired current images, repeatedly
  load a small resident/reused WAV and a multi-sample WXI/SFZ while page rendering
  delays UI servicing. Inject more than 16 matching progress replies before
  completion/failure, with audition traffic and delayed replies from a prior
  request. Completion must retain the actual Pool ID, assign only the requested
  Track after confirmed readback, and retire the overlay. Failure must retain
  its reason; later progress/duplicate completion must not replace it. Repeat
  after exit/re-entry and with simultaneous inspection replies. Record image
  identities, reply IDs, final binding, memory/stack and underrun counters.
  Pass requires no response-overflow failure or lost terminal result; host
  mailbox tests alone do not close this check.
- [ ] Audit follow-up: in a diagnostic image omit router injection. Startup
  reports the missing dependency and fails before installing/starting UART.
  Restore normal injection and verify ordinary two-board message delivery.
- [ ] Audit follow-up: read UART diagnostics while injecting RX overflow and
  TX queue rejection on both cores. Verify increments are retained through
  concurrent updates; individual counter reads need not form one snapshot.
- [ ] Encoder accumulation: drive known quadrature edges in both directions across
  both 16-bit hardware limits, reverse near each limit and repeat during flash
  writes/cache-disabled intervals. Consumed movement must equal injected movement
  without jumps or missing detents. Record ISR/task timing and image identity.
- [ ] Directory recovery: drop the first page and a middle page, reject sends,
  and delay old replies across retries/navigation/card removal. At most three
  attempts per page, 1.5 seconds apart; exhaustion stops loading, clears selection
  and offers Retry. Retry must recover without mixed paths or duplicate entries.
- [ ] Busy-overlay failure: refuse sample/Instrument loads and suppress replies
  until timeout. No spinner/bar remains in a terminal state; the reason stays
  visible despite late progress/completion, and Dismiss works on touch. Verify
  a fresh operation completes normally and check the actual backend result.
- [ ] Play labels: compare the octave tile and header to triggered MIDI notes at
  low/high roots and after transposing/switching Pads/Keys. Middle C is C4;
  Pads spans 16 notes and Keys spans 25, with no note-number changes.
- [ ] Root context and dependency wiring: boot, load/unload samples and change
  Track Instruments while moving between root groups. Pool totals and names
  follow backend snapshots; offline/missing data is explicit. Exercise encoder,
  Panel diagnostics, calibration and debug console after the component split.
- [ ] Repeat under sequencer/streaming load; capture UI stack/memory margins,
  link counters and audio underruns. Preserve the independent capacity/soak gate.

### Browser reply retention — 2026-09-25

The request-keyed mailbox change passes all 489 ESP32 host tests and both
normal firmware builds. Five mailbox tests cover 1,000-update bursts, sticky
success/failure, cancellation and independent audition/inspection replies.
The normal paired images pass four focused two-board HIL cases in 39.70 s:
initial sample load/bind/note, occupied-Track cancellation and replacement,
20 repeated resident reloads with confirmed IDs/bindings, and SFZ import/note.
The fixture unloads temporary samples and returns the frontend to Main Menu.
These checks use console-driven UI actions; they are not physical touch,
listening, concurrent full-load or injected delayed-reply acceptance.

Application binary SHA-256:

- ESP32: `664e8f15639311cc2c66640822daa98a26a5ac1183e7789015df63350bf0cc20`.
- Daisy: `c842a3ecd0fe351d464c44563651b658613b63cb05efa1b9d77f9c708fb09adf`.

The first frontend-only flash attempt produced four directory-timeout failures
before loading. Daisy logged UART noise/overrun and a receive-DMA restart loop;
that run does not validate the mailbox. Rebuilding/flashing the current Daisy
and restarting it restored directory delivery and the four passing checks.
The pre-restart running Daisy image was not independently identified. Preserve
peer-restart recovery as open; successful recovery through flashing does not
establish automatic recovery. Both final images use the normal UART defaults
and profiling is disabled.

Local evidence: `logs/browser-mailbox-{host,build,daisy-build,flash,daisy-flash}.log`,
`logs/browser-mailbox-hil{,-matched}.{log,xml}`. Keep the initial failed run
separate from the matched-image passes. The complete HV-034 burst/fault-injection
procedure above and physical/full-load checks remain open.

**Blocker:** remaining physical/fault-injection cases have not run.

## HV-037 — Project-wide MIDI Bank Select

**Status:** Retired 2026-10-07 — Bank Select and the Project map were removed
when Program Change moved to resident Pool slots ([retirement note](features/bank-persistence.md#retired-features)).
The procedure below is historical; resident Program Change is HV-048 step 7.
**Roadmap/design:** [Phase 5](roadmap.md#phase-5--performance-and-polish).

**Setup:** Matched frontend/backend images containing Bank mapping support,
reliable backed-up card, two Banks with audibly distinct populated slots,
MIDI controller or sender capable of raw CC0/CC32/Program Change, listening
output and callback/underrun diagnostics. Record source revision, build profile,
both image hashes, controller/port and logs. Use disposable fixtures for missing
file/media interruption checks. Do not remove the user's only copy of a Bank.

- [ ] **Panel and assignments:** Open Bank A, select MIDI banks, assign MSB/LSB
  0/0; open Bank B and assign 127/127. Check both header tabs, encoder and physical
  softkey route (Shift Slot tools, then Shift MIDI banks), bounds/wrap, long
  filenames, Assign and shifted Clear. Each number retains exactly its chosen
  file; no sound or file changes occur while editing. Confirm idle polling
  causes no recurring redraw and disconnect disables mutation controls.
- [ ] **Physical MIDI:** Route two Tracks to one input, another to a different
  channel, one to Omni and disable Program Change on one matching Track. Send
  CC0 and CC32 in both orders, separately, then PC0 and PC127 using DIN and USB.
  CC alone must leave the Bank/sounds unchanged; accepted PC must install one
  Project-wide Bank and replace only matching enabled Tracks. Verify current-
  Bank PC before any CC, and reset to that behavior after manual Open/New/copy.
  Selection from a second accepted channel must use the same Project-wide
  latch. An unmatched or disabled-only channel must not alter the latch.
- [ ] **Save/New/Load/reboot:** Save assignments, create a new Project (empty
  map), load the saved Project and reboot/reload. Numbers and active Bank must
  return without loading every mapped file's samples. Unsaved map edits must not
  leak to another Project. Older Projects must open with empty mappings.
- [ ] **Refusal and recovery:** Test unmapped number, missing Bank, empty slot,
  missing sample, full 128-entry table, memory pressure and interrupted recall.
  Previous active Bank, Track sounds and Pool must survive failure. Full-table
  replacement and clear must still work. Failed Project load must retain the
  previous map. Restore media and explicitly retry; no deferred MIDI recall or
  automatic map mutation may execute after reconnect or a busy storage job.
- [ ] **Loaded timing/listening:** Repeat mapped changes during resident
  sequencing and sustained notes while recording foreground job timing, DWT
  callback maximum and underruns. Note-offs/clock must continue; non-target
  Tracks must remain audible, and successful recalls must leave independent
  editable copies. Record actual recall latency; preload does not promise
  instant switching. This check does not close callback capacity or Phase 2.

**2026-09-25 software evidence:** Shared map protocol/Project codec, backend
transaction and LVGL widget tests cover bounds, persistence, rollback, stale
revision, reconnect without replay and unchanged idle polling. Physical ports,
listening, power loss and full-load timing remain unrun. The existing
85.3713%/86.5040% capacity findings and all Phase 2 gates remain open.

## Recording a validation session

Append a record for each run and update the relevant boxes and queue status.
For a quick report, use IDs such as `001a passed; 001b failed — ...`.
Unrun subcases stay open. No physical tests were run when this checklist was
created; the checked switching observation above comes from the user.

```text
Date / tester:
Check IDs and per-case result (pass / fail / not run):
ESP32 image / source commit / build profile:
Daisy image / source commit / build profile:
Hardware, card, fixtures and relevant configuration:
Observed behavior / measurements:
Evidence (log, recording, trace or photo link):
Failure follow-up / remaining cases:
```

## Related

- [Roadmap and phase gates](roadmap.md)
- [Testing guide](testing_guide.md)
- [Flashing](flashing.md)
- [Performance monitoring](performance_monitoring.md)
- [Callback performance evidence](callback-performance-log.md)


## HV-035 — USB MIDI host and port mode

- [ ] FA-002: hold repeated gated/looping Device notes, suspend/disconnect then
  reconnect with TX full. Repeat Host removal/fault. Only that source's admitted
  counts retire; DIN notes survive. A colliding DIN/USB channel/pitch press is
  refused until the prior owner's releases are queued, with no cross-release.
  Record paired image IDs and physical note-off latency; host tests are partial.


**Status:** Partial. Startup/readback verified and user reports the adapter
working. Source build and eleven ASan/UBSan tests pass; full mode-change,
recovery, persistence and timing acceptance remain open.
**Gate:** [Phase 2.P](roadmap.md#2p--panel-controls-and-midi-io-physical-integration),
[port role contract](features/panel-controls.md#usb-midi-port-roles-2026-09-23).
**Setup:** Record date, both image hashes/versions, board revision, adapter
make/model and USB VID/PID, cable wiring and 5 V VBUS source. Use a directly
connected class-compliant MIDI 1.0 adapter, MIDI source, MIDI capture/DAW,
a sustained gated Instrument, headphones and timing capture. Verify the
connector's power path and supply budget; no software-switched VBUS is added.

- [ ] **035a — Settings / power cycle:** With Device active, change the mode
  using both touch softkeys and encoder. Exit without saving and confirm no
  change. Save Host, wait for saved/restart feedback, and navigate away/back.
  Active must remain Device until restart. Restart with a suitable adapter;
  saved/active must both show Host. Repeat back to Device before connecting a
  computer. Confirm the independent Serial/JTAG console remains accessible.
  Verify scrolling, text fit, idle repaint behavior and UI stack headroom.
- [ ] **035b — Host input / output:** Connect at boot and hot-plug. Confirm
  Connected, channel-aware notes/velocity, note-on-zero releases, CC1, CC121,
  pressure, Program Change and external clock/SPP through existing routes.
  Exercise an input-only device. If OUT exists, capture Clock and
  Start/Continue/Stop/SPP; verify no output-ready claim for input-only devices.
  Verify first-cable isolation on a multi-cable adapter and explicit refusal
  of unsupported devices. Record adapter descriptors and serial diagnostics.
- [ ] **035c — Recovery / ownership:** Unplug with held and repeated notes,
  during RX and output clock traffic. Require no stuck notes, no crash and no
  note release redirected to a different Track. Repeat at least 100 cycles,
  including reconnect during cleanup. Compare free/minimum heap; require no
  progressive leak. Inject transfer stall/error and verify fault feedback,
  bounded cleanup and explicit reconnect recovery. Exercise link congestion
  while releasing; pending releases must recover through the existing service.
- [ ] **035d — Timing / regression:** Repeat HV-014 device enumeration and
  clock checks after switching back. In both modes measure MIDI-in-to-sound
  latency and clock jitter, then run the Phase 2 ten-minute DAW sync workload.
  Include UI navigation, mode-setting saves and current full audio workload;
  record callback DWT peaks, underruns and MIDI/drop counters. These selected
  checks do not replace HV-005/HV-019 one-hour capacity/soak acceptance.
- [ ] **035e — Persistence failure:** Exercise unavailable/full NVS and a
  failed commit in a recoverable test setup. Require visible save failure,
  retained confirmed selection and working retry; calibration must survive.
  Invalid stored mode boots Device with error feedback. Confirm no automatic
  NVS erase or restart while a save is pending.

**Remaining:** Adapter identity/power details and complete acceptance evidence
for the steps above remain outstanding.
Keep the 85.3713% / 86.5040% capacity findings and existing phase gates open.


**2026-09-23 — ESP32 flash and startup only:** Flashed the frontend from
commit `6a69930` through native USB Serial/JTAG; esptool verified all programmed
regions and reset successfully. ESP32 ELF SHA-256:
`76fba82bb40e12cad7d38dfc04a0003a28059552e40f2f3bbb69737cd1ddc129`;
build BIN SHA-256:
`f64143ce60819e9bea79c8021550e303034379417a43e6b4d3b8d19a0978e9e9`.
Daisy was not flashed or tested in this check. Boot reached the application UI,
and acknowledged console navigation reached Settings → MIDI with Device/Host
and Save mode softkeys. Readback: `usbmode=0 usbsaved=0 usbconnection=2
usbsaving=0 usbsaveerror=0` (Device active/saved, waiting, no save error).
Evidence: `logs/usb-host-flash-20260923.log` (local, gitignored). Left the MIDI
page open; no mode save/restart or adapter I/O was exercised. This does not
close 035a–035e, physical rendering, musical timing or any audio/capacity gate.


**2026-09-23 — User confirmation:** After the flash above, the user reported
“works!” for the connected USB MIDI adapter. Record this as a successful
user-reported basic functional check on that flashed ESP32 image, not a measured
latency, clock, reconnect or soak result. Adapter model/VID/PID, exact actions
and MIDI messages exercised were not supplied; the earlier ELF/BIN identities
identify the installed frontend. Full 035a–035e acceptance remains open.

### HV-034 follow-up — 500-entry browsing and Bank picker (open)

Design: [correlated directory pages](features/inter-mcu-protocol.md#correlated-directory-pages).
Use matching protocol 10 images, record both image identities, and prepare
255-, 256-, 257- and 500-entry directories plus mixed sample/Instrument/Bank
fixtures. Navigate every page and return to earlier pages using encoder, touch
and page controls; verify selection, audition and load resolve the displayed
file, including entries 255, 256, 257 and 499. Change Instrument tag filters;
check empty lists and directory parents. Open a saved Bank from Bank Files,
then exercise Open name and Back without selection. Delay/drop replies, change
directory, disconnect the backend and remove/reinsert media while a page is
pending. Confirm bounded Retry, rejection of stale replies and no delayed Bank
open after a failed status read. Repeat during resident playback and record
console drops, stream underruns and foreground service timing.

Pass: correct identity throughout navigation, no inaccessible final entries,
no stale mutation, readable controls and recovery without restarting either MCU.
Host boundary and request-correlation checks do not close panel/audio acceptance.

## HV-036 — Instrument save with samples

**Status:** Partial. **Design:** [Instrument file](features/track-and-patch-model.md#33-persistence-wxv-over-wxcf),
[wire flag](features/inter-mcu-protocol.md#voice-editor-introduced-in-protocol-5-extended-in-protocol-9).
**Setup:** Record the Daisy image identity and card. Use an Instrument whose
samples span two source folders, two sources sharing a file name and one
sample on several zones, plus the `--hil-sfz` set. Use Pad Map or Key Map
**Save copy → WAVs: On → Confirm** for the frontend path; the console
`MSG 60` verb remains useful for backend fault isolation.

- [ ] **036a — Portable folder:** Save with samples, then copy the `.wxi` and
  its folder to another directory and to another card on a computer. Compare
  every copied WAV byte-for-byte with its source and confirm the suffixed name
  for the clash. Remove the originals; the moved Instrument must load and play.
- [ ] **036b — Refusal and recovery:** On a near-full card the save must return
  NO_SPACE before creating the folder. Pull the card during a copy: the save
  fails, no `.wxi` appears and the partial WAV is gone. Reinsert and retry
  under the same name. Record what the earlier attempt left in the folder.
- [ ] **036c — Loaded save:** Save a multi-megabyte Instrument while another
  Track plays and the sequencer runs. Record elapsed time, `SDIO` counters,
  console drops, stream underruns and foreground service timing.
- [ ] **036d — Frontend control:** On Pad Map and Key Map, verify each new Save
  copy opens with `WAVs: Off`, toggling On copies samples and a later entry
  defaults Off again. During a long copy, the page stays pending and cannot
  submit a second save; completion or failure reaches the visible hint. Test
  touch and panel softkeys, cancellation before Confirm and link loss during
  copying. Record both image identities and inspect for clipped labels.

**Pass:** 036a–036d pass with image identities and evidence. Host tests and
the console HIL below do not close these physical checks.

**2026-09-24 — Console HIL:** Daisy QSPI binary SHA-256
`438c0891d3c7f5d696d4b5b999af55cc1464ac67f1d5c224c2393a1616ba5c85`, built
from the change that introduced this entry. ESP32 was not reflashed; the
check is backend-only. `tests/hil/test_instrument_file.py` passed (4 tests,
5.85 s): the Saw_Synth_Bass import saved with samples copied 7 WAVs, and
the reload read all 2708454 B from the new folder; a plain save reloaded
as Pool hits (0 B read); a zone-less kit saved and reloaded by name; saving
an existing name returned EXISTS and an empty Track returned BAD_FILE.

**2026-09-26 — Frontend host/build check:** Eight real-LVGL Pad/Key Map tests
passed, including plain versus flagged Save, reset to `WAVs: Off`, and a
six-second busy copy that remains pending until correlated completion. The
ESP32 image compiled and the full ESP32 host suite passed. No new image was
flashed for this control; panel interaction, actual copy timing and the 036d
checks above remain open.

## HV-038 — Bank save with samples

**Status:** Pending. **Design:** [Bank portable copies](features/bank-persistence.md#save-copy-and-new),
[Phase 5 browser and Bank work](roadmap.md#phase-5--performance-and-polish).
**Setup:** matched ESP32/Daisy images with the Bank flag, a disposable SD card,
another card with the same `/wavex/banks` layout, two Instruments sharing a
WAV and one referencing a unique WAV, serial logs and the physical panel.

- [ ] **038a — Portable copy:** Create a Bank with shared and unique WAV
  references. Save copy with `WAVs: On`, then move its `.wxb` and same-named
  sample folder to the second card. Remove the originals, open and recall each
  slot, and compare copied WAV bytes with the originals. **Pass:** Every slot
  loads and sounds from its copied path; original Bank and Tracks were retained.
- [ ] **038b — Refusal and recovery:** Try an existing destination and a missing
  source WAV. Fill the card below required capacity, then remove it during a
  multi-megabyte copy. Inspect the destination and retry after restoration.
  **Pass:** Preflight refusals create no destination folder; failed in-flight
  copy publishes no `.wxb` and removes its partial WAV; completed earlier
  copies may remain and retry succeeds under the same name.
- [ ] **038c — Loaded operation:** Repeat the copy during playback, sequencing
  and streaming, with 128 populated slots and a smaller representative Bank.
  Record `BANKSTATS` max/sum pump time, callback DWT peak, stream underruns,
  console drops, wall time and free memory. **Pass:** no audio interruption or
  underruns, bounded foreground service, and no capacity regression. This
  full-load result cannot be inferred from the host checks.
- [ ] **038d — Panel/browser:** Verify `WAVs: Off` on each new Save copy entry,
  toggle On by touch and panel softkey, cancel and retry, then find/open the
  saved Bank among 500 `.wxb` files and their 500 sample folders. **Pass:**
  all Bank files remain reachable, readable controls, correct selected
  file, no duplicate mutation after timeout or disconnect.

Record date, both image identities, card identities and evidence for each
result. Keep HV-034 and HV-016 open until their separate full gates pass.

## HV-039 — Trim-rendered sample

**Status:** Pending. **Design:** [offline sample editing](features/offline-sample-editing.md#destructive-edits-trim-level-fades-and-reverse-as-built-other-operations-target),
[Phase 4](roadmap.md#phase-4--offline-editing-and-mangling).
**Setup:** matched ESP32/Daisy images, disposable card with mono/stereo PCM16
and PCM24 WAVs, a resident sample with edited START/END and an enabled loop,
another Track playing, serial logs and callback/stream counters.

- [ ] In Sample Edit → Save As, select Range Trim and save a new name. Verify
  the new WAV contains exactly START–END frames, sounds correct after Browse
  load, and its loop/region sidecar matches the rebased positions. The source
  WAV, current Pool identity and Track sound remain unchanged. Repeat with
  Range All to confirm a complete byte-for-byte copy.
- [ ] Select Level: Gain for a PCM16 source, first alone and then with Range Trim.
  Confirm the output PCM carries the expected level, the new sidecar gain is
  unity, gain-only output retains its original region/loop bounds, and loading
  does not apply gain twice. A PCM24 source must be refused before output
  creation. Range and Level default to All and Keep on a fresh Save As entry.
- [ ] Cycle Level to Norm for a quiet PCM16 source with known peaks. Verify
  the printed file reaches full-scale peak without clipping or changing sign,
  a silent source stays silent, and the output sidecar gain is unity. Repeat
  with Range Trim and verify only the selected range determines the peak. During
  the two passes, progress must advance and no file may publish before both
  the render and sidecar are closed. Level resets to Keep on a fresh entry.
- [ ] Toggle Fades: Print with saved fade-in/out on PCM16, alone and with
  Trim/Level. Inspect the printed endpoints and unchanged outside-region
  samples, audition the new WAV, and confirm the sidecar fades are zero so
  playback does not apply them twice. Active loop crossfade must refuse the
  print before creating an output. Fades defaults to Keep on a fresh entry.
- [ ] Toggle Reverse On for stereo PCM16 and PCM24, with and without Trim.
  Audition the reversed WAV, inspect frame order and mirrored region/loop
  markers, and confirm fade-in/out durations swap. Combine Reverse with Level
  and fade printing on PCM16; verify the source and active Track remain intact.
  Reverse defaults to Off on a fresh entry.
- [ ] Select Range Loop for enabled mono/stereo PCM16 loops with crossfade
  off and on. Confirm Render loop extracts exactly one repeating period, the
  printed seam agrees with audition, and the new whole-file loop has zero
  crossfade/fades while retaining gain and channel selection. Confirm All/Trim
  remain available, other print controls reset/disable in Loop, and Cancel
  remains usable during rendering. Disabled/short loops and PCM24 must fail
  before output creation. Record image identities, PCM comparison and listening
  evidence; host PCM and widget tests do not close this check.
- [ ] After a confirmed Save As, open Shift → Review copy. Load result, compare
  A: Source / B: Result and stop the preview. Verify the result stays in the Pool,
  and no Track binding changes until To Voice → Assign sample is applied
  to the selected destination. Test full RAM, lost load replies, navigation and
  disconnect/reconnect: retain the saved WAV, reject stale results and never
  replay load/audition automatically. Confirm the mapped render sequences and
  the source remains available. Capture matched image identities and listening
  evidence; the host widget checks do not establish these physical results.
- [ ] Save during playback, sequencing and streaming. Measure foreground
  pump time, callback DWT peak, stream low-water/underruns and UI progress.
  Require no audible interruption, stalled control or lost terminal status.
  Capture the `SAMPLE_FILE` maximum-step-cycle and budget-overrun log for
  several card/file sizes; compare with the 2 ms target and note that save
  currently closes streamed audition at admission.
- [ ] Inject a near-full card, source change, card removal and output write or
  close failure. Require no published partial WAV, intact source and explicit
  retry after recovery; inspect any uniquely named temporary files after a
  power cut. Verify an existing name is never replaced.
- [ ] While a multi-megabyte render is active, press Cancel. Require a
  correlated `CANCELLED` result, no published WAV and removal of only the
  job-owned temporary files. Retry explicitly under the same name. Delay a
  cancel across completion and a new job: it must never stop the new job.

Record date, image/card identities and evidence. Host and compile checks do
not establish physical audio or power-loss recovery.


## HV-040 — Scene storage and menu

**Status:** Partial. Host UI/protocol/Project/mixer tests cover correlation,
quantization, tempo changes, ramps, busy conflicts and Stop/seek cancellation.
Selected two-board HIL and short DWT screens passed on 2026-09-26; physical
listening, controls, reboot recovery and full-load acceptance remain open.
**Links:** [Phase 5](roadmap.md#phase-5--performance-and-polish),
[Scene ownership and UI](features/project-menu-and-voice-model.md#scenes-and-songs).
**Setup:** Matched firmware images, both boards, panel/encoder and a known-good
SD card. Record image identities and card details with the result.

- [ ] From the root menu, hold Shift and open Scenes. Select all eight slots by
  touch and encoder; verify names, hints and six softkeys fit at physical size.
- [ ] Set distinct Track level/pan/mute values. Store a named Scene, change the
  mix, then replace it using the second confirmation press. Switching slots
  between presses must disarm replacement. Clear must also require confirmation.
- [ ] Save a Project copy, load another Project, then reload the saved one after
  reboot. Require all stored names and occupied/empty slots to match the saved
  Project. Recall each saved slot and verify level/pan/mute against its saved
  values, including audible results after reboot.
- [ ] Start a conflicting Project operation or Song playback, then try Store.
  Require a clear busy result and intact Scene definitions; retry explicitly.
- [ ] Interrupt the link during Store/Clear, reconnect and inspect slots. Require
  no replay, no stale success, no crash and recovery through fresh status.
- [ ] Navigate away and back, including Project files/Load. Require a fresh Scene
  snapshot, intact selected Track and no unintended mix or Instrument changes.

- [ ] Recall during internal and external-clock playback at several tempos.
  Require no early change, one coherent update within a block of the next
  four-beat bar, and no audible click from the 5 ms gain/pan slew. Stop/seek
  must cancel a queued recall; later mix edits must leave stored slots intact.
  Confirm master/solo preservation and continued note/expression delivery.
- [ ] Repeat recalls during the full voice/modulation/streaming workload, with
  before/after DWT, underrun and UART-delivery evidence. Require the complete
  callback headroom gate; the short screen below is not full-load acceptance.

**2026-09-26 selected HIL result:** `tests/hil/test_scenes.py` passed (16.25 s):
UI Store → live edit → stopped Recall restored level/pan/mute readback;
30-BPM queued Recall cancelled through Stop; 120-BPM queued Recall completed.
A separate screen completed 40 acknowledged stopped recalls alternating two
16-Track gain/pan/mute snapshots with four held resident stereo voices and
zero reported audio underruns. Test cleanup left an empty Project.

Matched `-O2` QSPI, profiling ON/detail OFF, 480 MHz, 48 kHz, 48-frame screens:
baseline peak **113,329 cycles (23.6102%)**, candidate steady peak
**115,152 (23.9900%)**, repeated-recall peak **132,004 (27.5008%)**.
Steady average increased from 84,698 to 91,291 cycles. UART TX-queue-full logs
also appeared during the overall bench session; this is not a loss-free-link
claim. Image identities, memory deltas and screen limits are recorded in the
[callback performance log](callback-performance-log.md#2026-09-26--manual-scene-recall).
Local raw evidence: `build/scene-{before,after,active}-dwt.log` and
`build/scene-final-hil.log` (derived, untracked bench artifacts).

**Open:** Listening/timing and physical acceptance above. These checks do not
close the Phase 2 gate, the 85.3713%/86.5040% findings, or measured headroom.
Record date, image identities and evidence before checking any item above.

## HV-041 — Settings ownership and Project restoration

**Status:** Open; host codec, LFO and Project transaction checks only.
**Design:** [Settings ownership](features/settings-ownership.md).
**Setup:** Paired current firmware, writable test card, saved known-good Project;
record both image hashes. Use expendable Project copies and note device values.

- [ ] **041a — Save/reboot/load:** set a non-default global LFO waveform/rate,
  sync division and restart mode plus half-step recording quantization. Save
  copy, restart both boards, Load and verify all values and audible modulation.
  Instrument Apply/Revert and Bank recall must not change global settings.
- [ ] **041b — Reset/rollback:** New restores LFO defaults and recording defaults.
  A missing/corrupt Project dependency leaves current LFO/settings unchanged.
  Queue an old-revision LFO edit across Load; it must be rejected. Try edits
  during Save/Load; receive a busy result and retain accepted state.
- [ ] **041c — Device independence:** save brightness, USB mode and pot calibration;
  load another Project/New and verify device values remain. Verify unsaved
  brightness rollback and reboot persistence. Inject NVS save failure without
  erasing calibration; last confirmed values and visible retry must remain.
- [ ] **041d — Compatibility:** load a pre-1.7 Project after a non-default LFO;
  confirm default LFO, original boolean quantization and unchanged Track content.

- [ ] **041e — Clock routes:** connect independent DIN and USB clock receivers.
  Save Off/DIN/USB/Both, including changes during playback; removed ports must
  receive Stop and no later ticks. Enable a port and restart transport; verify
  Start/Continue/SPP/Stop on selected available outputs only. Restart, load/New
  Project and switch USB Device/Host role; retain the route. Inject NVS commit
  failure; current/saved routes stay intact. Record receiver timing and image
  identities; host queue/NVS checks do not establish physical timing.

- [ ] **041f — Display preference:** save Off/1/5/10/30 minutes with different
  brightness values; reboot and load/New Project, then check the confirmed pair.
  Start playback and wait for the selected timeout; audio must continue.
  Wake by touch, button and encoder at the saved brightness. Change the timeout
  and require a fresh interval, with no reset from idle polling. Inject save
  failure and backlight wake-write failure; retain confirmed settings and retry
  wake on input. Verify migration from an older brightness-only NVS image.
  Repeatedly touch/turn an encoder across blanking-service boundaries, including
  a short test interval and timer rollover in an instrumented image. Recent
  input must never blank the panel; genuine inactivity must still blank once.
  EP4-002 ordering/rollover host regressions pass; physical acceptance is unrun.

- [ ] **041g — Velocity curves:** send a measured velocity sweep through DIN,
  USB Device and USB Host with a velocity-layered Instrument. Save each curve;
  require Linear/Soft/Hard/Fixed 100 response for future presses only. Hold keys
  across curve changes and release normally, including note-on-zero releases;
  require no stuck notes or duplicate mapping. Pattern/panel velocities must
  retain their existing values. Restart and load/New Project; retain the saved
  curve. Inject NVS failure and retry; keep the last confirmed response.

**Pass:** explicit owners survive the above boundaries, no false save success,
no partial restoration or stuck UI/audio. Power-interruption/card recovery and
full-load listening remain unrun; related storage gates are still open.

## HV-042 — USB sample import

**Status:** Open; Daisy implementation has host coverage and device compile
checks only (2026-09-27). No physical stick, listening or power/recovery result
is claimed. The earlier ESP32 implementation was withdrawn and supplies no
acceptance evidence for this path.
**Design:** [Daisy USB import](features/usb-sample-import.md),
[Phase 5](roadmap.md#phase-5--performance-and-polish).
**Setup:** matched firmware, expendable USB stick and Daisy SD, confirmed host
connector/VBUS arrangement from the canonical configuration, known mono/stereo
PCM16 WAVs and an invalid WAV. Stop transport/audition and release voices before
Refresh/copy. Record date, both image hashes and adapter/media identities.

- [ ] **042a — Host setup:** confirm Daisy USB host enumeration and power while
  preserving its CDC/debug/bootloader recovery path. Confirm ESP32 USB MIDI
  retains its saved role and connection. Verify notes work again after import;
  new note/transport starts must be refused during preparation, then accepted
  during the resident-copy phase. Streamed audition stays excluded throughout.
- [ ] **042b — Browser/UI:** exercise folders, pagination, empty folders, supported
  long names and stale selections by touch/encoder. Require readable progress,
  correct timeout/unconfirmed messaging and no unintended repeated import after
  page reentry. Record worst foreground stall and cancellation delay.
- [ ] **042c — Copy/load:** import small/large mono/stereo WAVs locally on Daisy;
  compare SD output byte-for-byte, then load, assign and listen. Confirm no
  sample payloads traverse the MCU link and unrelated Pool/Track content stays
  intact. Invalid files must not publish.
- [ ] **042d — Refusal/cleanup:** exercise duplicate names, full/unavailable SD,
  competing storage jobs, cancellation and the cancel/publication race. Require
  no overwrite, accurate terminal results and owned temporary-file cleanup.
- [ ] **042e — Recovery:** detach USB, interrupt control-link traffic and restart
  either board during copy/publication. Replace SD while copying; ensure the
  replacement card is untouched and inspect the old card for orphan temporary
  output. Require no mutation replay or false
  success. Cut power on expendable media; inspect filesystem health, temporary
  files and recovery before retrying.
- [ ] **042f — Resident playback during copy:** prepare a sufficiently large WAV
  while idle. Wait for copying, then run resident notes, arpeggiator and sequencer
  with USB/DIN MIDI releases, expression and clock. Require prompt control/status,
  exact output bytes and no audio underruns. Streamed audition and competing
  file jobs must remain refused. Copy completion must wait for idle before
  publication, including queued notes and latched arp gaps. Clear the arp latch
  through its controls before finalization. Cancel must drain the transfer and wait for idle
  cleanup. Record `usb_copy_io` foreground peak, full `audio_callback` DWT peak,
  throughput, memory high-water and both image hashes. Repeat fragmented files,
  slow media, USB loss and SD faults; forced controller reset must report restart
  required, retain resident playback and prevent buffer reuse before retirement.
  SD reset can leave an owned temporary file; require no access to replacement
  media before reboot. Preparation/finalization stalls are separate idle-only
  measurements. Streamed concurrency remains software backlog, not an unrun
  acceptance case for this implementation.

**Pass:** dated evidence for every case, correct file bytes and ownership, no
false result, data loss or audio interruption. Hands-on setup/listening remains
deferred. Preserve the 85.3713%/86.5040% capacity findings and Phase 2 gate.

## HV-043 — EII offline preparation and tagging

*Note (2026-10-08): the oscillator-2, oscillator-mix and Wavetable steps in this entry are retired by Stage 1 of [the Voice/Preset roadmap](voice-preset-roadmap.md) (single-oscillator Instrument); the original acceptance history is kept below.*

**FA-006 / HV-043f Trim admission (open):** On identified paired images, share a
resident source across two Zones, set a short Zone region/loop override and fill
RAM so the trimmed result fits but a second full source cannot. Trim must publish
correct PCM/frame count and rebased markers; the other Zone remains unchanged
and Undo restores the original region. Repeat cancellation, changed binding and
true allocation refusal with a prior Undo. Pass requires retained current sound,
prior Undo and no candidate/lease leaks; host allocation tests are partial.


**FA-005 / HV-043f long standalone save (open):** On identified images, process
resident mono/stereo samples beyond 5,760,000 frames, save, reboot and cold-load
the standalone WAV/sidecar. Verify native rate, exact frame/channel dimensions,
gain/trim/loop metadata and matching PCM/listening (HV-025). Interrupt/fail a
save and verify playable result/Undo remain. Recording still refuses captures
beyond 120 seconds (HV-030); Instrument's 4 MiB admission remains unchanged.


**Status:** Partial, 2026-09-29. Host checks cover codec levels, normalization,
stereo balance, persistence, cancellation and file-job failures. Selected
console/touch-injected board workflows and DWT checks are recorded below.
Panel/listening, SD recovery and complete loaded-render acceptance remain open.
**Design:** [EII preparation](features/offline-sample-editing.md#eii-preparation-as-built-groundwork-2026-09-28),
[Phase 4 and held-playback backlog](roadmap.md#phase-4--offline-editing-and-mangling).
**Setup:** matching firmware, expendable SD, quiet mono/stereo PCM16 WAVs,
silence, a file with its peak outside a selected trim, and a near-full-scale
source. Include 27,700 and 48,000 Hz sources. Record both image hashes and date.

- [ ] **043a — Panel workflow:** Key Map / Pad Map → Shift → Process → EII
  prep must convert the selected zone immediately, with Undo and separate Save.
  Check touch/softkeys, stale/offline state and page reentry. Shared source PCM
  and other bindings must stay unchanged.
- [ ] **043b — Render and listen:** convert quiet, silent and near-full-scale
  sources at 22.05, 44.1, 48 and 96 kHz. Inspect 27,700 Hz output headers and
  mapped markers. A non-silent output must reach mu-law magnitude 32124 using
  one stereo-linked gain; silence stays zero. Compare source/result at matched
  listening levels and verify root pitch and duration. Check high-frequency
  capture filtering and filter overshoot before normalization.
- [ ] **043c — Persistence:** reload the copy and inspect its preparation flag
  in single/paged Pool metadata. Save/load an Instrument referencing it, then
  save/reboot/load a Project. Keep sample geometry and tag; old untagged files
  default untagged. Copy/save must not persist resident/pinned ownership flags.
- [ ] **043d — Failure and recovery:** cancel during scan and output, fill/remove
  the card, disconnect the frontend and interrupt publication on expendable
  media. Require no source overwrite, false success or automatic mutation replay.
  Inspect owned/orphan temporary files before retrying with a new name.
- [ ] **043e — Render under load:** compare baseline/candidate images while
  resident notes, sequencer, arpeggiator and MIDI run during a long preparation.
  Record foreground step peaks/overruns, callback DWT mean/max and independent
  output continuity. Check stop/note-off responsiveness and SD recovery; audition
  and competing file work stay excluded by existing admission. No new callback
  DSP is present, but foreground storage/bus contention still needs measurement.

**Pass for the existing groundwork (043a–043e):** all checks have dated image/evidence records, correct output and
ownership, no new audio interruption or unbounded foreground stall. This does
not close Phase 2 capacity or approve held-sample playback. Live held-DAC integration and measured capacity remain open.

- [ ] **043f — Immediate resident edits and Undo (partial; complete bench acceptance pending):**
  follow the [common edit lifecycle](features/offline-sample-editing.md#immediate-offline-edits-with-undo-target-2026-09-29).
  Convert a 48 kHz sample to EII from a selected Instrument zone. Verify the new
  buffer reports 27,700 Hz, preserves root pitch/duration and has remapped valid
  markers. Play keys immediately after completion without Save/Assign/Accept;
  inspect dirty state and waveform. Undo must restore the original binding and
  sound. Repeat for Normalize and, when implemented, compression/excitation.
  Exercise repeated edits, page navigation, a source shared by another Track,
  stereo, loops, held notes, low RAM, cancel, target replacement and reconnect.
  Failures must preserve the current sound and prior Undo. Save/reload the sample,
  Instrument and Project; failed save must leave the edited sound playable.
  Capture baseline/candidate DWT and independent output continuity under load.
  Validate Interpolated/Held separately at multiple pitches when that runtime
  change exists; ordinary interpolated playback must retain its performance gate.
  Record matching image identities and listening evidence before closing this
  check. No result for 043a–043e satisfies this new lifecycle gate.

**2026-09-29 EII resampling — host/build evidence only:** filtering, rate/duration,
stereo balance, silence, marker mapping, collapsed-loop rejection, chunk identity
and normalization after filter overshoot have automated coverage. Both firmware
images compile. No connected bench device was available; listening, DWT and the
85% task-specific peak gate remain unrun.

- [ ] **043g — Interpolated/Held comparison (open):** use the same resident
  27,700 Hz mono/stereo material, MIDI/sequence, levels, filter/modulation,
  crossfade and logging settings in three runs: pre-Held interpolation image,
  candidate Interpolated and candidate Held. Record both MCU image hashes and
  DWT callback mean/peak/distribution at idle, normal use and full capacity,
  while foreground EII rendering and UI traffic run. Task pass requires peak
  **≤85% (408,000 cycles at 480 MHz / 48-frame 48 kHz blocks)**, no underruns
  or independent output discontinuity, responsive note-off and no regression
  on ordinary untagged interpolation. Inspect both oscillators, all channel
  modes, fractional ±1/2-octave pitches, short/high-rate loops and release tails.
  Switch mode, retrigger from keyboard, save/reload Instrument/Project and use
  sound Revert. EII process/Undo must not silently change reconstruction mode.
  Match listening levels; expect held stair steps/images rather than the linear
  blend. Sample Edit's streamed audition is not a mode comparison.

**2026-09-29 initial held candidate — compile evidence:** host comparisons and build
results are recorded in the callback performance log. DWT, listening and the
85% peak threshold remain unmeasured because no bench connection is available.
The older 85.3713% / 86.5040% capacity findings are not superseded.

**2026-09-29 connected-board continuation — partial:** the
[connected-board record](callback-performance-log.md#2026-09-29--eii-held-connected-board-continuation)
contains image hashes, captures and measured DWT distributions. EII publication,
three injected keyboard pitches, shared-source preservation, Save/reload with
rate/markers, page reentry, Undo and independent oscillator choice/Revert pass.
An oversized EII job returns NO_MEMORY without changing the binding. The wider
sample-edit suite fails locating a standalone Save As copy; leave that check
open. These results do not close physical/listening, Project/reboot recovery,
cancel/stale-target or complete loaded-render checks.

- [ ] **043h — Additional sampler capture recipes:** use matching firmware,
  expendable SD and mono/stereo PCM16 sources at 22.05, 44.1, 48 and 96 kHz.
  Follow the [capture recipes](features/offline-sample-editing.md#additional-sampler-capture-recipes-as-built-2026-09-29).
  From Key/Pad Map → Shift → Process select each Emax, DSS-1 and Mirage recipe.
  Verify actual rate, duration/root pitch and mapped region/loop bounds; inspect
  PCM quantizer levels and compare quiet, silent, near-full-scale and bright
  sources at matched listening levels. Play keys immediately, retain another
  Track's shared source/held voice, navigate, Undo and save/reload the result,
  Instrument and Project. Keep independent oscillator reconstruction choices.
  Repeat under full playback/MIDI/sequence load; capture DWT, foreground peaks
  and independent output continuity. Exercise low RAM, cancellation, stale
  target, frontend reconnect and failed/removed-card Save. **Pass:** immutable
  source, correct new PCM/rate/markers, no false completion or loss of Undo,
  responsive UI/note-off and no new audio interruption. These are capture
  approximations; passing does not establish original-circuit equivalence.
  **Blockers:** physical/listening, SD/reboot recovery and complete loaded-render
  checks remain unrun until their dated image/evidence records exist.

**2026-09-29 final capture-profile HIL — partial:** six tests pass in 29.45 s
(`logs/sampler-profiles-hil.log`). For EII/Emax/DSS-1/Mirage, a private result
publishes immediately with its expected actual rate and rounded frame count;
three injected keyboard pitches sound while another Track holds the unchanged
looping shared source. Save/reload retains rate/region/loop markers; page
reentry and Undo restore the original binding. Independent oscillator mode,
sound Revert and Held Instrument save/load pass. Daisy profiling SHA256 is
`a2627c5930768b2c35a6d975770cf7a3b0a1e4cff229dc0a3e57ed8b2cbfaaf8`;
ESP32 is `b9a9e14be4521683bde53e457df800b03c41c0ca39977ab732091ba848c7f101`.
Host suites pass 517 shared, 537 frontend and 1,023 Daisy tests; both device
builds and the profiling placement audit pass. The Mirage Process host preview
(`logs/sampler-capture-preview.png`) has readable text and unclipped softkeys;
this is not physical LCD acceptance. Actual listening, ADC/converter transfer
matching, Project/reboot recovery, low-RAM/cancel/stale-target breadth and
complete loaded acceptance remain open.

**2026-09-29 loaded-render screens — partial:** final profiling firmware runs
EII, Emax, DSS-1 and Mirage Process on one selected zone during the common
eight-Mono/two-Held-oscillator workload. All four requested 125-second screens
complete, retain eight resident voices before/after processing and report zero
underruns/dropped triggers; outer peaks are 66.6948%, 64.0756%, 65.3567% and
64.3079%. Actual rate/markers publish correctly. Singleton SD audition stops
by admission design and restarts afterward. Exact image hashes, scope and
raw captures are in the [connected-board record](callback-performance-log.md#2026-09-29--eii-held-connected-board-continuation).
This is not uninterrupted streaming or complete loaded/soak acceptance.
Foreground per-step DWT and physical output continuity during rendering remain
unmeasured; preserve all open physical/listening/recovery checks.

**2026-09-29 normal-image repeat — partial:** normal Daisy
`5c60d616fa312fdd3b00fb077df9282302dc7b6ae5d4b73776571c6d1c172061` and the
ESP32 image above are restored. Six expanded HIL cases pass in 36.82 s
(`logs/sampler-profiles-normal-hil-rerun.log`), including Osc1 Held/Osc2
Interpolated preservation through every capture and Undo. Initial repeat
failure was fixture mode carryover; claiming fresh sounds fixes isolation.
No probe/profiling image is left installed. All unchecked acceptance remains
open, including the separate standalone Save As browse/reload failure.


- [ ] **043i — Mirage DOC32 digital playback:** use matching normal/profiling
  images, expendable SD and the [selected DOC32 profile](features/vintage-sampler-math.md#mirage-doc32-as-built-2026-09-30).
  Load mono/stereo quiet, bright and near-full-scale PCM at known actual rates;
  select Instrument → Osc → Shift → Use Mirage independently on each oscillator.
  Verify next-note application, unchanged held notes, capture independence,
  sound Revert and WXI/Project/reboot recall. Audition root ±octaves, fine pitch,
  live modulation, short loops, long regions, fades, channel selection and seam
  crossfade. Confirm bounded timing at extreme pitch. Run matched Interpolated,
  Held and DOC32 DWT trials and an independent calibrated physical continuity
  probe under the combined loaded scenario; retain all prior capacity findings.
  Compare original-hardware scan/register traces before changing the selected
  slot population; measure frequency quantization, DAC reconstruction and analog
  filter transfer separately from capture processing. **Pass:** reference timing
  and persistence match the documented selected configuration, no new underruns,
  dropped triggers or physical interruption; timing remains within the applicable
  capacity limit. **Blockers:** factory scan configuration, analog matching,
  physical listening, complete load breadth and Project/reboot recovery are open.


**2026-09-30 DOC32 timing/reference validation — partial:** three matched
606-second eight-Mono/two-oscillator trials and ten Pattern file cycles each
complete. Baseline Held / candidate Held / candidate DOC32 peaks are
57.7454% / 59.2158% / 75.4254%; all report zero sampled underruns/dropped
triggers. DOC32 exceeds the broader 70% target; no capacity or phase gate is
closed. Exact image identities, workload, counts and linked memory limits are
in the [connected-board record](callback-performance-log.md#2026-09-30--selected-mirage-doc32-digital-profile).
Host suites pass 522 shared, 537 frontend and 1026 Daisy tests; normal/profile/
probe images and 34-body placement audit pass. Seven initial paired-board HIL
cases pass in 38.84 seconds (`logs/mirage-doc-hil-profile.log`), including Held
and DOC32 WXI recall. Capture/mode/Revert coverage is expanded for the final
normal-image repeat. Factory register traces/slot phase, analog matching,
physical listening, complete load breadth and Project/reboot recovery remain
open. Preserve all earlier capacity findings and the existing task exception.


**2026-09-30 physical continuity — partial:** the probe image above completes
126.50 seconds of loaded DOC32 playback and two Pattern file cycles. A
20-second physical SSL2+ capture has 960000 frames, no clipping and no detected
coarse phase faults or suspect continuity events at threshold 0.82; synthetic
repeat/silence/deletion controls are detected. Only physical input 2 is analyzed;
USB loopback inputs are excluded. The first/last 0.1 seconds are unassessed.
Exact metrics and evidence are in the linked connected-board record. This
short check does not close listening, analog transfer, complete load breadth,
Project/reboot recovery or capacity acceptance.


**2026-09-30 normal-image repeat — partial:** normal Daisy SHA256
`308adcb56b2ab05e28cdd860a40647ff347fd748cd01f77c0e35fa1ea9ceae6a`
and frontend
`a7572d77e97681365c44c1d630beaaff16f0393d6c437fb79b54aaa24cf16c17`
are restored. Eight expanded HIL cases pass in 41.40 seconds
(`logs/mirage-doc-hil-normal.log`), including Mirage capture/Undo with DOC32,
per-oscillator selection, Held/DOC32 sound Revert and WXI recall. An initial
DFU erase-status USB error is recovered by retrying the identical artifact.
The bench returns to an empty idle session with no probe/profiling firmware
installed; final state is in `logs/mirage-doc-normal-final-state.json`.
This does not close any unchecked factory, listening, recovery or capacity gate.

## HV-045 — Browser touch navigation and saved-recording loop editing

- [x] **045-edit-enqueue — Final encoder value under link pressure:** on
  identified paired images, run `test_stereo_seam_controls_and_crossfade` after
  standalone Sample Save/reload and while waveform replies are active. Repeat
  at least three times. Require UI and Daisy `SAMPLE` readback to reach the
  requested 20 ms crossfade, then pass seam, Snap and playback checks. Capture
  any UART queue-full reports. When the link rejects an enqueue, navigation
  must wait for the latest edit's admission; a backend reboot must discard it.
  Host regressions cover deterministic rejection and reboot; physical encoder
  latency/listening remains part of the broader steps below.

**2026-10-12 enqueue correction — selected console checks passed:** Sample Edit
now retains the latest desired values after rejected enqueue, retries admission
on its UI timer and prevents stale metadata from replacing the pending values.
An admitted mutation is never replayed; backend/session loss retires unsent
work. Two widget regressions cover rejection, final-value coalescing,
navigation/seam gating and sample-ID reuse after reboot. All **810 frontend
host tests**, the ESP32 build and repository hooks pass. On unchanged Daisy
SHA-256 `c95a683a415fd39ff3df723edcbc96214e6c97a5be28c3f95087a78baff045bc`
and frontend
`3cb7815e6b9cf8895aa81deef87b23d128affcb59803882f6aee298eab6718c1`,
three Save/reload → rapid crossfade pairs passed: **6 tests**, in **61.45,
62.11 and 61.24 s** per pair. Each verifies 20 ms on both boards, seam/Snap,
audition and Track playback. Deterministic queue rejection and reboot
retirement are host-tested. All three board repeats also captured rejected
Sample Edit enqueues (four, three and four `0x3C` send failures), then reached
the correct final value. These are console-driven board tests, not physical
encoder or listening acceptance. Evidence: `edit-enqueue-*` under
`logs/post-recovery-20261012/` and raw traces
`logs/hil-20261012-{181619,181721,181823}.log`.

**Status:** Open — physical checks unrun.
**Design:** [sample editing](features/offline-sample-editing.md),
[panel integration](roadmap.md#phase-2--groovebox-core-sequencer-and-pads).

**Setup:** Record both tested image identities; use a writable SD card with
`/wavex/recordings`, nested folders and at least 45 WAVs in one folder. Use the
connected touchscreen, encoders, Recording and Link diagnostics.

1. Browse root and nested folders: neither `.` nor `..` may appear. Tap SD and
   each path chip; each must list the addressed ancestor.
2. Drag the file pane up/down, starting on a row and blank space. Reach each
   page's end; use More/Previous, then encoder-select and audition a file on
   every page. A drag must not accidentally open or audition an entry.
3. Record, Save, then open Sample Edit before dismissing Recording. Toggle Loop,
   drag LS/LE repeatedly and encoder-adjust them near each other. Loop must
   remain enabled at valid bounds. Switch Regular/Seam: Regular retains handles;
   Seam aligns end | start and supports loop encoder edits. Repeat on an ordinary
   loaded WAV; verify unfinished takes stay protected.
4. Reset Link counters; exercise idle, sequencer, editor and browse traffic.
   Supported telemetry must not increment Unknown. Invalid/CRC and explicit
   backend errors remain separate. Log any remaining unknown message type.
5. Measure PCNT raw counts and emitted steps for 20 slow and 20 fast detents in
   each direction, reversals and stationary bounce. Compare idle and browsing
   under load; record missed/extra/reversed steps. PCNT1 expects four counts per
   detent. Capture GPIO phases if raw counts differ before tuning the filter.

6. Fill the input queue with debug/key bursts while rendering and browsing;
   turn both encoders in both directions and all four pots, including reversals.
   Interleave Back/Track keys before polling. Compare producer counts with
   delivered control changes: queued navigation takes effect first, accepted
   motion is delivered once, and no old whole delta reappears after switching
   pages. Log input-drop counts and distinguish key-queue rejection or explicit
   magnitude saturation from physical PCNT/ADC loss.

**2026-10-01 host verification — partial:** four production-dispatch regressions
cover a full 64-entry queue, repeated bidirectional turns/four pots, Back/Track
ordering, fractional detents and extreme-count saturation. Device load, input
latency and physical edge/detent agreement remain unrun.

**Pass criteria:** All files remain reachable, touch/encoder selection agrees,
saved loop edits survive backend readback and supported traffic does not count
as Unknown. Listen for audition interruptions during marker edits and record
their duration; the existing stream reopen/prebuffer behavior needs acceptance.
PCNT reliability remains open until measured detent/edge counts agree.

**Blockers:** Physical panel/listening and encoder waveforms unmeasured for this
change. This check does not close callback capacity or any phase gate.


## HV-046 — Sample Pool import without Track assignment

**Status:** Open — physical/listening, loaded recovery and soak unrun.
**Design:** [ownership migration](architecture.md#53-musical-ownership-hierarchy-target-design-revised-2026-10-08),
[Phase 2.5](roadmap.md#phase-25--sampler-instrument-layer).

**Setup:** Matching current-protocol debug boards, writable SD with sixteen short
PCM16 WAVs, occupied and empty Tracks, and both managed console logs. Record
image hashes and source commit. Back up the current Project before bench tests;
`test_load_to_track.py` resets resident samples and Track sounds after each case.

1. Sample → Samples → Card, select a WAV and choose **Load** (memory-only).
   Load while an empty Track is selected: every Track and
   MIDI route must retain its prior value. The new Sample is pinned and editable.
2. Occupy a Track, import another WAV and verify no replacement prompt or
   temporary Instrument creation. Unassign the Track and verify imported
   Samples remain available in the Pool.
3. Import sixteen distinct drum samples with one selected Track. Verify all
   sixteen resident identities and unchanged Track bindings. Reimport twenty
   times; the same asset must reuse one resident ID, with no duplicate PCM.
4. Use **Load & Play** explicitly (HV-050o). Confirm replacement names the prior
   sound; only this action changes the Track. Import further WAVs afterwards.
5. Audition/import under a playing Pattern; inspect failures, full RAM, SD
   removal, exit during load and peer restart. Check terminal failure messages,
   no stale completion/assignment, and note release. Listen and measure the
   existing callback/SD gates separately; a Track readback is not audio evidence.

**Pass criteria:** Import never sends a Track mutation; explicit assignment
remains available; retained Samples can populate multiple Zones of one Kit.
Record all failures and leave recovery/listening checks open until exercised.
The unassigned Instrument and shared-edit cases belong to subsequent migration
steps; this entry cannot establish that the full Instrument Pool exists.

**2026-10-05 two-board checks — partial:** on `feature/instrument-pool`, based
on `c3d688eb` plus this change, all six functional import cases pass: unchanged
sixteen-Track bindings/MIDI routing, occupied Track preservation, pinned Samples
after unassignment, explicit replacement confirmation, twenty reimports using
one identity, and sixteen distinct Pool entries with unchanged Tracks. The
pagination timing window was unavailable and the optional invalid-WAV fixture
was not supplied (two skips); failure correlation has a host regression.
Evidence: `logs/instrument-pool-import-hil-final.xml`,
`logs/hil-20261005-232732.log`.
All six cases also pass after the sidecar-reader placement correction in
`logs/instrument-pool-import-hil-sidecar.xml`. Legacy SFZ picker/load and note
release pass in `logs/instrument-pool-legacy-instrument-hil.xml` (prior reader
placement; that path uses the unchanged SFZ file owner).
An existing saved Sample also imports with its start/end, loop bounds and
crossfade retained (`logs/instrument-pool-saved-metadata.log`, all Tracks empty).
The first screenshot exposed an unsupported dash glyph in the destination
label and cards overlapping the hint; plain text lines and the reserved hint
gutter correct both. All six functional cases pass again with this final layout
(`logs/instrument-pool-import-hil-screen-final.xml`).
The final serial screenshot passes length/CRC checks and was visually inspected:
`logs/instrument-pool-import-screen.png` shows Import, the Sample Pool destination,
no Track picker and a readable completion hint. This is a display capture,
not physical touch/encoder or acoustic acceptance.

Tested firmware 0.5.0/protocol 12 image SHA-256:

- Final ESP32 flashed app: `18359afd5c72954fcde79a1980f4f3a59102435528bfe43d103ed5db0d75b77a`.
- Earlier functional-check ESP32 app: `178feda8a3ee8697035f73b06291d3a382c6866c9d324218468ff878c5349c6b`.
- Final Daisy volatile SRAM ELF: `a82dc80c628a982611f0cc2d020ec8aac1fd0361a3128b48838f2921166aade2`.
- Prior six-case/legacy-loader Daisy ELF: `8f36206d6aa3494ba1553602970895e541c2546fa6fff447c49a997a6361717b`.

Initial failed runs remain in `logs/instrument-pool-import-hil.xml`
(debug FIL placement and fixture issues),
`logs/instrument-pool-import-hil-restart.xml` (ESP32-only restart leaves browse
without UART replies), and `logs/instrument-pool-import-hil-recovered.xml`
(four pass, two fail due to stale Manager readback/end-of-directory test setup).
The known peer-restart failure required a fresh volatile Daisy load; HV-034
recovery remains open. Later harness retries are retained separately. These
functional results do not establish listening, capacity, SD-removal, load/exit
recovery, persistence or soak acceptance, and persistent Daisy QSPI was unchanged.

## HV-047 — Sample map authoring without Shift

*Note (2026-10-08): the oscillator-2, oscillator-mix and Wavetable steps in this entry are retired by Stage 1 of [the Voice/Preset roadmap](voice-preset-roadmap.md) (single-oscillator Instrument); the original acceptance history is kept below.*

**Status:** Open — physical controls, listening, persistence and recovery unrun.
**Design:** [Sample maps](ui-architecture.md#sample-maps-as-built-2026-10-06),
[protocol 13](features/inter-mcu-protocol.md#sample-map-authoring-protocol-13),
[Phase 2.5](roadmap.md#phase-25--sampler-instrument-layer).

**Setup:** Matching protocol-13 boards, writable SD, at least sixteen short
drum WAVs and pitched samples with known roots. Back up the Project; automated
checks reset resident Samples and Track sounds. Record image hashes, source
commit, UART logs and audio evidence. Use an occupied second Track to detect
unintended edits. The current Instrument remains Track-owned; independent
Instrument Pool ownership and retention are subsequent migration work.

1. Import Samples into the Pool. Open Instrument → Sample Map; verify the
   selected oscillator and current Pads/Keys mode. Select an empty destination,
   Choose sample, and tap one Sample. Verify assignment and audition without
   Shift, then repeat through touch and physical controls.
2. Choose sample → Multiple. Select Samples in a different order from the
   browser, including across pages; verify numbered selection order. Apply
   samples fills consecutive pads from the selected destination. Cancel before
   Apply must leave the map unchanged. Exceed the remaining destinations and
   verify Apply is disabled. Repeat for sixteen pads and oscillator 2.
3. In Keys, assign several Samples using Spread keys, then Keep ranges. Verify
   contiguous spread boundaries, displayed roots, retained custom ranges in
   Keep ranges, and unchanged other oscillator/Tracks. Exercise all 32 zones.
   Apply/Revert range edits and listen at boundaries and velocity limits;
   spread roots are geometric midpoints, not detected Sample pitches.
4. Switch Pads/Keys using the visible tabs or Use Pads/Use Keys. Confirm that
   populated-map conversion requires confirmation; Cancel preserves the map.
   Pads uses C4–D#5/full velocity on both oscillators. Keys retains those ranges
   and removes one-shot flags; it does not restore earlier key splits. Verify
   rejection of occupied zones above slot 16 and Wavetable oscillators, then
   Save copy and test WXI/Project recall and reboot independently.
5. Stop a long batch after several confirmations. Verify only the acknowledged
   prefix changes. Repeat with Track switching, UART loss, peer restart and an
   explicit backend error. No subsequent edit may be replayed or sent to a new
   Track. A batch is a sequence of confirmed edits, not an atomic transaction.

6. **2026-10-12 shortcut acceptance (open):** use current matching firmware and
   the Sample → Voice → Preset → Track model, with an occupied Track retained
   as a control. In Sample → Samples → Memory, select a pitched sample and
   **Play on keys**. Cancel replacement once, then confirm **Replace Tn**.
   Verify the Keys screen opens only after confirmation and listen at low,
   middle and high pitches; the default map is 0–127/full velocity/root C4.
   Repeat on an empty Track, with a rejected bind and a disconnected peer.
   Use **To Voice** on both a kit and a split keyboard Voice; assign once and
   verify other pads/zones, custom ranges, root and sound settings survive.
   In Voice → Map, use **From card** to load a WAV directly onto a selected
   pad and key zone; cancel once, then repeat while changing the cursor Voice,
   Track, map revision and backend session. No late result may assign elsewhere.
   In Keys, **New drum kit** → **Create drum kit** must open ordered selection
   without name entry. In Pads, **Fill pads** must enter multiple selection
   directly. Fill sixteen pads across Pool pages, stop a batch, and listen to
   each pad. Repeat through touch and encoder/keypad, inspect destination text,
   save/reboot/reload, and measure idle/selection redraws with profiling off in
   the final image. Card-load failures must leave the existing destination
   intact; imported assets may remain in Memory. Preserve previous gate results.

**2026-10-12 verification:** 822 ESP32 host tests (including real-LVGL sample/pad
widget checks) and ESP32 firmware compilation pass; the C4 regression fails
against the previous implementation (root 63). The panel, listening, recovery,
persistence and rendering measurements in step 6 are unrun. No capacity or full phase gate is closed.

**Pass criteria:** Common assignment, mode switching and range editing need no
Shift; the destination, replacement range and selection order are clear.
Samples and other Track/oscillator data survive the operations described above.
No notes remain held after audition, conversion, page exit or interrupted edits.
Physical/listening, save/reboot and recovery results must be recorded separately
before acceptance; this entry does not close callback capacity or a phase gate.

**2026-10-06 verification — partial:** shared 525, Daisy 1072 and ESP32 591 host
tests pass, including real-LVGL lifecycle/idle rendering, cross-page selection,
Stop-prefix behavior and batch correlation. Four focused backend cases pass
ASan/UBSan, including malformed oscillator selectors and conversion bounds
(`logs/map-authoring-asan.log`). The new ordered-selection regression fails
against the prior production page and passes with this implementation
(`logs/map-authoring-before-regression.log`). Both production images compile.

Two new console-driven board workflows and all six Sample Pool import checks
pass: ordered pad filling, Cancel, destination limits, keyboard spread, both
mode conversions, oscillator-2 assignment and other Track preservation. The
import pagination window and optional invalid-WAV fixture were unavailable
(two skips). Evidence: `logs/map-authoring-final-hil.xml`,
`logs/hil-20261006-140456.log`. Earlier harness timing failures are retained in
`logs/map-assignment-hil.xml`, `logs/map-assignment-hil2.xml` and
`logs/map-assignment-hil3.xml`; explicit picker/mode readiness waits resolve
those failures. Serial captures in `logs/map-authoring-pads.png`,
`logs/map-authoring-keys.png` and `logs/map-authoring-picker.png` were visually
inspected; the first Keys capture exposed a covered page counter, corrected
before the final layout check. Display captures do not validate physical touch.

Initial combined-pass firmware 0.5.0/protocol 13 image SHA-256:

- ESP32 flashed app: `60c7439417346a821c70ed73e237b442af64da934000e58701f1f6c9f7244b6b`.
- Daisy volatile SRAM ELF: `e7b4f71f36bd78053a0e2999e12a06e9d915b2b8145f33528ad51f702894af84`.

All eight functional checks pass again after the counter correction, with the
same two optional skips (`logs/map-authoring-counter-hil.xml`,
`logs/hil-20261006-141426.log`). Final ESP32 app SHA-256:
`7af372471949ede97732fc3355598999f6c085bb03208d7fdb9a55def9db097e`;
the Daisy SRAM ELF is unchanged. The three captures above were regenerated on
these final images (`logs/map-authoring-demo.log`).

**Blockers:** Physical/listening, full-map board batches, interrupted-batch
recovery, WXI/Project recall, reboot and soak checks remain open. ESP32 flashing
was followed by a deliberate fresh SRAM load for the known HV-034 UART restart
issue; recovery is not fixed. Daisy persistent QSPI was unchanged. The separate
debug Sample Save DMA issue and callback capacity findings remain open.

## HV-048 — Instrument Pool and Project 2.0

*Note (2026-10-08): the oscillator-2, oscillator-mix and Wavetable steps in this entry are retired by Stage 1 of [the Voice/Preset roadmap](voice-preset-roadmap.md) (single-oscillator Instrument); the original acceptance history is kept below.*

**Status:** Open — host/compile validation and selected two-board checks; full
physical/listening, recovery, reboot and capacity acceptance remain pending.
**Design:** [architecture §5.3](architecture.md#53-musical-ownership-hierarchy-target-design-revised-2026-10-08),
[Project persistence](features/project-persistence.md),
[Phase 2.5](roadmap.md#phase-25--sampler-instrument-layer).

**Setup:** Matching protocol-13 firmware on both boards, writable test SD with
short drum and pitched samples. Record image hashes, source commit, UART logs,
SD failure diagnostics and audio/DWT evidence. Legacy Project files are
incompatible: inspect and remove only old `.wxp` files and their owned Instrument
snapshot directories, retaining source Samples, Instruments, Banks and Patterns;
recreate a named Project using current firmware. Never use full-card formatting
as Project cleanup.

1. Create/import Instruments, replace and unassign Track bindings; verify sounds,
   names, maps, edits and dependencies remain available for explicit reassign.
   Share a sound between Tracks, edit it and verify both playback maps update;
   MIDI routing, allocation override, Arp, pan/pitch trims and mixer stay independent.
2. Duplicate the sound; verify edits to the duplicate do not change the source,
   while Sample assets remain shared. Refuse removal of assigned or stale-ID/
   revision objects. Unload must refuse Samples owned by unassigned Instruments,
   render Undo or sounding/retired voices.
3. Save shared, unassigned and empty Instruments; inspect Project format 2.1 and
   WXI snapshot format 1.1 headers. New/Load/reboot must restore table identity,
   Track links and Sample edits, including Instruments in table slots above 32.
   Load a Project saved as 2.0 by the previous image. Fill all 128 objects with
   fewer than 16 assigned Tracks; further creation/import must refuse
   without evicting state. Record Project Load/Save time with a full table.
4. Make a later unassigned snapshot/dependency unavailable and Load. Verify full
   rollback: old sound identities, PCM, edits, names and Undo remain intact.
   Repeat with cancellation, low memory and card interruption. Retain partial
   results and exercise [HV-007](#hv-007--project-save-load-and-recovery) recovery.
5. Measure worst-case callback/control timing during shared edits, Pool saturation,
   Project transactions and Sample ownership updates. Exercise both oscillators,
   full maps and all Tracks; no deadline/capacity claim follows from host results.
6. Bank import from the Banks page: check the grid, paging, encoder focus and
   selection on the panel, the Replace preview's Track list and the result
   text. Add a dense selection
   with some own slot numbers taken and confirm the moved sounds' slots; force a
   missing WAV and a memory refusal and verify nothing changed; Replace a slot
   shared by two Tracks while both hold notes and confirm only those Tracks stop
   and then play the new sound. Replace complete set from a full Bank with
   Tracks playing: confirm every Track stops, keeps its slot number and plays
   the new sound, shared samples are not reloaded, and a card pulled mid-load
   reports the failed slots. Record foreground service time for a full
   128-sound import and complete-set replacement.
7. Resident Program Change ([design](features/bank-persistence.md#midi-program-change-resident-preset-slots-2026-10-07)): with sounds in several
   Pool slots, send DIN and USB Program Change on routed, Omni and opted-out
   channels; confirm matching Tracks switch to slot n with no card activity,
   held notes on unchanged Tracks continue, an empty slot changes nothing and
   CC0/CC32 are ignored. Measure PC-to-sound latency under load. HIL needs a
   Pool-slot console readback first (roadmap backlog).

8. Sounds page (backlogged, unrun): on the panel, grid paging and focus; Assign
   to an empty Track, Replace on a Track with confirmation and Unassign,
   verifying the Track plays the expected sound; Duplicate; Move to an empty
   slot and onto an occupied one (swap; Tracks keep their sounds); Copy over an
   occupied slot after the Replace confirmation; Rename; Remove asks then
   unassigns its Tracks; New Keys/Kit; Import... into an empty slot from a WXV
   and an SFZ (no Track changes, the sound appears at that slot); Presets ↔
   Voices navigation keys; disconnect the link mid-command and confirm the result
   is reported unconfirmed. (Export selected and Import from one Bank slot moved
   to the Presets page in Stage 6c: see HV-050h.)

**2026-10-07 smoke (partial):** `35facc78` flashed with `make flash-all`; after a
Daisy reset (the link did not recover from the flash sequence on its own, the
known UART peer-restart finding) Project and the Banks page reached ready on
the panel, read slots and enabled Open and Save as Bank. Steps 6 to 8 remain
unrun.

**Pass criteria:** Pool lifetime is independent of Track assignment; shared sound
edits are coherent; failed operations preserve live state; versioned persistence
restores assigned and unassigned definitions. Audio, physical controls, recovery,
reboot and capacity acceptance require separate recorded hardware results.

**Blockers:** Identity-addressed Pool commands/UI and independent Instrument
selection/audition are not exposed yet, so their physical procedures await that
migration step. Legacy test-card cleanup remains pending: the card is not
host-mounted and the current console exposes no file-delete operation. A new-format
Project was created and recalled as recorded below; old Projects are rejected,
not migrated. Existing HV-034 UART peer restart, SD/DMA recovery findings and
85.3713%, 86.5040% and 121.8796% callback observations remain unresolved gates.

**2026-10-06 verification — partial:** production ESP32 and Daisy images compile;
shared 528, Daisy 1080 and ESP32 591 host tests pass (including the late-import
failure regression). All 98 loader/Project session cases pass AddressSanitizer
with leak detection (`logs/instrument-pool-asan.log`). Tests cover all 32
unassigned objects, shared identities, independent Duplicate edits, dirty sound
retention, stale IDs/revisions, missing unassigned assets and candidate rollback.

Three two-board checks pass (`logs/instrument-pool-persistence-hil-final.xml`,
`logs/hil-20261007-020304.log`): two imports retain their shared Samples after both
Tracks are unassigned; quick assignment retains the previous Instrument's
Samples; Project Save/New/Load restores an unassigned seven-zone Instrument and
refuses dependency unload while all Tracks remain empty. The new saved fixture
is `HIL Pool 38616588547994`. This does not establish separate Pool UI, shared
held-note listening, full-capacity board operation, reboot or recovery acceptance.

The first SRAM Save failed with `SDIO buf=3002c934`, exposing the Project session's
embedded FatFs window in D2 (`logs/instrument-pool-persistence-hil.xml`). The
linker now retains that owner in AXI (`s_project_session=2404d2cc`), and the final
save/load checks above pass with the existing SD/AXI and heap constraints intact.
The separate Sample Save DMA issue remains open. The `-Og` and `-O2` SRAM profiles
exceed linked memory/heap limits; the `-Os` functional image fits. Production
`-O2` compile/placement checks pass, without a new DWT or capacity claim.

The three-check run used Daisy volatile SRAM ELF SHA-256:
`3305fbfdaa479916740292e301324ac662dddb8e131a6470eec1cc3e4de712f9`.

After formatting and clean staged hooks, the final installed pair passes two
checks: SFZ import admits and releases a voice, and Project Save/New/Load again
retains an unassigned seven-zone Instrument (`logs/instrument-pool-installed-pair.xml`,
`logs/hil-20261007-021019.log`). The second fresh fixture is
`HIL Pool 39033627457872`; voice admission is not a listening or timing result.
Installed image SHA-256:

- ESP32 persistent app:
  `5e9e772a128fddf851ea23c01118a15c5fb9514ae120d9be5dc35317508af2a4`.
- Daisy volatile `-Os` SRAM ELF:
  `8255afed0fa40d24488fe397798333229930af5f8a4fb031fa19d1dc3739b62f`.

Daisy persistent QSPI is unchanged. Failed debug build and initial hardware
transcripts are retained; no memory guard was relaxed.

## HV-049 — Kit steps and the pads × steps grid

**Status:** Pending — Stage 4 of the [Voice/Preset roadmap](voice-preset-roadmap.md)
is host-tested and builds for both MCUs; none of it has run on the boards.
**Design:** [sequencer](features/sequencer.md),
[Pattern management](features/pattern-management.md),
[inter-MCU protocol](features/inter-mcu-protocol.md#kit-steps-protocol-20).
**Setup:** Matching protocol-20 images, a kit Voice on one Track and a keyboard
Voice on another, short distinct samples per pad, audio capture. Existing
Pattern and Project files are refused; recreate them.

- [ ] **049a — Pads × steps grid:** focus the kit Track on the Sequencer page.
  The rows read Pad 1-4 with Pads -/+ paging to Pad 16. Touch cells to add
  and remove kick, snare and hat on one step; they sound together at their
  own velocities (change one pad's velocity on the VELOCITY tile and hear it
  alone change). **Pass:** the grid, tiles and sound agree; a keyboard Track
  keeps the Track rows and Notes page; rebinding a Track between a kit and a
  keyboard Voice switches the view within about two seconds and loses neither
  the pads nor the lanes.
- [ ] **049b — Whole-step retrig and probability:** set retrig and probability
  on a three-pad step. **Pass:** all pads repeat and drop out together.
- [ ] **049c — Sixteen pads and the event bound:** fill all sixteen pads of one
  step, then of several Tracks. **Pass:** no underruns or drops; record how many
  voices sound (eight render lanes) and which pads are refused.
- [ ] **049d — Recording:** with a kit Track armed, Step rec and Live rec from
  the Play-page pads and a MIDI controller (quantize off, step and half-step).
  **Pass:** the pad bits and velocities land on the played step; Erase clears
  only the held pads.
- [ ] **049e — Persistence and refusal:** save and reload a Pattern and a
  Project with pad steps; try an older Pattern and Project file. **Pass:** pads
  and velocities round trip; the older files are refused with a clear message.
- [ ] **049f — Memory:** note Daisy SRAM headroom (about 3 KB above the 16 KiB
  heap reserve after Stage 4), and load a full 128-Pattern Project with
  sample memory in use. **Pass:** loading succeeds or fails cleanly with the
  current session intact.

## HV-050 — Presets: flattened keys, layers, Program Change, Bank 4.0, Project 4.0, the global cursor and mode and tab navigation

**Status:** Pending — Stages 6a-7d of the [Voice/Preset roadmap](voice-preset-roadmap.md)
are host-tested and builds for both MCUs; none of it has run on the boards.
**Design:** [track and Voice model](features/track-and-patch-model.md),
[inter-MCU protocol](features/inter-mcu-protocol.md#preset-pool-protocol-21),
[Project persistence](features/project-persistence.md).
**Setup:** Matching protocol-21 images, a keyboard Voice and a kit Voice in the
Voice Pool, audio capture and a MIDI controller. Existing Projects (3.1 and
older) are refused; recreate them. Stage 6b adds the Presets page and the Preset
editor (host-tested, see 050g); steps b-e can use them or send `MSG_PRESET_OP` /
`MSG_PRESET_EDIT_OP` from the console.

- [ ] **050a — Bridge Assign:** on the Voices page assign a keyboard Voice and
  a kit Voice to two Tracks. **Pass:** each Track's chip shows the Voice's name,
  plays as before, the kit Track shows the pad grid, and re-assigning does not
  grow the Preset count.
- [ ] **050b — Split and layer:** build a Preset of two refs split at a key,
  then two refs layered. **Pass:** the split plays one Voice per side; the
  layer plays both; ref volume, pan and tune and Preset master and transpose are
  audible and match the values sent.
- [ ] **050c — Live edits by layer:** with a layered Preset held, edit the
  filter of one Voice. **Pass:** only that layer's notes move.
- [ ] **050d — Program Change:** save Presets in slots 1-3 and send Program
  Change 0-2 to a Program-Change-enabled Track. **Pass:** the Track follows,
  an empty slot changes nothing, and the old Preset stays in its slot.
- [ ] **050e — Key capacity and cost:** stack Voices until a Preset flattens to
  exactly 128 keys, then try one more. **Pass:** the extra ref is refused with
  an error; the 128-key Preset plays. Record the DWT callback cost of a note no
  key matches on a 128-key Track (the scan is 128 compact keys), and Daisy SRAM,
  ITCM and sample-arena headroom.
- [ ] **050f — Persistence:** save and reload a Project holding multi-ref
  Presets and Program Change Tracks; try a 3.1 Project. **Pass:** Presets,
  refs and Track bindings round trip (since Stage 7c through the Project's
  `sounds.wxb`: see 050k); a Project below 4.0 is refused with a message.
- [ ] **050g — Preset pages on the panel (Stage 6b):** open Presets from the
  root softkey (Voices beside it; Project files on Shift) and from the Track
  page's Assign. On the Presets page create an empty Preset, one from a Voice,
  duplicate, rename, assign it to a Track that plays another Preset (the key
  reads Replace on Tn and the detail names what is replaced), unassign, and
  remove one a Track plays (the detail names the Track). Open Edit: add up to
  eight Voices through the picker, turn the encoder and E1-E4 on every tile,
  drag a tile, change type, try to add a ninth Voice and to push a stack past
  128 keys. Use Edit Voice on layer 2 and edit its filter. **Pass:** nothing is
  clipped or overlapped at 1280x800 (grid cards, the eight ref rows, the twelve
  tiles, the encoder strip, the header pill); every refusal is readable on the
  hint line and the values fall back; the Voice editor header reads "Layer 2:
  <Voice name>" and the edit moves only that layer's notes; changing the Track
  returns to the first Voice; EFFECT SEND shows "no FX yet".
- [ ] **050h — Bank 4.0 save, export and import (Stage 6c, extended in 7c):**
  with three or more Presets in the pool, two of them sharing a Voice and one
  Voice used by no Preset, Save as Bank > Whole set from the Presets page and
  Save as Bank from the Banks grid. **Pass:** each message counts the Presets
  and Voices saved (the Voice no Preset uses included, none left out); the new
  Bank opens with the Preset names and types on the grid and the shared Voice
  appears once (the Bank file is smaller than the sum of its Presets' Voices).
  Then Export marked with two Presets: **Pass:** only those Presets and the
  Voices they name are saved and the message counts the Voices left out. On the
  Banks grid: Add selected over occupied slots
  moves the Presets that find their number taken and lists them, copies the
  Voices into free Voice slots and leaves the working Presets, Tracks and a
  sounding note untouched; a repeat Add copies again. Replace selected names
  the Tracks on the replaced slots and, after confirming, they keep their
  Preset slot numbers and play the imported Presets. Replace complete set
  stops all Tracks and leaves each Track on the same Preset slot number (empty
  where the Bank has none). Import... on an empty Presets slot places one Bank
  Preset there. Fill the Voice Pool and then the Preset Pool and import again:
  each refusal reads as a size report and nothing changes. Add a Bank that has a
  Voice no Preset names: the result says how many Voices were left behind, and
  with Shift > Voices: All they come too (Add Voices alone imports only the
  Voices). Replace complete set brings every Voice, the unnamed ones included.
  Open a Bank saved by an earlier build (3.0): it is refused with a message.
  Save copy with WAVs Off and On. **Pass:** audio never underruns during Add; no layout clipping at
  1280x800 on the grid, its confirmation or the Presets page's new keys. Also
  record the AXI SRAM headroom and the SDRAM staging a 128-Preset import needs.
- [ ] **050i — Global cursor, Voice editors and PLAY_STOP (Stage 7a):** the
  header shows Track, Preset and Voice chips on every page. **Pass:** stepping
  the Track with TRACK_PREV/TRACK_NEXT moves the Preset and Voice chips to that
  Track's Preset and its first ref Voice (a Track with no Preset shows only the
  Track chip); focusing a Preset on the Presets page moves both, selecting a
  Voice on the Voices page or a ref row in the Preset editor moves only the
  Voice chip; the chips stay readable beside the seven-tab Voice editor (the
  Preset chip hides first). The Voice editor (every tab), Key Map, Sample Map,
  Pad Map, Pad Sound and Tags edit the chip's Voice, including a Voice no Preset
  plays (nothing audible changes on any Track), and show "Not on Track n - notes
  play Track n's Preset" when the Voice is not on the current Track; note keys
  and pads still sound the current Track. Remove a Voice another page has as the
  cursor: the editor shows "No Voice selected". PLAY_STOP starts and stops the
  sequencer from the Sample, Voice and Settings pages, its LED follows the
  transport, no page reacts to the key. (REC became global in Stage 7b: 050j.)
- [ ] **050j — Global REC and Track setup (Stage 7b; navigation moved to
  050l):** REC, from the Sample, Mixer and Voice pages, arms live recording on
  the current Track (a note held on that Track while the transport plays records
  into its row), its LED lights on every page while armed, and a second press
  disarms; REC does nothing while a Song plays or the link is down, and does not
  start sampling. **Pass:** Sequence -> Tracks holds the Track grid, Preset
  assignment, MIDI input, Program Change and Polyphony only, with no level, pan
  or mute; those work on Play -> Mixer. Voice -> Voices -> Import -> From file
  imports a Voice file. The Voice editor has no Browse button. Cards and labels
  are readable and untruncated at 1280x800 on the panel.
- [ ] **050k — Project 4.0: sounds in the Project folder, Save / Discard /
  Cancel (Stage 7c):** with Voices and Presets in the pools, Tracks bound,
  a Pattern, a Song, a Scene and a sample edit, Save as a new Project name.
  **Pass:** the card holds `<name>.wxp` and `<name>/sounds.wxb` (inspect on a
  PC: the Bank opens on the Banks grid after being copied to the Banks folder
  and lists every Preset and Voice, including a Voice no Preset names); Save as
  the same name again is refused as existing. New: **Pass:** the Tracks are
  unbound, Patterns, Songs and Scenes are empty and the Voices and Presets are
  still there. Load the Project. **Pass:** the Pools hold the saved Voices and
  Presets at their slot numbers, every Track plays the Preset slot it was saved
  on, the sample edit, mixer, tempo, Pattern, Song and Scene return, and the
  Project line reads clean. Load a Project with a different sound set while a
  large set is resident. **Pass:** it completes without needing both sets
  resident, or refuses with a size report before anything changes. Edit a
  Voice, then press Load and again New. **Pass:** each asks Save / Discard /
  Cancel naming sound changes; Cancel changes nothing, Discard replaces, Save
  writes the Project in place first and then loads. Edit a Pattern step, the
  mixer, a Track's MIDI input, tempo and a Scene in turn. **Pass:** each marks
  the Project as having unsaved sequence changes. Start from New and Save with
  no name. **Pass:** it asks for one. Failure cases (each leaves the session
  and the previous Project as they were, with a plain message): remove
  `sounds.wxb` and Load; replace it with a Bank saved by the earlier build;
  remove a Voice's WAV and Load; pull the card or fill it during a Save and
  during a Save over an existing Project (the previous `.wxp` and `sounds.wxb`
  both load afterwards). Record the time of a Save and a Load of a full pool,
  audio underruns during Save, and the SDRAM headroom during a Load (the
  Bank owner's candidate plus the 7.30 MiB Project document).
- [ ] **050l — Mode and tab navigation panel checks (Stage 7d):** the six
  mode keys, TAB_PREV/TAB_NEXT, EDIT, the header strip and the Back icon on
  the panel. **Pass:** each mode key opens its mode at the tab last used there,
  pressing the lit key again goes to the mode's first tab and drops any pushed
  sub-page, and exactly the open mode's LED is lit. TAB_PREV and TAB_NEXT step
  the tabs and wrap at both ends, and do nothing on a pushed sub-page. Tapping
  a chip selects its tab; on Voice (nine tabs) the strip scrolls by touch and
  keeps the current tab in view, and the Track and Voice cursor chips stay
  visible. The Back icon (dimmed at a mode's root) and the BACK key pop a
  sub-page (picker, dialog, editor opened from a list) and never leave the
  mode; a page with an in-flight edit refuses both Back and the tab keys. No
  page shows a Back softkey. EDIT: on each list tab (Sample -> Samples Memory
  view, Voice -> Voices, Preset -> Presets, Sequence -> Patterns and Songs) it
  jumps to the editor tab for the focused item, and its LED is lit exactly
  where that works (unlit on Preset -> Banks, Sample -> Samples Card view and
  Sequence -> Steps); on Play tabs it opens Preset -> Edit for the Track's
  Preset and is unlit when the Track plays none. Encoder Select does the same
  on those lists, except that Presets in Export mode and Banks still toggle
  their mark. Sample -> Samples: the Memory/Card toggle (SOFT1) keeps its view
  across tab and mode changes, resident files carry `[loaded]` in Card view, and
  an unsaved take is badged in Memory view. Play -> Mixer: Store, Recall,
  Slot -, Slot +, Clear on the Shift row, the second encoder steps the slot,
  and Store over an occupied slot and Clear each ask for a second press.
  The matrix positions of TAB_PREV, TAB_NEXT, EDIT and the six mode keys, and
  the LED channel of EDIT, are provisional:
  verify each against the panel and correct the key-map table and LED channel
  in `hardware_config.h`. Record any touch target on the strip or Back icon
  that is hard to hit.
  **Stage 7e additions (main menu and Home):** the device boots onto the
  main menu with all six mode LEDs dark; each of the six cards opens its mode at
  the tab last used there (check by leaving a mode on a non-first tab, going
  Home, and touching its card). The Home icon, left of Back, opens the main menu
  from a mode root and from a pushed sub-page (the sub-page is dropped), and is
  dimmed on the main menu. Back, by icon and by the BACK key, pops a sub-page,
  then at a mode's root goes Home, and does nothing on the main menu; Back is
  dimmed only there. A page with an in-flight edit refuses Home as it refuses
  Back. On the panel, check that the 52 px Home and Back icons are easy to hit
  beside the Shift chip, and that Voice (nine tabs) still shows the Track and
  Voice chips with the strip scrolling.
- [ ] **050m — Clear all sounds (Stage 8a):** with Voices and Presets in the pools,
  Tracks bound and a sample edit not yet saved, open Preset -> Banks, press Shift and
  **Clear all...**. **Pass:** a confirmation names the Voice and Preset counts and the
  Tracks that go silent, offers Save as Bank... / Clear / Cancel, and uses the
  destructive style on Clear; the Back icon and BACK key behave as on any dialog and
  there is no Back softkey. Cancel changes nothing. Hold a note on Track 1 (or run the
  sequencer), then Clear. **Pass:** the note stops without a hang or click beyond the
  usual note-off, every Track is silent and reads unbound on Sequence -> Tracks, the
  Voices and Presets tabs are empty, the cursor chips drop the Preset and Voice, loaded
  samples remain on Sample -> Samples (unload each explicitly), the Project line reads
  as having unsaved changes, and playing the pads or MIDI input makes no sound.
  Save as Bank... from the dialog, name it, and confirm the new Bank holds the set and
  the pools are cleared only after the write finished; with the card full or removed,
  **Pass:** nothing is cleared. Save the Project, then open the dialog again.
  **Pass:** it offers Clear / Cancel only. Press Clear during a Bank import and a
  Project save. **Pass:** it is refused as busy and nothing changes. Record the time to
  clear a full pool and any audible artefact. HIL: `tests/hil/test_clear_sounds.py`
  (not run on the bench until this step).
- [ ] **050n — ROM waveforms and the Init sounds (Stage 8b):** reset the Daisy and
  look at the header. **Pass:** it reads `T1 | P1 Init Saw | V1 Init Saw`; the Voices
  and Presets pages list Init Saw, Init Square, Init Triangle and Init Sine in slots 1
  to 4; Sequence -> Tracks shows only Track 1 bound; the Project line reads as having no
  unsaved changes; and a key on the Play keys makes a plain saw. **Listening check
  (alias-free sweep):** for each of the four Presets in turn, bind it to a Track and
  play (or sequence) a slow chromatic sweep from the lowest to the highest key, on the
  keyboard and by MIDI. **Pass:** the pitch is steady and in tune (A4 reads 440 Hz on a
  tuner or spectrum), each octave boundary steps without a click or a level jump larger
  than a few dB (the tables are peak-normalised, so the saw and square body level
  differs a little between zones), and no inharmonic tone folds down as the pitch
  rises (compare a spectrum of the top two octaves; the top zones are nearly pure
  sines by design). Then Clear all sounds: **Pass:** the Tracks fall silent and
  Sample -> Samples still lists the 34 `rom:` samples, unowned, each of which Unload
  removes; Bank import or a Project load of Init-sound files brings them back with no
  card file for them. On Sample Edit open a `rom:` sample. **Pass:** Save is dimmed with
  "ROM waveform is read-only", Save As writes a WAV to the card, and Audition says it
  cannot open the file (known limitation). Record the Sample Manager's rate column (it
  reads 56.3 kHz), the boot-time ROM line in the Daisy log (5.1 ms measured) and the
  DWT cost of a note from the top zone against one from the bottom zone. HIL:
  `tests/hil/test_rom_waveforms.py` passes on the bench (2026-10-10); the listening
  and panel parts above are open.

- [ ] **050o — Home to playable card sample:** design:
  [Samples workflow](ui-architecture.md#samples-tab).
  Start with matching develop images, the bench WAVs, one empty Track and
  one occupied Track. From Home choose **Load sample**, open a folder, select
  a WAV and press **Load & Play** (repeat with encoder Select). **Pass:** an
  empty Track reaches Play -> Perform -> Keys without a Voice/Map/Preset
  editor; touch keys and external MIDI produce the selected sample at C4 with
  transposition. An occupied Track names the replacement and offers
  **Replace Tn** / **Cancel**. Cancel changes nothing; confirmation preserves
  the prior sound in the Pool and changes only the selected Track. The
  **LOAD & PLAY** card reads `Track n - <sound>` for the current Track; tapping
  it, or the header's Track chip, opens the Track picker: Cancel keeps the
  Track, picking an empty Track makes Load & Play land there, and the card and
  chip follow. Repeat the picker from Memory's **PLAY ON KEYS** card. Repeat
  **Load** to verify memory-only import still leaves all Tracks and routing
  unchanged. During load, change Track, disconnect/restart the peer, remove
  the card and exhaust the Voice/Preset Pool; no stale result may bind another
  Track or open a falsely ready keyboard. Listen for stuck notes/clicks and
  repeat under a playing Pattern. Record images, screenshots, panel/listening
  results and callback/underrun evidence. Physical input, listening, failure
  recovery and loaded timing remain open until exercised.

**2026-10-12 selected two-board evidence — partial:** develop `771d6bfb` plus
the Load & Play change passed 20 focused host cases and all 807 ESP32 host
tests. The two-board `test_load_to_track.py` and `test_play_notes.py` selection
passed **9 tests, 2 skipped in 91.04 s**. The pagination race window was missed;
the invalid-WAV case lacked its optional fixture. Both new shortcut tests
passed, including occupied-Track Cancel/Replace and unchanged other Tracks
and MIDI routing. Existing checks covered sixteen memory-only imports,
resident reuse, Pads/Keys sustain, latch and exit note release. A subsequent
Home/card/Keys screenshot walkthrough touched C4 after Load & Play:
`voices=1`, then `voices=0` after release, with `underruns=0 dropped=0`;
this is state evidence, not a listening or latency measurement. Screenshots
revealed an unsupported loaded-marker glyph, subsequently replaced by the
plain `[loaded]` label. Evidence: `logs/develop-load-play-20261012/` and
`logs/develop-load-play-20261012.xml`. Initial tested ESP32 binary SHA-256:
`681efdb284870783c03505002efe0c75f08e2bfe6f47f47a569292ccf28688cf`;
normal Daisy hash is recorded in the storage isolation entry above. The full
phase gate and the unrun parts of 050o remain open.

The final UI image with the readable marker passed both new HIL cases again
(**2 passed, 7 deselected in 11.62 s**) and all 807 ESP32 host tests. Final
ESP32 binary SHA-256:
`4c8c13a99e99a7f7cc937a1708d385be70eb31a0deb6417c3bf9ba37e85aa6c3`.
Evidence: `logs/develop-load-play-final-20261012.xml`, `card-final.png` and
the final build/flash logs in the same evidence directory. Daisy remains on
the restored normal image, with `SDIO INFO` confirming diagnostic mode 0.

- [ ] **050p — Softkey action labels:** design:
  [softkey contract](ui-architecture.md#input-and-softkeys).
  Use matching current images, a backed-up card, resident samples, keyboard
  and kit Voices, and a stopped Pattern/Song. In Sample -> Samples verify
  that Card view offers **Memory**, Memory view offers **Card**, the header
  names the current source, and both normal and Shift SOFT1 reach the named
  view. Repeat by touch and panel SOFT keys for Play Pads/Keys, Arp On/Off,
  Latch On/Off, Mixer Track halves, Voice map type (including its confirmation),
  and multi-sample Spread keys/Keep ranges. Cycle Voices/Presets/Banks pages
  and sequencer step windows through wraparound: each key names the next page
  or window. Check clock source, Notes input/quantize, Song loop, Track Program
  Change, USB role draft and CV Start/Stop test. On a Sample Save As draft,
  cycle range/gain/fades/reverse and compare the current header options with
  the next action labels; inspect Include/Exclude WAVs on Voice/Bank save and
  All/Named Voices on Bank import. **Pass:** every enabled key performs its
  labelled action, labels refresh after state changes and re-entry, disabled
  reasons remain accurate, current settings remain readable separately, and
  no notes are stranded by surface/latch changes. Cancel save drafts and CV
  test afterward. Record image identities and screenshots. **Unrun:** physical
  legibility, panel input and listening remain open; host/build checks alone
  do not close this check or any Phase 2 gate.
  **2026-10-19 host verification:** 144 focused UI cases, the full frontend
  test suite and the ESP32 device build passed in the devcontainer. No images
  were flashed; physical acceptance is still unrun.

## HV-051 — Isolated raw DSP and subsystem add-back

**Status:** Open. The host tests exercise the fixed voice lifetime, audible
output, ongoing modulation, block-size equivalence and statistics. Hardware
screens below cover bounded raw/component workloads; the remaining physical,
full-handler/full-streaming and long-soak checks stay open.
**Roadmap/design:** [Phase 2 capacity checkpoint](roadmap.md#2c--callback-capacity-checkpoint),
[raw DSP build and measurement contract](performance_monitoring.md#isolated-raw-dsp-benchmark),
[voice architecture](architecture.md#52-voice-architecture-target--partially-implemented).
**Setup:** Daisy Seed, current bootloader, ST-Link/SWD, devcontainer, normal
QSPI image retained for restoration, codec outputs connected to an independent
recorder or SAI analyzer. Use the normal 480 MHz / 48 kHz / 48-frame QSPI
configuration first. UART may remain physically connected; raw firmware never
initializes it. Document capture gain, channels, clock drift and detection
sensitivity. Avoid debugging/halting the target before counters freeze.

- [ ] **051a — Progressive isolation:** run A, B, C, D and E for at least 60
  audio seconds each, detail OFF, with the same optimization, placement, notes
  and output level. Save each ELF/bin/hash, JSON histogram and physical audio.
  Repeat D/E for both production SVF and ladder. **Pass for a short screen:**
  eight continuously held voices, non-silent finite output, zero callback and
  DMA-service deadline overruns, no DMA transfer errors, and no discontinuities
  within the validated physical capture sensitivity. Retain the worst observed
  callback and service-with-accounting percentages; apply the existing <70%
  headroom policy when deciding continuation. A low mean alone does not pass.
- [ ] **051b — Stage attribution:** repeat the same D/E workload with detail
  ON. Compare oscillator, envelope/matrix, filter/tuning, mix, output-conversion
  and total costs. **Pass:** stages belong to identified images and the peak
  stage record is correlated with one callback; detail overhead is reported
  separately. Never use detail ON as normal-image capacity evidence.
- [ ] **051c — Production block soak:** run E at **48 samples per channel,
  48 kHz, 1,000 callbacks per second** for one hour with independent output
  monitoring. The user confirmed this production target on 2026-10-17; the
  extra 16/32-frame screens below are diagnostic history, not acceptance work.
  **Pass:** stable notes/modulation, zero
  overruns/observed output discontinuities and no DMA errors. These isolated
  results do not replace the integrated HV-019 soak.
- [ ] **051d — Independent subsystem add-back:** after the short raw screen,
  measure sequencer, control scheduling, UART RX, UART RX/TX, telemetry and
  SD/sample streaming individually, removing each before the next. If no
  obvious culprit appears, accumulate those components in that order. The
  user authorized short screens of a few minutes per component on 2026-10-17;
  the one-hour soak remains a separate acceptance gate. Reuse the exact
  fixed DSP fixture, sample storage, filter settings and measurement boundaries.
  Scheduler/events and protocol packets must be processed without mutating
  the held voices; mixing another stream must be explicitly labeled. Record
  maximum cycles, P99, overruns, IRQ/queue counters and independent output at
  each stage, then reproduce the first failing transition. **Pass:** isolate
  the added subsystem's cost without changing the sounding DSP workload.
  Identify necessary dependencies (for example, UART TX for telemetry) and
  prove each component is active with counts. Hold the control cadence and
  48-frame block constant for attribution; neither 1 kHz nor 48 frames is a
  hardware-imposed control rate. **Partial:** the short independent and
  cumulative component screens below passed; full production handler and
  WAV decode/refill coverage remains open.
- [ ] **051e — Control hammer and restoration:** at the appropriate add-back
  stage, feed maximum sustainable valid no-op/control-read packets and scheduler
  ticks without changing parameters or note allocation. Report received/drop
  counts so "maximum rate" is measured. Compare the identical silent-control
  baseline. Restore the pre-test normal QSPI image and verify boot, link and
  audio operation. **Pass:** clean control-plane attribution plus a functioning
  normal image; preserve unresolved synchronization, DMA and capacity findings.
  **Partial:** matched-image quiet/1k/8k screens and normal-image restoration
  passed below. True wire saturation and full production-handler loading remain
  unrun; higher console-fed rates overflowed at the frontend.
- [x] **051f — Block/control-rate comparison:** run the combined mask-63
  E/SVF workload for ten audio minutes each at 64 frames / 750 Hz and
  48 frames / 1,000 Hz. Use production `-O2`, detail OFF, output probe ON,
  identical UART offered rate and SD/telemetry activity. Record both average
  and peak callback/DMA-service cycles and budget percentages, actual control
  ticks, envelope retriggers, all queue/peripheral errors and independent
  output continuity. Preserve four envelope retriggers per second, allowing
  quantization to the next control boundary. **Pass for this comparison:**
  expected frame/tick counts, zero measured deadline/transfer errors and no
  detected physical discontinuities within the existing probe sensitivity.
  This changes block size and control cadence together; it is not a cache-only
  experiment or production acceptance. Full recording/control-path migration
  and one-hour integrated soak remain separate gates.

The counter `dma_underruns` is unavailable in this harness: zero HAL DMA errors
does not exclude circular-DMA stale-buffer replay. Keep physical capture checks
open until actually run. Preserve the historical 85.3713%/86.5040% capacity
findings and all Phase 2 release gates regardless of isolated results.

### 2026-10-17 — Raw DSP timing screen (partial)

Measured on the connected STM32H750 at **480 MHz, 48 kHz, QSPI, `-O2`**,
from `1d2219d53518` plus this diagnostic change. Each row below is a fresh
boot with 60 seconds of rendered audio, 60,000 callbacks and detail OFF.
Counters include the cold callbacks and freeze before the first debugger halt.
These are diagnostic working-tree results, not a production capacity gate.

| Case / filter | Callback average cycles | P99 upper cycles | Callback maximum cycles (%) | DMA-service maximum cycles (%) | Service + accounting maximum % | Binary SHA-256 prefix |
|---|---:|---:|---:|---:|---:|---|
| A / bypass | 43,825.4 | 44,544 | 50,823 (10.5881%) | 56,382 (11.7462%) | 11.7658% | `ee1e7702d00b` |
| B / bypass | 86,046.7 | 94,208 | 101,839 (21.2165%) | 107,394 (22.3738%) | 22.3933% | `8562610cf315` |
| C / bypass | 102,359.0 | 112,128 | 121,487 (25.3098%) | 127,042 (26.4671%) | 26.4867% | `9bf64ffcd3c9` |
| D / SVF | 143,959.9 | 153,600 | 162,231 (33.7981%) | 167,786 (34.9554%) | 34.9750% | `4b227018785b` |
| E / SVF | 144,146.8 | 153,600 | 162,371 (33.8273%) | 167,926 (34.9846%) | 35.0042% | `11651da10bd5` |
| D / ladder | 154,401.6 | 163,840 | 172,555 (35.9490%) | 178,112 (37.1067%) | 37.1262% | `9a537edbeec4` |
| E / ladder | 153,600.3 | 163,328 | 172,790 (35.9979%) | 177,750 (37.0312%) | 37.0508% | `9542aba1a822` |

All seven rows recorded **zero callback/DMA-service deadline overruns, zero
HAL DMA transfer errors and zero SAI error callbacks**. P99 is a conservative
512-cycle histogram bound. DMA underruns remain **unavailable**; the wider
service measurement still excludes IRQ entry latency and the final ISR return.
The short screen supports ample execution-time headroom for this resident
eight-mono-voice, sixteen-source fixture. It does not attribute the historical
integrated 85.3713%/86.5040% results to a particular subsystem.

Local evidence is under `logs/raw-dsp-bench-20261016/` (directory created during
implementation on October 16): per-case `*-timing.json`, `*-run.json`, flash/SWD
logs and archived `images/<case>/wavex-daisy.{elf,bin}`. JSON records contain the
full ELF/binary hashes, both histograms, averages/P99/maxima and error counters.
The original 8,126,464-byte QSPI application-area backup has SHA-256
`4ebcb5c1b62e67d5dca52a50233b5aa6107ef99ce8d378a8fc12088d612b08ef`;
its first 572,728 bytes matched the pre-test normal binary retained separately
as `restore.bin`. Internal-flash bootloader and option bytes were not changed.

The SSL 2+ Mk II captured physical inputs 1/2 at 48 kHz, S32_LE; USB loopback
channels 3/4 were discarded. B–E and both ladder cases each produced exactly
2,880,000 stereo frames, no ALSA capture errors and no clipped samples. A's
initial 10-second capture resolved all eight expected note frequencies above
nearby off-pitch measurements. C and later captures start two seconds after
DFU returns to exclude codec startup transients. A later full 60-second A
repeat also completed cleanly. Physical channel mapping was established by the
probe: Daisy left reaches SSL input 2; Daisy right reaches input 1.

Separate A, E/SVF and E/ladder output-probe images rendered the same full DSP
workload before replacing the left channel with the existing continuity signal.
Each captured 60 seconds and analyzed 59.8 seconds after edge exclusions:

| Probe image | Minimum 2 ms correlation | Relative clock drift ppm | Suspect events | Binary SHA-256 prefix |
|---|---:|---:|---:|---|
| A | 0.845993 | 233.1510 | 0 | `3be388902a13` |
| E / SVF | 0.842297 | 232.9944 | 0 | `b69db5fe58a4` |
| E / ladder | 0.843133 | 232.9848 | 0 | `fe191eaf0a52` |

The threshold was 0.82 with 119,597 overlapping windows per capture. Positive
controls injected a repeated, silent or deleted 48-frame block into a clean
physical A-probe capture; all three were detected. Five synthetic analyzer
controls also passed. This establishes sensitivity to those full-block events,
**not every possible glitch**: an existing eight-frame stale-prefix control is
known to escape detection. Listening, calibration, one-hour soak and integrated
capacity acceptance remain open. These probe images have their own timing
cost and are not substituted for the musical-output timing rows.

A final non-probe E/SVF repeat of the current report-v2 image (`71792d78d503`)
recorded 60,000 callbacks, average 143,985.9 cycles, P99 upper 153,600, callback
maximum 162,555 (33.8656%) and DMA-service maximum 168,116 (35.0242%), with zero
deadline overruns or hardware error callbacks. The rebuilt normal image is
byte-identical to `restore.bin` (SHA-256
`bf98fc5fa6d04eb5ee067a62eb01ebcf9de02a4bf68247b5b36fa10974f42550`).
The normal image was retained unchanged for the user-authorized add-back
tests and restored afterward; verification is recorded below.

Host validation: all **1,197 Daisy tests** passed, including five raw-fixture
tests; those five also passed ASan/UBSan. Report/placement Python tests passed
(3 + 7). Normal Stage A and Stage B builds, the benchmark variants and required
pre-commit checks passed. No production DSP algorithm or protocol was changed.

**Supplementary shorter-block history (not the production target):** E also
completed 60 audio seconds at each shorter block
size with both filters, detail OFF. The control clock remained 1 kHz. All four
rows had zero callback/service overruns, DMA transfer errors and SAI callbacks;
each physical capture contained 2,880,000 frames without ALSA errors or clipping.
These extra stress checks preceded the user's clarification to focus all
remaining testing and conclusions on 48 samples / 1,000 callbacks per second.

| Filter / frames | Callbacks | Budget cycles | Callback average / P99 upper / maximum cycles | Callback maximum % | DMA-service maximum cycles (%) | Service + accounting maximum % | Binary SHA-256 prefix |
|---|---:|---:|---|---:|---:|---:|---|
| SVF / 32 | 90,000 | 320,000 | 98,537.2 / 111,616 / 116,755 | 36.4859% | 120,806 (37.7519%) | 37.7813% | `57d663ef4dcc` |
| SVF / 16 | 180,000 | 160,000 | 50,477.6 / 64,512 / 70,991 | 44.3694% | 73,538 (45.9613%) | 46.0200% | `4d8b6e0c2157` |
| Ladder / 32 | 90,000 | 320,000 | 104,787.7 / 118,272 / 123,248 | 38.5150% | 126,828 (39.6338%) | 39.6631% | `64eac1de7611` |
| Ladder / 16 | 180,000 | 160,000 | 53,571.6 / 67,584 / 73,383 | 45.8644% | 75,932 (47.4575%) | 47.5163% | `663712dcb285` |

**Stage attribution:** separate E/48 detail-ON runs each completed 60,000
callbacks with zero overruns or hardware error callbacks. SVF binary
`8fe11253d349` peaked at 176,097 callback cycles / 181,735 service cycles;
ladder `719de201331b` peaked at 185,889 / 191,527. Instrumentation increased
callback time; use the detail-OFF rows above for execution-time comparisons.

| Stage | SVF average cycles | SVF cycles at peak service | Ladder average cycles | Ladder cycles at peak service |
|---|---:|---:|---:|---:|
| Oscillator reading/advance | 78,207.0 | 85,924 | 78,228.9 | 86,110 |
| Modulation/envelopes/pitch | 17,691.6 | 24,727 | 17,691.5 | 24,727 |
| Filters/tuning | 41,662.5 | 41,832 | 50,848.3 | 51,437 |
| Mixing | 2,551.2 | 3,376 | 2,552.2 | 3,376 |
| Output gain | 460.5 | 1,232 | 461.0 | 1,232 |

Output conversion/driver return averaged 2,594.7 cycles and peaked at 2,626
for both detail images. Stage columns are correlated to their own image's
peak service callback; they omit uninstrumented work and timer overhead and
must not be summed into a normal-image capacity percentage. D detail runs and
the one-hour soak have not been performed.


### 2026-10-17 — Independent add-back screens

The user requested independent components first, then cumulative combinations
only if no obvious cause appears. Each image uses E/SVF, 48 frames, `-O2`,
120 audio seconds and the same output probe. Only the named components run;
[the mask table](performance_monitoring.md#isolated-raw-dsp-benchmark) defines
which production paths and bench boundaries each row covers. Images, full
histograms, activity counters and physical captures are retained under
`logs/raw-dsp-bench-20261016/` with `add*` names. These are short attribution
screens, not production capacity or one-hour-soak acceptance.

| Added component / mask | Callback average cycles | P99 upper cycles | Callback max cycles (%) | DMA-service max cycles (%) | Binary SHA-256 prefix |
|---|---:|---:|---:|---:|---|
| None / 0 | 144,423.4 | 154,112 | 165,807 (34.5431%) | 170,918 (35.6079%) | `9bf36a965782` |
| Sequencer / 1 | 150,337.3 | 164,352 | 176,721 (36.8169%) | 181,776 (37.8700%) | `392e3192d35c` |
| Control handoff / 2 | 151,187.7 | 161,792 | 173,401 (36.1252%) | 178,983 (37.2881%) | `359026b430f1` |
| UART RX / 4 | 147,560.9 | 158,208 | 168,441 (35.0919%) | 174,634 (36.3821%) | `682b5eef72bd` |
| UART TX / 8 | 146,228.3 | 156,160 | 165,161 (34.4085%) | 170,901 (35.6044%) | `efd089bf1990` |
| UART RX/TX / 12 | 147,371.7 | 157,696 | 167,530 (34.9021%) | 172,475 (35.9323%) | `48f9498de7d6` |
| Telemetry + TX / 24 | 148,610.6 | 158,720 | 171,735 (35.7781%) | 177,766 (37.0346%) | `1e92bd2ecf50` |
| SD reads / 32 | 148,781.0 | 161,792 | 171,606 (35.7512%) | 176,547 (36.7806%) | `9c64f190e902` |

All eight completed rows have 120,000 callbacks, zero callback/service overruns,
DMA transfer errors and SAI errors. Each physical probe capture analyzed 119.8
seconds with zero suspect events at the established full-block sensitivity.
Minimum correlations, in table order: 0.837310, 0.837701, 0.842971, 0.840904,
0.839354, 0.844041, 0.842685 and 0.839569. DMA underruns remain unavailable.
Small peak differences also include image-layout and run-to-run effects; they
are not isolated arithmetic costs or proof of the complete production gate.

Observed activity:

- Sequencer: 120,000 ticks and 46,080 generated events; control-only: 119,965
  commands published/consumed, no queue drops.
- RX: 115,745 received frames; RX/TX: 115,787 received and 11,996 transmitted.
  Sender runs requested 1,000 packets/s for 116 seconds and forwarded 116,000
  packets including the final neutral message. All host commands were acknowledged.
  Sender and frozen receiver windows do not share exact boundaries; their totals
  are not a packet-loss calculation. Receiver overflow, CRC, synchronization,
  sequence-drop, hardware-error and restart counters were zero in both cases.
- TX-only: 11,996 transmissions; telemetry: 120,000 metered blocks and 11,996
  transmissions. Both had zero receive activity/restarts, TX rejection or errors.
- SD: 59,982 read-only 4 KiB transfers, 245,686,272 bytes (about 2.05 MB/s),
  zero errors. The longest foreground disk-read interval was 653,771 cycles;
  it includes audio preemption and is not callback time. No user files changed.

The first RX attempt (`add4`) had competing host console readers and is not
used as loaded-UART evidence. The first TX-only image (`add8`) unexpectedly
started RX through the full link pump; it is excluded from the comparison.
The corrected `add8-rxoff` and telemetry images use the existing TX-only pump.
The post-link guard now rejects receive/parser linkage when RX is disabled,
including the archived defective image. One TX-repeat DFU erase failure was
retried successfully before its capture began. No bootloader/option bytes changed.
No independent row exposed a large penalty, so cumulative screens follow.

Read-only DSP inspection confirmed hard-float flags and hardware conversion,
multiply/divide and fused multiply-add instructions in normal and raw images.
Ordinary resident samples convert PCM16 to float for interpolation and then
stay float through filters and mixing. The current filters have no oversampling;
their tuning already uses a polynomial below 12 kHz, with `tanf` above that.
E stays below 10 kHz. The existing q31 modulation lookup table is retained.
A ladder soft-clip LUT, endpoint normalization ordering and the optional DOC32
conversion detour are candidates for separate numerical/listening and DWT A/B
experiments, **not measured improvements**. Prior rejected reader/float-table
trials remain in [the performance log](callback-performance-log.md).

Post-freeze SWD snapshots of the independent UART images read FPSCR `0x80000010`
and FPDSCR `0x00000000`: flush-to-zero bit 24 is clear in those sampled
registers. The RX/TX snapshot had ICSR `0x0041b000` (VECTACTIVE zero,
Thread mode); it does not directly sample an active audio exception. A later
`cum15` halt inside `EvaluateModMatrix` had VECTACTIVE 28, FPSCR `0x20000010`
and FPDSCR zero, also showing FZ clear in that active audio exception. No
explicit setup was found in the active application/library path;
QSPI startup inherits bootloader state. This is not a measurement of denormal
cost. Test silent input/decay separately before changing FPU mode or adding
per-sample cleanup.

A later 64-frame production experiment must also address the recording path's
48-frame fixed buffers/guard. Both 48- and 64-frame stereo float blocks occupy
whole 32-byte cache lines; a power-of-two block alone is not a cache advantage.
The 1 kHz control cadence is a design choice, held constant here for attribution.


### 2026-10-17 — Cumulative add-back screens

| Cumulative components / mask | Callback average cycles | P99 upper cycles | Callback max cycles (%) | DMA-service max cycles (%) | Binary SHA-256 prefix |
|---|---:|---:|---:|---:|---|
| Sequencer + controls / 3 | 156,382.6 | 171,008 | 185,041 (38.5502%) | 190,627 (39.7140%) | `b2307831c10a` |
| + UART RX / 7 | 159,309.7 | 174,080 | 189,169 (39.4102%) | 194,905 (40.6052%) | `c80c255f8651` |
| + UART TX / 15 | 160,597.4 | 175,616 | 189,213 (39.4194%) | 194,439 (40.5081%) | `43e1145309b4` |
| + telemetry / 31 | 163,092.3 | 178,176 | 199,275 (41.5156%) | 205,922 (42.9004%) | `756ba8b3aca2` |
| + SD / 63 | 165,382.1 | 181,760 | 201,376 (41.9533%) | 206,789 (43.0810%) | `7241a9ccfc34` |

Each row completed 120,000 callbacks and 46,080 sequencer events. Command
publication/consumption was 119,965 per row, except 119,964 with SD; no commands
dropped. RX counts were 115,754 / 115,753 / 115,760 / 115,785 for masks
7 / 15 / 31 / 63, with no receiver errors, overflows, sequence drops or restarts.
TX-enabled rows each completed 11,996 transmissions without rejection/errors;
telemetry-enabled rows each metered all 120,000 blocks. The combined SD row
read 245,686,272 bytes in 59,982 transfers without errors; its longest foreground
read interval was 677,953 cycles including preemption.

All rows recorded zero callback/service overruns, DMA transfer errors and SAI
errors. The final service peak was 206,789 cycles (43.0810%); its callback
peak was 201,376 cycles (41.9533%). These bounded component combinations did
not reproduce the historical integrated deadline breaches. Full production
message handlers, note admission, live edits and WAV decoding/ring refill remain
outside this harness and retain their existing gates.

All five physical captures analyzed 119.8 seconds with zero suspect events.
Minimum correlations in table order: 0.845498, 0.845218, 0.842826, 0.837085, 0.843918.


### 2026-10-17 — Same-image control hammer and restoration

The no-injected-traffic baseline (`quiet7`) uses the exact mask-7 binary from
the cumulative 1,000-packet/s row (`c80c255f8651`), with sequencer and control
handoffs active. It recorded 120,000 callbacks, 46,080 events and 119,965
commands; service maximum 194,512 cycles (40.5233%), zero overruns/errors,
zero valid received frames and no detected physical probe faults (minimum
correlation 0.837648). Its byte counter read 2,048 despite zero valid frames;
use validated frame counts, not this raw byte count, to establish injected load.

Four-second sender probes used the existing frontend `MIDIPRESSURE` debug
command. The benchmark discards its dispatch before any sounding state changes.
Console acknowledgements and the frontend's actual TX counter are different
boundaries; acknowledgement alone does not prove UART admission.

| Requested packets/s | Host commands | Console OK replies | Frontend TX delta, including final neutral packet | Frontend queue overflows |
|---:|---:|---:|---:|---:|
| 8,000 | 31,996 | 31,996 | 31,997 | 0 |
| 10,000 | 39,999 | 39,868 | 38,784 | 1,087 |
| 12,000 | 47,999 | 46,163 | 42,557 | 3,627 |
| 16,000 | 63,997 | 46,420 | 42,610 | 3,920 |
| 32,000 | 86,471 | 43,617 | 42,076 | 2,117 |

These are sender-rate probes after the previous timing capture froze, not audio
acceptance runs. The 32k request was also host-throughput limited. 8k was the
highest clean short probe; neither it nor the higher requests establish physical
wire saturation or the maximum sustainable production control rate.

The sustained 8k run (`hammer7-8000`) used the same exact binary as `quiet7`
and `cum7`; notes, modulation, scheduler workload and control handoffs stayed
fixed. All 927,993 host commands were acknowledged; frontend TX advanced
927,994 including the final neutral packet in 116.0002 seconds, with no
queue overflow or other link-error deltas. The frozen Daisy window counted
926,222 valid frames, with zero overflow, CRC, synchronization, sequence-drop,
hardware-error or restart counters. As above, sender/receiver windows differ.

| Same-image injected load | Callback average cycles | P99 upper cycles | Callback max cycles (%) | DMA-service max cycles (%) |
|---|---:|---:|---:|---:|
| None | 158,054.1 | 172,544 | 188,933 (39.3610%) | 194,512 (40.5233%) |
| 1,000 packets/s | 159,309.7 | 174,080 | 189,169 (39.4102%) | 194,905 (40.6052%) |
| 8,000 packets/s | 162,386.8 | 177,664 | 196,637 (40.9660%) | 202,720 (42.2333%) |

The sustained hammer had 120,000 callbacks, 46,080 events and 119,965 control
commands, with zero callback/service overruns, command drops, DMA transfer
errors or SAI callbacks. This is a measured console-fed load, not a claim of
UART wire saturation. Higher offered rates exposed a frontend admission limit
in the short probes; they do not by themselves identify an audio failure.

The sustained hammer physical capture analyzed 119.8 seconds with zero suspect
events (minimum correlation 0.838892). Across the 15 valid two-minute
independent/cumulative/hammer captures, 1,800,000 callbacks completed with no
measured deadline, DMA-transfer or SAI errors and no detected full-block faults.
The existing partial-block detection limitation and event-to-IRQ-entry blind
spot still apply; this does not close production capacity or soak acceptance.

**Restoration completed 2026-10-17:** the original 572,728-byte normal application
was restored at the application QSPI address. A direct SWD dump matched
`restore.bin` byte-for-byte, SHA-256
`bf98fc5fa6d04eb5ee067a62eb01ebcf9de02a4bf68247b5b36fa10974f42550`.
DFU upload was rejected as verification because every complete 4 KiB chunk
was identical; the successful verification uses memory-mapped QSPI over SWD.
The image was rebooted after the verification halt. Both board consoles,
UART Voice Pool readback (four sounds), Track 0 `Init_Saw`, a C4 note and
release passed. The five-second SSL capture contained 240,000 stereo frames
without capture errors or clipping and non-silent output. Final Daisy voice
count was zero; frontend returned to Play/Perform. No user files, bootloader
or option bytes were changed. Full results are in `restoration.json` and the
`restore-*` logs alongside the benchmark evidence. The rebuilt production
binary still matches the original backup; no production DSP behavior changed.

Validation for this add-back change: devcontainer build/host checks and the
seven placement-test methods passed; the corrected TX-only images pass the
placement guard and the archived defective image is rejected. Normal firmware
restoration is complete. HV-051 remains partial for the stated unrun physical,
full-handler/full-streaming, true wire-saturation and long-soak coverage; the
Phase 2 capacity gate and historical deadline breaches remain open.


### 2026-10-17 — 64-frame / 750 Hz combined comparison

The user requested 64 **audio frames per channel**, nominal 48 kHz and
750 Hz control, with a five-to-ten-minute combined screen. These are not
64-byte buffers: stereo float storage is 512 bytes per block. Both this size
and the 48-frame / 384-byte reference occupy complete 32-byte cache lines.

Setup: the same mask-63 E/SVF fixed eight-voice/two-source workload, QSPI `-O2`,
detail OFF and physical output probe ON. Sequencer scheduling and modulation
run once per callback; both receive the actual frame count. The foreground
control publisher targets the selected rate with fractional millisecond credit,
while synth modulation remains audio-clocked. Envelope retriggers retain a
250-ms average period (188/187 control ticks at 750 Hz). UART injection stays
at 1,000 packets/s; telemetry/TX stays at 100 Hz and 4 KiB SD reads are attempted
every 2 ms. Full handlers, note admission and WAV decode/refill remain excluded
as in the earlier add-back screens. This is a combined block/control-rate
experiment, not a cache-only attribution or full application test.

Each timing window is 600 audio seconds from startup, with no debugger halt
before freeze. Physical captures are 600 seconds, begun two seconds after
DFU returned; UART injection lasts 596 seconds. Sender/receiver/audio windows
are not coincident, so their count differences do not establish packet loss.
The source includes normal frontend traffic in addition to injected packets.
Evidence, exact ELF/bin/CMakeCache files and harness transcripts are under
`logs/raw-dsp-bench-20261017-block64/` (local, ignored).

The 64/750 image is
`74a8c276e579b4a3d2a570cec3446b1049bb78e7e5242caefd72232dbd4d3de8`;
its 640,000-cycle budget is 1.333 ms. It recorded 450,000 callbacks/control
and sequencer ticks, 230,400 scheduler events, 2,399 envelope retriggers
(excluding initial gates and the next boundary at 600 seconds), and 450,000
metered blocks. Control publication/consumption was 449,865 with zero drops.
The frozen report counted 600,483 valid RX frames (7,298,734 bytes), 59,982
completed TX packets and 299,910 SD reads / 1,228,431,360 bytes. RX/TX errors,
CRC/sync/sequence drops, RX restarts/overflows, TX rejections, SD errors,
callback shape errors, deadline overruns, DMA transfer and SAI errors were zero.
Maximum foreground SD-read interval was 638,376 cycles including audio
preemption; this interval is not an audio deadline measurement.

The 64/750 source acknowledged all 595,999 injected commands in 596.0002 s.
Frontend TX advanced 600,660 including ordinary traffic and final neutral
pressure; no queue overflow or link-error deltas occurred. One frontend
sequence resynchronization was counted; the Daisy receiver recorded none
of its error/drop/restart counters. Do not equate resynchronization with
an observed audio fault.

The 64/750 physical capture contains 28,800,000 stereo frames, no ALSA errors
or clipping, and 599.8 analyzed seconds / 1,199,597 overlapping windows.
It has zero suspect events/coarse phase failures, minimum correlation 0.832677,
clock drift 232.355 ppm relative to the recorder, and maximum fitted coarse
phase error 0.908 frames. The unchanged four-second excerpt passes; injected
64-frame repeat, silence and deletion controls are all detected. The existing
short-prefix blind spot remains: this is not a measurement of zero possible
DMA underruns, and the DWT interval still excludes event-to-IRQ entry latency.


The matched 48/1000 reference is
`2a138f20b2767204abe41c64b9d6073af596cb3240225a089444126de2112bd8`.
It recorded 600,000 callbacks/control/sequencer ticks and metered blocks,
230,400 events and 2,399 envelope retriggers. Published/consumed controls were
599,821 with no drops. It counted 600,444 valid RX frames (7,298,254 bytes),
59,982 completed TX packets and the same 299,910 SD reads / 1,228,431,360 bytes.
All callback/service overruns, shape errors, peripheral errors and queue/drop/
restart counters listed for the 64-frame run were also zero. Maximum foreground
SD-read interval was 687,074 cycles including audio preemption. All 595,998
injected commands were acknowledged in 596.0000 s; frontend TX advanced 600,661,
with one resynchronization and zero link-error/queue-overflow deltas.

| Metric, cycles (% of each block's budget) | 48 frames / 1,000 Hz, 600 s | 64 frames / 750 Hz, 600 s |
|---|---:|---:|
| Callback average | 167,384.8 (34.8718%) | 211,366.4 (33.0260%) |
| Callback P99 upper bound | 183,808 (38.2933%) | 230,400 (36.0000%) |
| Callback maximum | 202,279 (42.1415%) | 252,691 (39.4830%) |
| DMA-service average | 172,795.7 (35.9991%) | 218,041.8 (34.0690%) |
| DMA-service P99 upper bound | 189,440 (39.4667%) | 237,056 (37.0400%) |
| DMA-service maximum | 207,979 (43.3290%) | 259,162 (40.4941%) |
| Service including measured accounting maximum | 208,070 (43.3479%) | 259,253 (40.5083%) |
| Callback/service deadline overruns | 0 / 0 | 0 / 0 |

The combined 64/750 configuration reduced average DMA-service utilization by
**1.9301 percentage points (5.3615% relative)** and observed maximum utilization
by **2.8349 points (6.5427% relative)**. Absolute service time per larger block
increased: maximum 433.290 us versus 539.921 us, against respective deadlines
of 1,000 us and 1,333.333 us. The block period increases by 0.333 ms; physical
end-to-end latency was not measured here. These are one matched pair of runs,
not a distribution of repeated maxima or proof of a cache-specific benefit.

For comparison, the earlier two-minute mask-63 image `7241a9ccfc34` averaged
35.6166% and peaked at 43.0810% for DMA service. The new ten-minute reference
includes the benchmark cadence/report changes; both new binaries reproduce
byte-for-byte after formatting. The normal production binary still matches
its pre-test backup. Full application buffers/timebase, control feel, note
admission, streaming decode/refill and integrated one-hour capacity remain open.


The matched 48/1000 physical capture also contains 28,800,000 stereo frames
with no ALSA errors or clipping. Its 599.8-second analysis covers 1,199,597
windows with zero suspect events/coarse failures, minimum correlation 0.836912,
clock drift 232.204 ppm and maximum fitted coarse phase error 0.749 frames.
Together the pair completed 1,050,000 callbacks and 20 captured minutes with
zero measured deadline/transfer faults and no detected full-block output faults.
**HV-051f passes this bounded comparison**; HV-051 overall and the Phase 2
production capacity/one-hour soak gates remain open.

Software validation: both QSPI benchmark builds and post-link placement checks
passed, seven raw-DSP host tests and the same seven ASan/UBSan tests passed,
and the report tests plus the full devcontainer formatting/build/Daisy-test
hooks passed. A mismatched 64-frame / 1,000-Hz add-back configuration is rejected
at configuration time. The production image is unchanged; this change adds
benchmark configuration/reporting only.


After the comparison, the original normal application was restored and its
572,728-byte memory-mapped SWD readback matched both the immediate pre-test
readback and saved binary, SHA-256
`bf98fc5fa6d04eb5ee067a62eb01ebcf9de02a4bf68247b5b36fa10974f42550`.
Both consoles, UART Voice Pool readback, Track 0 `Init_Saw`, C4 note/release and
a five-second physical audio capture passed. The capture has 240,000 stereo
frames, no capture errors/clipping and non-silent output. Final Daisy state
has zero active voices and frontend Play/Perform is restored; recording and
sequencer remain stopped. `restoration.json` and the `restore-*` logs preserve
the checks. No user files, internal-flash bootloader or option bytes changed.

## HV-052 — Playable resident Voice preview

**Status:** resident implementation complete; host and selected two-board checks passed; full physical acceptance open.
**Design:** [Voice preview](features/voice-model.md#playable-resident-voice-preview-2026-10-18),
[roadmap Phase 2.5](roadmap.md#phase-25--sampler-instrument-layer).

**Setup:** paired current images, normal 48-frame audio / 1 kHz control,
resident melodic and drum Voices, a layered Preset with unsaved ref and Voice
edits, a second Track sounding, MIDI keyboard, physical softkeys/pads and a
recorded stereo output. Record both image hashes with each result.

1. Open Preset Edit → Add Voice or Change Voice. Scroll candidates; play touch
   keys, physical pads and MIDI, including overlapping/repeated pitches and
   Mono fallback. Audition through touch and SOFT4. Verify normal filters,
   envelopes, LFOs and modulation, including wheel/pressure.
2. Cancel with keys held, then repeat through Back, mode change and Track
   change. Confirm the original Preset/ref fields, unsaved Voice edits, Track
   bindings/mix and Pattern notes are unchanged. Other Tracks and the running
   sequence must continue; preview input must not record or drive the arp.
3. Use a candidate for replacement and append. Confirm exactly one ref change,
   unchanged existing ranges/gain/pan/tuning and no writes to saved files.
   Change a Voice/Presets revision between selection and Use and confirm refusal.
4. Interrupt the link with notes held, reconnect and leave/re-enter. No held
   preview may survive the lease, no stale reply may confirm a newer selection,
   and no Use may replay. Under TX pressure, releases must remain owned and PCM
   must remain leased until callback acknowledgement.
5. Fill the render-channel budget with Track voices; preview must refuse new
   admissions without stealing them. Repeat under the mixed production workload,
   measure DWT worst-case callback time/overruns and record physical output.
   Check rapid browsing, long release tails, full sample memory and storage-job
   conflicts. Compare normal playback with the preceding image.
6. Inspect the actual panel at idle, selection, held keys and exit/re-entry;
   measure bounded repainting independently from page-entry cost. Check the
   hardware softkey mapping and listening behavior on candidate cancellation.

**Pass criteria:** preservation and exactly-once Use behavior above; no stale
PCM access, stuck notes or unintended Track changes; no deadline failures or
recorded discontinuities in the tested workload. Short checks do not close the
one-hour capacity, physical MIDI latency or release gates. Card-file staging
and a dedicated new panel button remain separate work.


**2026-10-18 selected checks:** all 590 shared, 1,210 Daisy and 825 frontend
host tests passed. The nine preview runtime/target tests also passed under
ASan/UBSan. Real-LVGL picker/editor checks cover held-key cancellation, an
unconfirmed Use without replay and reconnect without resuming preview.

On the paired boards, panel-event injection exercised held keys through a
candidate change and Cancel, MIDI-source note injection alongside another
sounding Track, SOFT4 Audition and Use append. Cancel preserved an unsaved
key-range edit; Use appended one reference and retained the existing range.
A five-second SSL physical capture contained 240,000 stereo frames, non-silent
output and no clipping/capture errors. These are injected input and recorded
output checks, not physical key-contact, cable-MIDI latency or listening
acceptance. Evidence: `logs/voice-preview-20261018/ui-result.json`,
`ui-transcript.log` and `preview-held-*` capture sidecars.

The unchanged 185-second mixed production harness (eight voices, ladder
filters, modulation, MIDI bursts/expression, arp, recording, Pattern launches
and file traffic) observed 185,057 callbacks: average 156,794 cycles
(**32.6654%**), maximum 309,970 (**64.5771%**), zero stream underruns and zero
deadline overruns. Its 37 inner windows covered 185,000 callbacks, with no
missing windows or callbacks at/above 70%. Preview was inactive in this
comparison. The preceding matched image measured 32.0365% average / 60.1385%
maximum; this is no performance improvement claim and neither short run closes
capacity acceptance. Evidence: `logs/stereo-0-ladder-20261018-134154.*` and
`logs/voice-preview-20261018/performance-summary.json`.

The measured profiling Daisy image was SHA-256
`38085854c98aa83661198db524c6e2604b8d7c1852777ce411d6ae3f21e210a8`;
its memory-mapped QSPI SWD readback matched exactly. The paired preview
frontend was SHA-256
`7e61b9dc1cb77a30453d64f41769991dc558a7cf3ffaef2e67ba100b84f812d0`.
The final normal image additionally bounds Audition velocity to the first
zone's velocity range; the sanitizer test includes a zone excluding velocity
100. Profiling is disabled in the final normal build.


The additional 60-second resident check held seven Track voices plus one
preview: 60,018 callbacks, average 79,555 cycles (**16.5740%**), maximum 116,434
(**24.2571%**). All 12 inner windows were present, with zero overruns and zero
reported stream underruns. This simple ROM-Voice workload is separate from
the mixed production workload above. Filling all eight channels with Track
notes then pressing/cancelling preview left all eight Track voices sounding.
Dropping preview-status replies confirmed that an unacknowledged Use applied
once without replay and that a held preview stopped after the UI timeout.
Evidence: `preview-active.{log,json}`, `limits-result.json` and
`limits-transcript.log` under `logs/voice-preview-20261018/`. The 17 real-LVGL
Pool tests and 14 Preset editor tests also passed under ASan/UBSan.

Still open: physical touch/panel/cable-MIDI and listening acceptance, backend
link disconnect/reconnect under traffic, exhaustive stale/revision and storage
conflicts on-device, preview under the full mixed workload, rendering latency,
full-memory/long-tail stress and the longer capacity/continuity soak. Host
coverage and the selected bench checks above do not close these checks.


The final normal Daisy image, SHA-256
`acb4b3dcdfa5cce30dea66dc700ba8c64bfe0483e91f733af2d33ede6338c948`,
was flashed with profiling off and exactly verified by SWD QSPI readback.
The same preview/cancel/Use/MIDI/Audition board script and five-second physical
audio capture then passed again (`normal-ui-result.json`,
`normal-ui-transcript.log`). The normal build uses 497,512 bytes of AXI SRAM
and 60,408 bytes of ITCM. No version, bootloader, option bytes or saved user
sound files changed.

Final reboot verification restored Track 0 `Init_Saw`, all other Tracks empty,
zero active voices/stream underruns, stopped transport and Play/Perform. Image
hashes and final state are recorded in `logs/voice-preview-20261018/final.json`.

## HV-053 — Daisy audit fixes needing physical checks (2026-11-25)

**Status:** open. The DWT costs and the no-false-flush link check passed on
2026-11-27 ([callback performance log](callback-performance-log.md#daisy-audit-fixes-on-hardware--2026-11-27)).
**Design:** [roadmap § Daisy backend audit](roadmap.md#daisy-backend-audit--2026-11-25).

**Setup:** current paired images, loggers running, a recorded stereo output.
For step 1, Track 1 plays the Voice `HV053 Choir` (saved as
`/wavex/voices/HV053 Choir.wxv`, from
`/21 - Vocals/8 Voice Aah Choir/8Voice AahChoir-(10).wav`), with its amp
envelope at attack 400 ms, decay 500 ms, sustain 100 %, release 1500 ms. The
Preset `HV053 Vibrato` (`/wavex/voices/HV053 Vibrato.wxv`, from
`VibratoAhsChr_C3.wav`) has the same envelope. Rebind with Presets: focus
`HV053 Vibrato`, Assign, Track 1. Do not assign a bare sample: it makes a
Quick Voice with the default 1 ms attack, which hides the fault.

1. **Track rebind starts from silence.** Bind Track 1 to a Voice with a slow
   attack (around 200 ms) and a long sustain. Hold a note, then change Track 1's
   sound from its picker while the note is held. Play a new note. On the
   recording, the new note must rise from silence: no click and no jump at its
   start to the level the old note had reached.
2. **The UART stall flush recovers a cut frame.** With the sequencer playing
   and the Daisy log open, reset the ESP32 (`make esp32-reset`) ten times, a
   few seconds apart. After each restart the link must come back without a
   Daisy reboot: UI pages answer and the Daisy `UARTSTATS` `frames` count keeps
   rising. `sync` may rise by at most one per reset (a frame cut by the reset),
   and `crc` should stay flat.

**Pass criteria:** both as stated. Record both image hashes. The SD downgrade check moved to HV-054.

## HV-054 — SD downgrade skipped during a card job (2026-11-25)

**Status:** deferred indefinitely (2026-11-27). The bench has no card or wiring
that produces SDMMC CRC errors, and there is no software way to inject one.
Revisit if such a card turns up.
**Design:** [roadmap § Daisy backend audit](roadmap.md#daisy-backend-audit--2026-11-25).

1. With a card or wiring that produces SDMMC CRC errors (a marginal card, or a
   long SD extension), start a Pattern or Project save and audition a sample
   from the browser while it writes. The Daisy log must not show a downgrade
   during the save, the save must complete or fail cleanly, and the volume must
   not be reported mounted after a failed downgrade. `SDIO` reports the first
   failed transfer.

**Pass criteria:** as stated. Record both image hashes.
