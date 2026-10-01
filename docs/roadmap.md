# WaveX Implementation Roadmap

**Status:** Canonical implementation order. **Current phase:** Phase 2.
**Last updated:** 2026-10-01.

This document tracks remaining implementation, open decisions and phase gates.
Completed work belongs in [CHANGELOG.md](../CHANGELOG.md) and git history;
bench procedures and results belong in [hardware-validation.md](hardware-validation.md).
Code-complete features stay open there until their physical checks pass.

**Remaining phase gates:** close recording/arpeggiator and global-LFO/held-lock physical
acceptance (HV-030–HV-032), resolve callback capacity and SD recovery, and finish
panel/MIDI integration. The user authorized the implemented continuation ahead
of capacity remediation; the above-threshold callback findings and all release gates remain open.

## Contents

- [Phase 1.5: sample editing](#phase-15--sample-editing)
- [Phase 2: sequencer and pads](#phase-2--groovebox-core-sequencer-and-pads)
- [Phase 2.5: sampler instrument layer](#phase-25--sampler-instrument-layer)
- [Phase 4: offline editing](#phase-4--offline-editing-and-mangling)
- [Phase 5: performance and polish](#phase-5--performance-and-polish)
- [Hardware verification](#outstanding-hardware-verification)
- [Rules for every phase](#rules-for-every-phase)
- [Next steps and backlog](#next-steps-and-backlog)
- [Daisy allocation and real-time efficiency audit](#daisy-allocation-and-real-time-efficiency-audit--2026-10-01)
- [Firmware architecture audit handoff](#firmware-architecture-audit-handoff--2026-10-01)
- [ESP32-P4 ownership and recovery audit](#esp32-p4-ownership-and-recovery-audit--2026-10-01)
- [Phase 3: analog board, deferred](#phase-3--analog-voice-board-deferred)

## Phase 1.5 — Sample editing

1. Complete the card-swap and socket power/signal comparisons in
   [HV-001](hardware-validation.md#hv-001--sd-card-formatting) to isolate the
   recorder single-sector CRC; retain driver timing as an open hypothesis, then
   resolve recovery after a 25 MHz write CRC and verify explicit retry.
   Complete standalone WXCF Save/Save As physical recovery, listening and
   loaded-audio checks ([HV-025](hardware-validation.md#hv-025--standalone-sample-saves)).
   Destructive rendering remains Phase 4.
2. Complete stereo snap/seam and playback-crossfade physical acceptance,
   including listening and full callback/soak checks
   ([HV-026](hardware-validation.md#hv-026--stereo-snap-seams-and-crossfade)).
3. Complete Recorded/Left/Right/Mono Sum physical acceptance: measure
   streaming/resident parity, listen and soak
   ([HV-027](hardware-validation.md#hv-027--sample-playback-channel-selection)).

File-backed editing was removed from scope by user decision on 2026-09-21.
[Resident admission remains all-or-nothing](features/offline-sample-editing.md#oversized-samples):
oversized files can stream for browser audition, but editing requires the
complete sample in RAM.

**Gate:** edit and audition a resident multi-minute WAV, save, reboot, reload, and hear
that region without a UI freeze.

## Phase 2 — Groovebox core: sequencer and pads

1. Verify sample-offset timing, edit boundaries and prepared note/velocity
   resolution for the four-Track gate (HV-005).
2. Close the [outstanding hardware checks](#outstanding-hardware-verification)
   for persistence, recovery, audio controls and feedback.
3. Complete panel integration and MIDI synchronization below, including
   browser touch navigation, saved-recording loop editing and measured PCNT
   reliability ([HV-045](hardware-validation.md#hv-045--browser-touch-navigation-and-saved-recording-loop-editing)).
4. Complete the callback capacity and one-hour soak requirements below.

### 2.C — Callback capacity checkpoint

**UPGRADE checkpoint, 2026-09-21:** eight Mono voices with extended modulation,
live locks and a Pattern file cycle reached **85.3713%**. The implemented
recording/arpeggiator continuation reached **86.5040%** in a short eight-Mono
screen with 20 seconds of internal capture (zero sampled stream underruns). Four-stereo short screens below 70% do not clear this result.
The user authorized sampling/recording and arpeggiator implementation ahead of
remediation on 2026-09-21. This continuation exception does not raise
[the recurring gate](performance_monitoring.md#callback-headroom-gate) thresholds
or close acceptance. Keep [backend migration planning](rt1170-migration.md) and
measured load remediation open.

**2026-09-27 diagnostic:** the combined eight-Mono MIDI/arp/recording/streaming
workload exceeded the callback deadline at **121.8796%** with detail OFF.
Detailed stage captures locate substantial live-note and coincident trigger
work; temporarily lowering USB debug IRQ priority did not remove deadline
breaches. Direct IRQ tracing also found a 120.5279% detailed block with no
recorded IRQ overlap. Resolve burst admission, repeated sub-block render/modulation
work and true event-to-IRQ entry latency, then repeat the complete gate with
hot-path logging disabled. Normal AXI SRAM has only **14,080 bytes** of static margin; runtime
heap/stack and active-import memory remain unmeasured. Hot-path logging OFF
short screens reached **123.2863% / 125.8208%** before driver placement and
**108.5129% / 108.8279%** afterward; filter inlining screens still breach at
**109.1752% / 105.3942%**; base-2 math screens reach **105.3544% / 98.4008%**.
Deadline breaches remain; a sub-1-ms short repeat does not pass capacity. Isolate the
remaining stage/IRQ costs with logging disabled, retaining burst admission,
transport-tick and sample-loop work as remediation targets.

Use [callback-performance-log.md](callback-performance-log.md) for measured
images and workloads. Investigate the unresolved 74.5896% mixed-channel
transition and repeat the complete mixed-channel one-hour soak on the final
image. Keep HV-019 partial; shorter passing runs do not close this gate.

**Continuation decision, 2026-09-20:** the user authorized proceeding after this
measured capacity pass while retaining unresolved findings here. Continue the
remaining sampler/sequencer work with per-change DWT checks; this exception does
not raise the thresholds, close a phase gate, authorize more render channels or
claim release readiness. Keep the backend-upgrade planning evidence available.

- Remeasure every callback expansion using the current full workload: both
  oscillators, modulation, locks, live edits, streaming and file operations.
- Repeat the full channel-budget one-hour soak after the admission change,
  including stereo and Mono mixes. Complete physical MIDI and panel-controlled
  filter/gain checks; both output/CV configurations must compile.
- Keep default-disabled DSP comparisons separate from production evidence.
  A voice-count change or backend port needs its own measured decision.

### 2.P — Panel controls and MIDI I/O (physical integration)

Complete wiring and physical acceptance using
[panel-controls.md](features/panel-controls.md) and the checklist:

- **HV-011:** TCA8418 wiring, matrix/key mapping, held-key recovery, shared
  touch behavior and latency.
- **HV-012:** TLC5947 electrical behavior, LED mapping and latency. Preserve
  the replaceable backend for the later PCA9956B.
- **HV-013:** RV112FF 20 kΩ waveforms, MCP3208 acquisition/settling,
  calibration, saved settings, feel and shared-bus timing.
- **HV-035:** USB MIDI host adapter power/enumeration, saved Device/Host
  selection across restart, disconnect-held-note recovery and host/device
  timing under load. The same-port host addition was authorized 2026-09-23;
  a second simultaneous port remains deferred.
- **HV-014:** DIN wiring and latency, USB enumeration, clock jitter,
  Start/Continue/Stop and SPP synchronization with a DAW.
- **HV-018:** 8-DSI-TOUCH-A display startup, touch coordinates, brightness,
  wake and rendering under load.

**Gate (2.P):** from the panel alone, jump to Instrument, change cutoff with a
pot and hear it, latch Shift and fire a shifted softkey, then BACK out, with
correct LEDs throughout. DIN/USB MIDI notes sound; host and HIL tests pass.

**Phase gate:** program and perform a four-Track pattern with swing from the
panel; remain MIDI-clock-synced to a DAW for ten minutes without audible drift.

## Phase 2.5 — Sampler instrument layer

Continue from the [Track/Instrument/Bank model](features/track-and-patch-model.md),
subject to the callback checkpoint:

1. **Polyphony validation (HV-019).** Complete audible-steal/retrigger,
   physical MIDI latency and extended final-image pressure checks. The short
   Mono-fallback screen reached 69.5417%, leaving little room below the
   continuation threshold. Per-pad policy refinements remain proposed; see the
   [allocation model](features/project-menu-and-voice-model.md#instrument-and-kit-allocation-policy).
2. **Melodic validation (HV-024).** Complete the
   [melodic hardware gate](hardware-validation.md#hv-024--melodic-sequencing),
   including physical MIDI, listening and the recorded progression soak.
   **Capacity deferred:** investigate the 77.1698% eight-note peak and earlier
   94.6304% 32-note overload peak. Both exceed the continuation threshold;
   zero sampled stream underruns does not close this callback gate. See the
   [DWT evidence](callback-performance-log.md#melodic-chord-pressure--2026-09-20).
3. **Remaining modulation.** Complete physical CC1/channel-pressure acceptance
   ([HV-028](hardware-validation.md#hv-028--midi-expression)) and expanded
   modulation/live-lock acceptance ([HV-029](hardware-validation.md#hv-029--expanded-modulation-and-live-locks)).
   Validate global LFO controls, held-step encoder locks, eviction notices and
   diagnostic counts (HV-032). Analog/group lock lifetimes need a separate ownership design.
4. **Recording and arpeggiator acceptance.** Complete codec-input and internal
   master-mix signal/listening, save/reboot/recovery and full-load recording
   checks (HV-030). Isolate the remaining full-application SD write fault
   (HV-001j): validate the UART TX slew mitigation under loaded recording and
   inspect the demonstrated TX-signal/SD coupling electrically. Preserve the
   failing write shape and verify electrical behavior under the same load;
   passing isolated/silent-callback probes do not close loaded SD acceptance.
   Complete arpeggiator physical MIDI-clock alignment, generated
   note recording, persistence and pressure checks (HV-031). Add admission-controlled concurrent
   streamed voices; the current SD/ring path is singleton-only.
5. **Instrument browsing acceptance.** Validate tag editing, saved WXI filtering,
   pagination and storage-error recovery in [HV-033](hardware-validation.md#hv-033--instrument-tags-and-filtering).

**Gate:** from power-on, hear a card sample on the Keys in four taps; build and
save a 16-pad kit and a multisampled keyboard Instrument; load a Bank and recall
a slot with MIDI Program Change; record a chord progression and arp over a
p-locked drum pattern; complete a one-hour zero-underrun soak with both
oscillators active at `WAVEX_NUM_VOICES`.

## Phase 4 — Offline editing and mangling

Extend the bounded Daisy-main-loop renderer with stream-priority admission
and validate its adaptive DWT budget, including SD latency beyond the target.
Add resident edit transactions, slicing and offline mangling.
Use the central protocol reservations and CMSIS-DSP where appropriate.

Implement the requested [immediate offline edits with Undo](features/offline-sample-editing.md#immediate-offline-edits-with-undo-target-2026-09-29)
(2026-09-29), in this order:

1. Validate the implemented resident edit/Undo lifecycle at HV-043f: source
   sharing, page navigation, keyboard audition, low RAM, save failures, Project
   dependency persistence and retirement under load. Keep the initial one-step
   Undo limit visible; deeper history/Redo remains separate work.
2. Extend remaining file-only loop rendering to the common resident lifecycle;
   retain Save As as an export path. Complete physical UI/listening acceptance.
3. Validate the 27,700 Hz EII conversion at HV-043: listening, keyboard audition,
   mapped markers, SD persistence/recovery and concurrent-render timing. Host
   results do not close the physical gate.
4. Validate opt-in Mirage DOC32 at HV-043i: factory scan-register/timing evidence,
   measured reconstruction/filter matching, listening, persistence/recovery and
   full-load output continuity. Keep its fixed selected configuration explicit.
   Validate Emax, DSS-1 and Mirage capture recipes at HV-043h, including matched
   listening, persistence/recovery and rendering under load. Add
   compression/excitation through the same transaction interface. Resolve the
   Ensoniq model before its recipe; do not generalize the EII compander to every
   machine. Bulk oscillator
   processing needs an explicit all-or-nothing assignment scope and RAM budget.

**Task-specific capacity acceptance, user 2026-09-29:** the resident/EII/held
comparison may use **85% peak** (408,000 cycles at 480 MHz / 48 frames / 48 kHz).
Measure matched interpolated/held images and independent output continuity.
This explicit allowance does not erase prior capacity findings or close physical,
recovery and full-load gates; broader release policy remains in the performance guide.

**Interpolated/Held acceptance — HV-043g remains open.** Measure matched
baseline interpolation, candidate interpolation and candidate Held at the
85% task-specific peak limit, including ordinary untagged playback and output
continuity. Inspect code/state placement and full-load behavior; host output
tests and successful linking do not satisfy DWT acceptance. The implementation
is a host-grid hold. Fractional-edge reconstruction, streamed audition parity,
pre/post filters, optional saturation and complete offline prints remain
separate work in the [playback model](features/vintage-sampler-math.md).

**Gate:** record, edit, slice, assign and sequence entirely on-device while
playback remains uninterrupted.

## Phase 5 — Performance and polish

- **Scenes/macros:** add Song Scene references and define missing/deleted
  references, entry restart behavior and extended automation precedence.
  Macros follow. Complete Scene listening, physical controls and loaded timing
  acceptance in [HV-040](hardware-validation.md#hv-040--scene-storage-and-menu).
- Send effects and their macro controls; tuning/scales.
- [Daisy USB import](features/usb-sample-import.md): measure resident-copy
  throughput, foreground stalls, memory and callback headroom. Complete port/power,
  CDC/MIDI coexistence and recovery acceptance in HV-042. Streamed concurrency
  remains deferred and requires shared SD scheduling/filesystem continuation;
  preparation/publication still requires idle audio.
- Complete device/settings persistence and physical acceptance in HV-041;
  save/reset scope is defined in [settings ownership](features/settings-ownership.md).
- Measured CPU/memory headroom pass. Consider polyphase sample-rate conversion
  only when profiling identifies a meaningful linear-interpolation cost or
  quality limit.

## Outstanding hardware verification

[hardware-validation.md](hardware-validation.md) is the human validation backlog:
it owns bench procedures, blockers, image identities and results. The Phase 2
gate above remains open until its linked checks pass. In particular, the new
brightness, browser and portable Bank checks remain in HV-018c, HV-034 and
HV-038; full-Bank recovery and Instrument portable saves remain in HV-016 and
HV-036. Project-wide MIDI Bank Select remains in HV-037.

### Composition and performance workflows

The [human validation backlog](hardware-validation.md) tracks the physical
assignment, storage, audio and recovery checks for these phase gates.

## Rules for every phase

- Apply the decision filter in [project-principles.md](project-principles.md).
- For protocol changes, update `protocol.h`, round-trip tests and
  [inter-mcu-protocol.md](features/inter-mcu-protocol.md) together.
- Follow [architecture.md](architecture.md) DMA/cache rules; callbacks never block.
- Run the [callback-headroom gate](performance_monitoring.md) at every phase
  gate and its event/calendar triggers: `< 70%` worst-case stays on H750;
  `70–<80%` blocks for investigation; `>= 80%` with callback features remaining
  activates backend upgrade planning.
- Phase gates include clean builds, host tests, bench HIL, reboot recovery and
  an appropriate zero-underrun soak. Host tests cover allocation/sample-load flow.
- Add/update physical checks in `hardware-validation.md` in the same change;
  close a roadmap gate only when its complete criteria pass.
- New subsystems need a focused design. Keep CMSIS-DSP aligned with libDaisy;
  update dependencies for an actual requirement or released upstream version.
- Keep one task here; remove completed work and delete superseded docs after
  preserving their open items. Git history is the archive.

## Next steps and backlog

These follow-ups retain their phase dependencies. Unscheduled ideas are not
accepted designs or permission to expand the current audio workload.

### Sampler and synth architecture references

Evaluate the [ASR-10/E4/EOS notes](architecture-notes.md) during related work:
visible edit scope, select-by-playing, resident variations, velocity articulation,
group editing, shared multisamples and bounded control processors. The
[Cord proposal](architecture-notes.md#eos-cords-further-modulation-lessons)
adds route-depth control, reusable mixes and explicit source lifetimes/evaluation.

Resolve the [workflow gaps](architecture-notes.md#workflow-coverage-and-remaining-design-gaps)
within their owning phases: sample-versus-Zone editing, reference-aware actions,
portable collections/missing-asset repair, bounded undo and record/arrangement
behavior. New voice features require ownership and callback-budget decisions.

### Oscillator drift — unscheduled

The [drift proposal](features/project-menu-and-voice-model.md#oscillator-drift-backlog)
adds bounded cents variation independently per voice/oscillator, through note-on
random offsets and/or slow drift. Default amount is zero; stereo pairs share
one pitch trajectory. Decide amount scope, global scale, rate/distribution,
retrigger and combined bounds before reusing/measuring the pitch-modulation path.

### Firmware audit remediation — 2026-09-06

Continue reference consistency checks as related platform and feature guides
change. Preserve the distinction between host coverage and hardware evidence
(principles 13 and 15).

### Firmware architecture audit handoff — 2026-10-01

**Status: FA-004–FA-007 open.** Static review of `cea63ed2`, using the Daisy,
ESP32-P4 and LVGL skills, identified the following fixes. This handoff records
remaining work; no fixes, new test runs or hardware acceptance are claimed.
Apply [project principles](project-principles.md) and Ousterhout's information
hiding/module-depth guidance: put each lifecycle or policy decision with its
owner, and consolidate only the demonstrated duplication.

Prioritize the High findings FA-002–FA-004; FA-003 should use the press ownership established by FA-002.
Then address FA-005–FA-007 within the existing resident-edit scope. Keep each
task in a separate, independently reviewable change. Firmware fixes include
narrow regressions, feature documentation and changelog entries, and remain
independently buildable. Before coding, state the entities,
identity/lifetime, invariants and source of truth described below. Extend the
linked hardware procedures in the implementation change; keep unrun checks open.
UART remains the transport of record. The Phase 2 capacity/SD/recovery gates,
measured callback findings and existing continuation exceptions remain unchanged.

4. **FA-004 — High: centralize assignment readiness and replacement confirmation.**
   Owner: ESP32 Sample Manager/browser binding workflow (Phase 2.5), especially
   [`ui_sample_manager_page.cpp`](../firmware/esp32/components/ui/pages/ui_sample_manager_page.cpp)
   and [`ui_sample_browser.cpp`](../firmware/esp32/components/ui/src/ui_sample_browser.cpp).
   Model selected Pool ID, target Track, confirmed binding identity and
   confirmation state; distinguish unknown, confirmed empty and occupied targets.
   A missing cached reply must not authorize replacement. Share target naming and
   confirmation policy, and associate confirmation with the target binding
   identity so a changed target cannot reuse it. Regress delayed/lost binding
   replies, empty/occupied targets, cancellation and binding changes while the
   prompt is open. Hardware acceptance: HV-034. Principles 3, 5 and 13.

5. **FA-005 — Medium: separate PCM persistence from recording duration admission.**
   Owner: Daisy resident processing/storage (Phase 4), especially
   [`RecordingSave::BeginSample`](../firmware/daisy/src/storage/recording_save.cpp)
   and [`SampleProcessSession`](../firmware/daisy/src/audio/sample_process_session.hpp).
   Give generic PCM writing validated geometry and overflow-safe WAV byte counts;
   keep the capture-duration limit in recording admission. Regress standalone
   Save and cold reload beyond 5,760,000 frames, including mono/stereo, native
   rate, PCM and metadata preservation. Recording must retain its capture limit;
   failed saves must preserve the playable result and Undo. Keep the deliberate
   4 MiB Instrument recall/save admission policy; this task does not expand
   Instrument/Project dependency limits. Hardware acceptance: [HV-043f](hardware-validation.md#hv-043--eii-offline-preparation-and-tagging),
   [HV-025](hardware-validation.md#hv-025--standalone-sample-saves) and
   [HV-030](hardware-validation.md#hv-030--codec-and-internal-mix-recording).
   Principles 3, 14 and 15.

6. **FA-006 — Medium: allocate Trim from one resolved output plan.**
   Owner: Daisy resident processing (Phase 4), especially `SampleProcessSession`
   and [`ResidentSampleRender`](../firmware/daisy/src/audio/resident_sample_render.hpp).
   Resolve effective Zone region overrides once into a plan owning output
   frames, channel/byte count and workspace requirements. Allocation and rendering
   consume that same plan. Regress free space sufficient for the trimmed result
   but insufficient for a second full source; verify PCM, frame count, rebased
   markers, shared-source preservation and Undo. Cancellation, stale binding and
   genuine allocation failure must retain the current sound/prior Undo and
   release candidate resources. Hardware acceptance: HV-043f. Principles 3, 14
   and 15.

7. **FA-007 — Medium: bound unacknowledged Sample Process mutations.**
   Owner: ESP32 resident-process operation model (Phase 4), especially
   [`ui_sample_process_page.cpp`](../firmware/esp32/components/ui/pages/ui_sample_process_page.cpp).
   Keep GET correlation separate from mutation ID, target/sample/revision and
   admission time. Model queue admission, backend-active/completed evidence and
   an unconfirmed outcome separately. Bound an admitted request that never reaches Daisy even
   while heartbeat/GET remain healthy. Reconcile through authoritative reads
   before restoring edit readiness, preserve confirmed active-job ownership and
   never automatically replay a mutation. Reuse the proven editor uncertainty
   policy where it fits. Regress lost commands, lost replies, slow active jobs,
   page re-entry and reconnect; distinguish retained completion from a command
   the backend never received. Hardware acceptance: HV-034 and HV-043f.
   Principles 2, 3 and 14.


### ESP32-P4 ownership and recovery audit — 2026-10-01

**Status: EP4-001–EP4-004 open (one High, three Medium).** Review input:
the supplied `esp32p4_embedded_notes.md`, checked against the current platform
guides, CodeGraph call paths and firmware source. Coverage included UART/router
and response ownership, USB/DIN MIDI, panel input, settings, waveform caching
and PPA/DSI scanout. These are additional findings; retain the separate FA
remediation tasks and their hardware gates.

Prioritize EP4-001 with the existing High recovery work, then the three bounded
input/display fixes. All fit the current Phase 2 reliability backlog; no new
audio engine, SPI dependency or phase advancement is proposed. Extend the
linked hardware procedures when implementing each fix. Two isolated C++17 host
probes in the devcontainer reproduced the EP4-001 cache alias and EP4-002 timer
failure using production classes. EP4-003/004 are source-traced findings;
on-device frequency, timing and end-to-end recovery remain unmeasured.

1. **EP4-001 — High: retire frontend sample state across backend sessions.**
   Owner: inter-MCU session state and Sample Edit/browser (Phase 1.5/2.5).
   [`SampleRegistry`](../firmware/shared/audio/sample_registry.hpp) restarts its
   IDs at boot; [`FillLoadedSample`](../firmware/daisy/src/audio/sample_pool.hpp)
   starts waveform revision at zero. UART sequence resynchronization only logs
   the reboot, while heartbeat handling updates statistics without retiring
   sample state. The process-lifetime
   [`EnvelopeCache`](../firmware/esp32/components/ui/components/envelope_cache.cpp)
   keys entries by sample ID/revision, so a different file reusing both can
   display the previous waveform without requesting new data.
   [`UISampleEditPage::serviceUi/sendEdit`](../firmware/esp32/components/ui/pages/ui_sample_edit_page.cpp)
   also retain `has_sample_` on missing metadata/link loss and send edits by ID
   alone: a surviving page can send old markers to a reused sample slot.
   Model backend session identity, selected sample identity and confirmed
   metadata lifetime together. Invalidate derived caches and pending UI edits
   on session retirement, and require current-session metadata before editing.
   Deliver invalidation to the UI owner; never reset its cache from UART RX.
   Define reliable restart detection, including short reboots and uptime wrap;
   any wire extension first needs the centralized contract and round-trip tests.
   Regress two boots with different paths/PCM but identical ID, revision and
   geometry, page re-entry, delayed chunks and pending marker edits. The host
   probe reproduced ID 1024 reuse and an old cache hit at revision zero; the
   wrong-target edit path still needs integration coverage. Extend
   [HV-034](hardware-validation.md#hv-034--frontend-note-browser-and-load-recovery)
   with Daisy-only reboot while ESP32 remains on. Principles 3, 5 and 6.

2. **EP4-002 — Medium: sample activity before the blanker's reference clock.**
   Owner: [`DisplayManager::serviceScreenBlanker`](../firmware/esp32/components/ui/src/display_manager.cpp)
   and [`ScreenBlanker`](../firmware/esp32/components/ui/include/ui/screen_blanker.h).
   The service reads `nowMs()` before loading the timestamp published by the
   LVGL task. A touch between those reads can produce `now=1000`,
   `activity=1001`; unsigned subtraction becomes `UINT32_MAX` and immediately
   blanks a recently used screen. The production-class host probe reproduced
   this result. Preserve a clock/activity ordering that cannot interpret a
   newer activity snapshot as elapsed inactivity; retain counter-wrap handling.
   Regress this interleaving, equal timestamps, genuine timeout, Off policy
   and millisecond wrap. Extend [HV-041f](hardware-validation.md#hv-041--settings-ownership-and-project-restoration)
   with repeated touch/encoder activity around service boundaries. Principles
   2 and 6.

3. **EP4-003 — Medium: give backlight writes one task owner.**
   Owner: `DisplayManager` and
   [`applyBrightness` / `DisplaySettingsPage::onExit`](../firmware/esp32/components/ui/src/ui_main_menu.cpp).
   Touch-driven settings preview/rollback call `setBrightness()` under the
   LVGL lock, while the UI task services blank/wake outside that lock. Both
   paths issue BSP writes and access the plain `brightness_percent_` field;
   the stated single-writer contract is not enforced. This is a C++ data race
   and permits a wake to overwrite a newer preview/rollback with an old level.
   Model requested awake brightness, blank state and confirmed hardware state
   with one owner; callbacks should publish synchronized requests. Apply BSP
   writes outside LVGL and preserve write-failure retry and unsaved rollback.
   Regress controlled preview/rollback/blank/wake interleavings and failed
   writes, then measure responsiveness during those operations. Extend
   [HV-018c](hardware-validation.md#hv-018--8-inch-display-bring-up) and
   HV-041c/f. Principles 2, 3 and 5.

4. **EP4-004 — Medium: retain control deltas until queue admission succeeds.**
   Owner: [`UITask::run`](../firmware/esp32/main/ui_task.cpp) and
   [`InputDispatcher::post`](../firmware/esp32/components/ui/src/input_dispatcher.cpp).
   `pcnt_consume_delta()` and `TakePotSteps()` clear producer counts before
   posting to the 64-entry input queue; PCNT1 also subtracts whole detents
   before checking admission. If the queue is full, Nav A and pot posts ignore
   failure, while Nav B only logs it. The drop counter records lost movement
   but cannot recover it. Keep bounded, source-owned pending deltas and retire
   them only after admission, preserving direction, detent remainder and input
   ordering across page/Track changes. Define overflow behavior explicitly;
   do not block the panel worker or replay movement onto an unrelated control.
   Regress full-queue rejection followed by drain, both directions, repeated
   turns, four simultaneous pots and navigation interleaving. Extend
   [HV-045](hardware-validation.md#hv-045--browser-touch-navigation-and-saved-recording-loop-editing)
   with input bursts during loaded rendering; measure delivered versus produced
   steps and queue drops. Principles 2, 3 and 5.

### ESP32 frontend audit — 2026-09-22

The combined frontend reviews cover input, UART/router/listeners, response
caches, browser ownership, Play note/control lifetime and feature-page request
handling. Their physical acceptance remains open in HV-034.

The user authorized review findings 1–8 on 2026-09-22. Their remaining physical
acceptance is [HV-034](hardware-validation.md#hv-034--frontend-note-browser-and-load-recovery).
Implementation and host/build results are recorded in the changelog; neither
closes the Phase 2 hardware, capacity or recovery gates. Audit follow-up
hardware procedures remain in HV-034; unrelated maintenance stays below.

### Melodic follow-ups

The [as-built melodic contract](features/melodic-sequencing.md) resolves gate,
one-shot, overlap, tempo and Stop ownership. Portamento/true legato, per-lane
probability/microtiming, scale-constrained pitch editing and external melodic
MIDI output remain deferred. Scale snapping specifically depends on the
unimplemented Phase 5 tuning/root/mask model; current note entry is chromatic.
Hardware acceptance stays in HV-024; do not treat
host tests or a short callback screen as the full Phase 2.5 gate.

### Daisy allocation and real-time efficiency audit — 2026-10-01

**Status: DP-001–DP-009 open; findings, not implemented optimizations.**
Review began at `2320b131`, using the supplied `daisy_h750_embedded_notes.md`
and refined `daisy_h750_embedded_notes-1.md`, checkout-local CodeGraph,
application/vendor source and linked ELF inspection. These are Phase 2
reliability/capacity and memory follow-ups, not new features or a change to the
user's continuation exception. Prioritize DP-001–DP-003; performance candidates
require matched DWT evidence before adoption. Apply the
[project principles](project-principles.md), retain the
[accepted callback bundle](callback-optimization-notes.md), and extend the owning
[hardware procedures](hardware-validation.md) with each implementation.
All capacity, independent output, listening, SD/recovery and soak gates remain open.

Qualify the notes against the actual target:

- Ordinary globals and the newlib heap use AXI SRAM; the stack and explicitly
  selected state use DTCM. SAI/UART DMA buffers already use D2 DMA storage.
  Do not move DMA buffers into DTCM or disable cache globally. Use the actual
  linker/MPU layout and [ST's cache guidance](https://www.st.com/resource/en/application_note/an4839-level-1-cache-on-stm32f7-series-and-stm32h7-series-stmicroelectronics.pdf).
- The inspected WaveX render/note/recording callback paths use fixed storage;
  sample loading, filesystem work, logging and CV bus writes stay in foreground
  services. DP-001 exposes allocation in a reachable vendor IRQ lifecycle.
  Foreground sample allocation at owned publication/retirement boundaries remains
  valid; prohibiting every allocation after `StartAudio` is not this design.
- Preserve sample-offset event order and sub-block modulation updates; blindly
  processing one message or updating all coefficients once per block changes
  behavior. Budget bounded batches and hoist only invariant work.
- Measure worst-case completion through the final DMA-buffer write, including
  entry delay and libDaisy conversion outside WaveX's callback timers. A late
  callback cannot simply discard a block already being consumed by DMA; retain
  the [independent output checks](performance_monitoring.md#part-1---daisy-audio-callback).

The normal QSPI/`-O2` build passed during review. Its inspected image has only
**1,888 bytes between heap start and AXI SRAM end**, **384 bytes below the
64 KiB DTCM static cap** (which preserves stack space), and **952 bytes of ITCM
headroom**. These are linked margins, not runtime free-heap/stack measurements.
Evidence identity: normal BIN SHA-256
`308adcb56b2ab05e28cdd860a40647ff347fd748cd01f77c0e35fa1ea9ceae6a`;
libDaisy `9498417add4a4c76bc10737d5e9f43750a4da639`. Concurrent changes and diagnostic
configurations require fresh maps. No new hardware timing, allocator-exhaustion
or audio-continuity result is claimed by this review.

1. **DP-001 — High: remove USB CDC heap allocation from interrupt context.**
   Owner: Daisy USB integration and the pinned libDaisy CDC patch.
   `OTG_FS_IRQHandler` → HAL setup callback → `USBD_LL_SetupStage` → SetConfig
   reaches `USBD_CDC_Init` in the compiled
   [patched CDC driver](../firmware/daisy/libs/libDaisy/Middlewares/Patched/ST/STM32_USB_Device_Library/Class/CDC/Src/usbd_cdc.c).
   It allocates class state with `USBD_malloc`; teardown uses `USBD_free`.
   [USB configuration](../firmware/daisy/libs/libDaisy/src/usbd/usbd_conf.h)
   maps these to the general heap. The linked init allocates 540 bytes with
   `calloc`; linked `__malloc_lock` is a no-op. Enumeration/reconfiguration
   can occur after audio starts. USB's lower priority does not make allocator
   work deterministic or protect an interrupted foreground allocator.
   Model fixed, per-device class storage initialized before IRQ service and
   deterministically reused through reset/reconnect; preserve USB/DFU behavior
   and independent instances where supported. Verify malloc/calloc/new/free
   are absent from the IRQ path, including reconnect/error teardown, then run
   simultaneous playback/storage and USB lifecycle tests in
   [HV-021](hardware-validation.md#hv-021--usb-console-and-daisy-rtt) and HV-019.
   Principles 1, 2 and 5: interrupt latency and allocator reentrancy.

2. **DP-002 — High: enforce the system heap boundary and recover SRAM margin.**
   Owner: Daisy runtime/linker and foreground storage owners.
   [Memory sections](../firmware/daisy/wavex_memory_sections.ld) expose
   `__wavex_heap_limit`, but [diagnostics](../firmware/daisy/src/comm/diag_push.cpp)
   only report against it. Disassembly of the linked nosys `_sbrk` shows an
   unchecked bump pointer: heap growth can return memory beyond AXI SRAM instead
   of reporting exhaustion. The 1,888-byte static margin precedes USB class
   allocation and allocator overhead; it is not proof of an observed overrun.
   Add checked growth/shrink/overflow handling with correct allocation failure,
   a deliberate minimum heap reserve and high-water telemetry. Inventory cold
   foreground buffers for explicit D2/SDRAM ownership and initialization before
   relocating them; preserve DMA reachability and the DTCM stack reservation.
   Test exact-limit/over-limit requests and failure propagation, then measure
   heap and nested-IRQ stack high-water through boot, USB reconnect, Bank/Project
   and import workloads (HV-016k, HV-021, HV-042). Recheck normal, profile and
   SRAM-debug maps; retain the existing debug-image overflow backlog below.
   Principles 1, 2 and 10: out-of-region allocation and unmeasured runtime margin.

3. **DP-003 — High: shorten the UART receive interrupt mask.**
   Owner: Daisy UART transport and its foreground scanner.
   [`pull_pending_into_frame_buffer`](../firmware/daisy/src/comm/daisy_uart_link.cpp)
   holds `ScopedIrqBlocker`/PRIMASK across `FrameScanner::Append`. With current
   limits this copies up to 4 KiB; scanner overflow can also compact retained
   bytes with `memmove`. This masks the audio interrupt even though the UART
   IRQ itself has lower priority. CRC scanning occurs outside this mask already.
   Model producer-owned pending storage and consumer-owned detached spans, or
   a bounded SPSC byte ring, so the critical section publishes ownership/indexes
   and bulk copying/parsing happens with audio interrupts enabled. A detached
   span must remain unavailable to IRQ reuse until consumed.
   Preserve overflow/resynchronization accounting and byte order; regress wrap,
   full buffers and fragmented frames. Measure maximum IRQ-off duration and
   event-to-SAI-entry delay during 4 Mbaud bursts plus SD activity, alongside
   callback/output continuity and RX loss in HV-019/HV-034. This is a concrete
   follow-up to event/link attribution below, not a measured deadline miss.
   Principles 1, 2, 5 and 6: global masking delays a ready audio callback.

4. **DP-004 — Medium opportunity: separate cold note identity state from DTCM.**
   Owner: [`LiveNoteQueue`](../firmware/daisy/src/audio/live_note_queue.hpp) and
   [audio-engine placement](../firmware/daisy/src/audio/audio_engine.cpp).
   `s_live_notes` occupies 51,848 DTCM bytes. Its 32 × 128 key records contain
   `pressed`, `released` and `overflow`; the first two fields are foreground-only
   and account for **32 KiB**. The callback consumes overflow watermarks and
   queued events. Split these ownership/lifetime groups before moving the cold
   serial ledger to measured CPU-accessible storage. Correct the stale comment
   saying the callback writes overflow: `Release` publishes it from foreground.
   Preserve all sources/notes, serial-wrap refusal, exact release identity,
   acquire/release publication and Mono fallback. Regress full queues and
   delayed releases, verify startup initialization, then compare DWT and maps.
   Reclaimed DTCM is a placement option, not a demonstrated speedup or permission
   to consume stack space. Principles 5, 6 and 10; hardware acceptance: HV-019.

5. **DP-005 — Medium opportunity: narrow Pattern commits and bound burst cost.**
   Owner: callback commands and
   [`SequencerTransport`](../firmware/daisy/src/sequencer/sequencer_transport.hpp).
   `ApplyPatternOp` sets the whole-Pattern dirty flag even for one step edit;
   `CommitPendingPattern` then copies the approximately 40 KiB Pattern.
   Note/lock recording already has narrower dirty-row/step commits: extend that
   model to ordinary editor operations where scheduling semantics permit.
   Distinguish global changes/full replacement from row/step changes, and audit
   the callback's bounded command-queue drain for multiple expensive transport,
   Song-stop or replacement operations in one block. Preserve event order,
   Stop/release responsiveness, scheduling boundaries and immutable handoffs;
   do not defer arbitrary commands solely to improve a benchmark.
   Regress edits across playback/recording/launch boundaries, then measure
   commands/`seq_commit` under rapid grid/lock edits plus live input, Song stop
   and Pattern load. Extend existing event/link attribution (HV-005/HV-019).
   Principles 1, 2, 5, 6 and 10: avoid broad copies for small logical changes.

6. **DP-006 — Medium opportunity: measure resident PCM access locality.**
   Owner: [`VoiceManager::RenderAdd` and source readers](../firmware/daisy/src/audio/voice_manager.hpp).
   Resident playback indexes SDRAM PCM from the per-output-frame loop; stereo,
   second oscillators and loop crossfades add source streams. Unity-rate access
   is often sequential and cache reuse may help, so do not assume every read
   stalls or that a staging copy wins. First run the already-proposed matched
   SDRAM-versus-SRAM source experiment. If memory stalls dominate, evaluate
   bounded local windows/runs with explicit ownership and a bounded high-rate
   fallback; do not introduce callback allocation or unbounded prefetch work.
   Preserve source retirement, Q24/long-region cursor behavior, sample rates,
   loop seams, stereo and Held/DOC32 modes. Reuse CMSIS kernels where their
   indexing/precision contract fits; a wholesale float-to-q15 rewrite or a
   nonlinear-filter-to-biquad substitution is not supported by this review.
   Compare raw output and DWT under mixed-channel/dual-source pressure, followed
   by HV-019 and the owning loop/playback listening checks. Principles 1, 2, 9
   and 10; this specializes the existing source-locality experiment below.

7. **DP-007 — Medium opportunity: share stereo filter coefficient preparation.**
   Owner: [voice filter](../firmware/daisy/src/audio/voice_filter.hpp) and
   `VoiceManager::CompleteVoiceDsp`/`RenderAdd`.
   Left/right filters receive identical topology, cutoff and resonance updates,
   but each prepares its own tuning coefficients, including nonlinear mapping
   and reciprocal work. Unchanged parameters already skip retuning; focus on
   stereo note starts and moving modulation. Separate one immutable coefficient
   bundle per stereo voice from two independent channel histories. Preserve
   reset order, topology transitions, drive and the existing sub-block update
   cadence. This differs from the previously rejected ladder arithmetic trial.
   Validate impulses/sweeps, stereo isolation and modulated transitions; compare
   four stereo voices against the eight-mono control with matched DWT, image
   placement and listening (HV-019). No gain is asserted before measurement.
   Principles 1, 5, 6 and 10: duplicate preparation with separate required histories.

8. **DP-008 — Medium: make optional profiling bounded and its windows coherent.**
   Owner: [profiler](../firmware/daisy/src/profiling/profiler.cpp) and
   [`PrintProfilingStats`](../firmware/daisy/src/main.cpp).
   `GetZone` exposes ISR-updated counters, including a 64-bit total, while the
   foreground reads them repeatedly for one report. `ResetAll` is protected,
   but it runs after printing: a peak arriving after its zone was read can be
   reset without being reported. Publish a coherent completed window with one
   bounded ownership handoff/snapshot-and-reset; format outside the interrupt
   mask and keep foreground-owned zones explicit. Use sequence/count checks to
   expose missing windows; preserve the separate callback-budget mailbox.
   Additionally, opt-in `WAVEX_PROFILING_ITM_ENABLED` makes `Profiler::End` spin
   until an ITM port is ready, including from the callback. It is **off by
   default**; replace the wait with a bounded attempt/drop counter before using
   that mode. Test rollover/snapshot boundaries and unavailable/saturated trace,
   measure instrumentation overhead, and rerun affected profiling comparisons
   in HV-019. Principles 1, 2, 6 and 10: instrumentation must neither block audio
   nor silently omit part of a claimed measurement window.

9. **DP-009 — Medium opportunity: reduce short-sample allocation slack.**
   Owner: foreground [`SampleMemMgr`](../firmware/daisy/src/memory.h).
   Requests above 1,024 bytes go directly to extents rounded to 64 KiB. For
   example, 128 resident samples of 20 KiB reserve 8 MiB for 2.5 MiB of PCM,
   before other objects; this is arithmetic, not a measured kit workload.
   Record requested/reserved bytes and size distribution for real kits before
   choosing intermediate classes or bounded page packing. Preserve stable live
   pointers, handle/refcount retirement, bounded metadata and deterministic
   rejection; never compact callback-visible PCM in place. Test fragmentation,
   allocation failure and complete reclamation across Bank/Project replacement
   and sample-edit/Undo workloads (HV-016/HV-042 and owning editor checks).
   Keep this separate from FA-006's Trim output sizing. Allocation remains
   foreground-only; this targets resident capacity, not a claimed ISR speedup.
   Principles 2, 5 and 10.

### Performance, build, and transport

- **UI responsiveness:** profile Settings, Project/Track, Pad Map, Pad Sound and
  Sample Edit when changing them, including encoder/touch bursts and loading.
  Existing measurements are in [UI latency notes](ui-latency-notes.md).
  Reduce the remaining full-page drawing/rotation and frame-retirement costs;
  complete concurrent sample-loading, long-run memory and physical scanout
  checks in HV-018f/g.
  Measure entry, first use and re-entry of deferred controls in Sample Edit,
  Record and Play on device (HV-018e). Remeasure Locks mode against the historical
  243.52 ms baseline; the host invalidation regression does not establish device
  latency. Retain encoder/touch bursts, loaded rendering and physical acceptance.
- **Compiler/placement experiments:** measure remaining filter-helper
  code/table placement separately. Prefer named WaveX
  functions to mangled-name linker rules. Check cold `TriggerGroup`/`ApplyTransport` callers before
  reclaiming their ITCM space. Keep startup-used `memcpy`/`memset` out of
  ITCM and audit all first uses before relocating library code. Inspect the linked
  ELF, preserve startup ordering and verify the 64 KiB ITCM limit in normal and
  diagnostic configurations; annotations alone do not establish placement.
  The independent `69aa1f6` candidate remains unmerged and unmeasured here.
  Keep `-O2` as the accepted reference; global `-O3` was rejected. Any LTO revisit
  first needs a dependable hot-code placement contract and renewed startup,
  weak-HAL and memory-budget audits; the measured target-only trial regressed.
  Establish a valid callback workload before relocating remaining large-angle
  range-reduction helpers/tables; normal filter arguments do not exercise them.
  Do not move unmeasured transitive callees with a retained math wrapper/kernel.
  A persistent bootloader-SRAM alternative requires an image below 480 KiB,
  D1/D2/D3 headroom, matched streaming/voice soak and flash/boot/DWT evidence.
- **Exponential preparation:** measure the remaining moving-exponent cost before
  adding a shared one-octave `2^x` table beyond the existing libm implementation.
  Keep table and code-placement trials separate. A WaveX table must use the
  existing CMSIS interpolation kernel, explicit startup initialization,
  finite/range handling and exact unity; measure numerical/pitch error and DWT
  cost before adoption. Isolate cutoff/pitch lock mapping cost and image-layout
  effects before retrying a cache or introducing foreground-prepared Pattern
  data; keep callback Pattern ownership and lookup memory explicit. Sine LFOs, fades and integer note ratios are already tabulated.
  Filter tuning above 12 kHz and saturation tables need independent
  response/stability/listening checks.
- **Callback measurement:** use matched profiling images with observed threshold
  counts, consecutive over-budget runs and explicit missing-window counts; retain
  outer mean/maximum comparisons. Repeat or interleave controls before attributing
  rare maxima to a change. Exercise the candidate's actual path (full zone/layer
  pressure, disabled LFOs or large-angle math where relevant), then qualify the
  complete mixed-channel workload. Inner counts do not close the independent
  output-continuity or full capacity/soak gates in HV-019. Remediate the measured
  partial-block output faults, then repeat the independent SSL probe and normal
  mix/listening checks ([physical evidence](callback-performance-log.md#2026-09-28--independent-ssl-output-capture-and-partial-block-faults)).
  Synchronize SAI/IRQ traces to distinguish consumed stale prefixes from other
  downstream corruption; zero SD underruns does not close this requirement.
- **Event/link attribution:** use corrected exclusive stage/IRQ records to
  isolate burst admission, live-snapshot and repeated sub-block render/modulation
  costs before moving preparation out of the callback. Separate invariant
  preparation from sources that advance each slice; once-per-block matrix
  evaluation changes destination values and LFO-rate feedback. Consider a compact
  prepared-map summary and an SDRAM-versus-SRAM source experiment after isolating
  instruction-fetch costs. Narrow the remaining pre-callback dispatch outliers:
  per-IRQ overlap currently starts at callback entry and cannot attribute
  earlier preemption or masked event-to-IRQ latency. Investigate UART queue-full
  bursts and repeated polling; coalesce replaceable telemetry where justified.
  Rejected enqueue attempts are not automatically lost musical events.
  Narrow intermittent USB debug-console input drops while a command line is
  held; preserve borrowed argument lifetime when changing reader release timing.
- **Retained callback bundle validation:** follow the accepted
  [optimization notes](callback-optimization-notes.md). The user accepts the
  81.62% / 80.93% peaks for continuation; further optimization is deferred.
  Complete longer/mixed-channel capacity and soak, independent output and normal
  mix/listening in [HV-019](hardware-validation.md#hv-019--note-group-allocation-policy).
  Investigate the original unreproduced SRAM/debugger fault and earlier partial-block
  output findings. Preserve startup/alias/unwind/cache audits, all three build
  configurations, memory caps, event ordering and exact-image qualification.
- **Bank storage latency:** isolate the 5.107388 s Bank New foreground step
  recorded in [HV-016](hardware-validation.md#hv-016--bank-sd-transactions).
  The HIL timeout/cleanup interaction explains the ensuing 41 dropped console
  bytes; longer diagnostic waits do not resolve storage/control latency.
- **Backend upgrade planning:** retain the [RT1170 plan](rt1170-migration.md),
  including the proposed M4 link/storage service after an M7-only audio baseline.
  Resolve shared-memory/cache handoffs, SD-stall command latency and bus contention.
  Planning does not authorize a port or hardware purchase.
- **Platform maintenance:** pin ESP-IDF to a 5.5 tag and run SD/panel checks;
  treat IDF 6 as a separate spike. Reduce overlapping ESP32 ownership as related
  modules change.

#### Faster UART qualification

Complete the browser progress-burst and terminal-load acceptance in
[HV-034](hardware-validation.md#hv-034--frontend-note-browser-and-load-recovery).
Repeat the previously failing repeated-load workload on the final paired images. The [4/3 Mbaud low-slew trials](hardware-validation.md#faster-uart-with-low-tx-slew-2026-09-25)
passed recorder-shaped SD write/readback; the browser gate remains open at all
three tested rates. The selected 4 Mbaud default retains low TX slew.
Repeat matched controls, loaded recording, peer recovery and long-soak checks;
keep the SD-protective TX slew setting in the qualification matrix.

#### SPI-link revival requires hardware verification

UART remains production transport. The authorized [hybrid design](features/hybrid-inter-mcu-link.md)
keeps controls/confirmations on UART while evaluating SPI data/telemetry;
implementation and session recovery remain open.

Before adoption, investigate SD-write failures under combined SPI activity;
measure acknowledged-control latency, empty-frame/padding overhead and queue
backpressure. Scope receiver timing and repeat/soak the working mode/drive
combination before increasing the clock. Short passing trials do not establish
signal integrity or stability. Define CRC-rejection retry and stuck-READY/peer
reboot recovery; resolve exclusive SPI DMA ownership before Stage B CV sharing.
Use [SPI notes](spi-notes.md#verification-and-remaining-gates) for evidence and
[flashing](flashing.md#uartspi-comparison) for reversible comparison/rollback.

#### Streaming CRC recovery

Bound SD CRC recovery so the foreground cannot stall beyond the audio ring's
coverage: choose pause/recover, abort or additional prebuffer. Fault-inject the
choice and measure ring low-water and service latency. Verify the absolute retry cursor for trimmed regions/loops under injected
read failures at HV-023 before claiming recovery acceptance.

### Memory and image size

- Validate the foreground WXI SDRAM reservation through cold boot, Instrument
  save/load, Bank and Project workflows (HV-016k). Use current map files for
  headroom, not old SRAM percentages.
- Restore the default `-O0` SRAM-debug profile's build: baseline `297e0b2`
  overflows SRAM, D2 and DTCM; moving the WXI document reduces DTCM use but
  does not close this limit (HV-016k). Evaluate `-Og` or explicit placement
  before assuming debugger-loaded ITCM/DTCM works.
- Consider gating USB CDC logging only after field logging through the UART
  bridge is confirmed. Removing unused USB host IRQ linkage requires a justified
  libDaisy submodule change.

### UI and frontend maintenance

#### 8-inch display bring-up

- [ ] Investigate font sizes and vertical layout on the 1280×800 panel.
  The display adds 80 pixels of height. Evaluate content space below the
  title/status bar, page tabs and soft-buttons on the real panel.
- [ ] Check the UI v2 chrome on the panel: seven header tab chips beside the
  Settings/Diagnostics titles, the context line yielding to a status pill,
  softkey role colours under RGB565, and the Graphite palette's contrast.
- Move the Instrument and Play tab bars into the header
  (`tabGroupCreate(parent, TabBar::Header)`) once eight stage chips fit beside
  their context line; compare page-entry RENDER cost before and after.
- [ ] Visual pass over the UI v2 pages not yet captured on the panel: Pad Map,
  Key Map, the name sheet, Record while armed/capturing, Diagnostics' Daisy
  and Link tables (the mono FORMAT column is the likeliest overflow), the
  Sample Edit marker tags with a sample loaded, and every Settings tab other
  than MIDI. Main Menu, Project, Polyphony, Mixer, Sequencer, Diagnostics
  (ESP32 tab), Browse, Edit (empty), Record (idle), Settings/MIDI and Global
  LFO were captured through `scripts/esp32_screenshot.py` on 2026-09-23; the
  defects that showed (short value tiles, Sequencer row labels, Record source
  labels and meter zone, Settings title wrapping and hint overlap, Global LFO
  segment and text overlap, Browse detail overflow) were fixed and need a
  re-capture. Touch feel and RGB565 contrast still need eyes on the panel.
- Project shows level and mute for the selected Track only; the other fifteen
  cards need a bulk mute/level readback (no such message exists) before their
  chips can be honest. The Mixer's Master strip has no meter for the same
  reason (`MixMetersMessage` carries no master slot).
- Pad Map has no TRIGGER (one-shot/gate) control because `InstPadState`
  carries no trigger mode; add the field before drawing the mock's control.
- `ui_theme.h` still carries the pre-v2 page geometry macros
  (`UI_SEQ_*`, `UI_MIX_*`, `UI_RECORD_*`, `UI_PROJECT_FILE_*`, `UI_SLOT_*`,
  `UI_SONG_*`, `UI_GLOBAL_LFO_STATUS_Y`); remove them once no page reads them.
- Sequencer: `transport()` gates Stop on `model_.AllReady()` while the old
  force-stop only needed `settings_.valid`; with force-stop folded into the
  transport key, a row invalidated mid-playback can refuse Stop for a tick.
- If ten-contact support is adopted, add a GT9271-capable read path; the current
  GT911 driver rejects reports above five.

### Samples, instruments, and browsing

- Reproduce non-frame-aligned WAV data artifacts with a minimal fixture; identify
  the parser/stream fault before changing offsets.
- Define reference-aware rename/delete/reorder behavior and protocol.
- **Instrument "save with samples" progress:** the copy reports only its final
  outcome through `MSG_INST_ZONE_SYNC`, so a multi-megabyte save looks busy
  with no progress until it finishes. Save duration has not been measured: the
  whole four-test HIL file, including a 2.7 MB copy, ran in 5.85 s (HV-036).
  Not urgent while the frontend has no control for the flag. Revisit when that
  control is built, or if 036c measures saves long enough to need a progress
  bar. Options: reuse `MSG_INST_STATUS` progress fields, or add bytes copied
  to the zone-sync reply.
- **Wavetable source, after 2.5:** follow [oscillator-sources.md](features/oscillator-sources.md).
  Resolve import metadata, cycle/frame limits, interpolation/anti-aliasing,
  modulation, saved chunks, RAM admission and DWT budget before scheduling.
- **Oscillator sync/FM, after 2.5:** decide master/slave direction, hard/soft
  sample sync, frequency/phase modulation, routing/depth/feedback, alias control,
  source compatibility, persistence and callback budget.
- **Waveform extensions:** define playback/context support for reverse playback
  and Track/Zone-specific cursors.

### Hardware, diagnostics, and logging

- Fold legacy UART/Daisy logging into the module table incrementally; choose the
  release ceiling from field-diagnostics needs. Measure backend link counter
  cost before changing its release/build-profile policy.
- **Filter quality, unscheduled:** use the [VA filter notes](features/virtual-analog-filters.md)
  to listen to the [nonlinear-loop host comparisons](features/virtual-analog-filters.md#ssm2044-notes-and-runnable-comparison)
  and characterize sweep artifacts, aliasing and nonlinear ladder approximation
  error before comparing control smoothing, SVF-input ADAA or a bounded
  device solve. SSM2044 circuit calibration remains a separate model task.
  Adoption needs matched DWT/full-load and listening evidence;
  the existing capacity checkpoint remains open. Evaluate circuit-derived
  self-oscillation/drive and the user-proposed quality/polyphony exchange through
  measured DSP reservations in the whole-group allocator; four expensive mono
  voices is an experiment, not an accepted capacity limit. Korg35/diode-ladder candidates
  still require a separate design and measured capacity. Share inactive
  topology storage only if additional implementations justify it.
- Verify Diagnostics with a populated Pool and Sample IDs above 255; the wire
  entry, backend copy and table formatter already retain the 16-bit ID.
  Audit active-voice/round-trip and MIDI/drop telemetry for remaining gaps before
  adding protocol fields. Recheck audition ACK routing so legitimate messages
  do not increment the Link tab's `unknown` count.
- Resolve dormant SPI pin reservation versus panel use only with the transport
  decision. Pin assignments and flags stay exclusively in the shared config.

## Phase 3 — Analog voice board (deferred)

Implementation remains deferred until after the other phases. The 2026-09-24
hardware target is an AD1938 codec (confirmed 2026-09-25; eight mono outputs,
two mono inputs from one stereo ADC pair) and four volatile-only MCP48CVB28 SPI
CV DACs (32 CV channels, expandable to six to eight devices); see
[the target clarification](features/analog-voice-board.md) and
[architecture §3.1.1](architecture.md). The AD1938 targets VisionSOM-RT1176 SAI1;
resolve the VisionSOM SD interface. Analog parts are likely SSI2140 (VCF) and
SSI2190 (DAC-driven level and pan). AD1938
and MCP48CVB28 use SPI control; PCA9956B is the frontend I2C LED driver. Resolve
clocking, final CV allocation and connectivity before implementation.
Keep both build configurations viable; then prove audio channel/slot order,
wire `TdmVoiceSink` and `Mcp48Backend`, calibrate every voice and scope CV timing.

**Gate:** eight analog voices under sequencer control; calibration survives a
power cycle; CV updates arrive within one control tick.

## Related

- [Architecture](architecture.md) — system ownership and real-time constraints.
- [UI architecture](ui-architecture.md) — navigation and page lifecycle.
- [Hardware validation](hardware-validation.md) — bench procedures and results.
- [Changelog](../CHANGELOG.md) — completed work.
