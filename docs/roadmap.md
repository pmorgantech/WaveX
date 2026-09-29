# WaveX Implementation Roadmap

**Status:** Canonical implementation order. **Current phase:** Phase 2.
**Last updated:** 2026-09-27.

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
3. Complete panel integration and MIDI synchronization below.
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
Add bulk render assignment replacement, slicing and offline mangling.
Use the central protocol reservations and CMSIS-DSP where appropriate.

Extend [EII preparation](features/offline-sample-editing.md#eii-preparation-as-built-groundwork-2026-09-28)
with 27.7/22.05 kHz capture filtering/rate conversion, preserving rate identity,
root tuning and remapped markers. Validate native-rate preparation, tagging,
listening, recovery and render timing at HV-043.

**Held-sample playback — explicitly backlogged by the user, 2026-09-28.**
Keep the live callback unchanged for preparation work. Before activating the
prepared tag, design immutable per-source playback settings and use the existing
fractional accumulator at fixed 48 kHz; do not decode mu-law per output sample.
Compare a host-grid hold with fractional-edge reconstruction, including stereo,
both oscillators, loops, high-pitch event bounds and streamed audition parity.
Select interpolation/hold outside the sample loop where possible; account for
code duplication, ITCM and state size as well as arithmetic. Adoption requires
matched baseline/candidate DWT measurements and full-load/output-continuity
acceptance, including ordinary untagged playback. Pre/post filters, optional
saturation and complete offline prints remain separate work in the
[playback model](features/vintage-sampler-math.md). No runtime capacity gate is
closed by the offline preparation tests.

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

Finish reference consistency checks against live transport/parameter behavior
across platform and feature guides. Preserve the distinction between host
coverage and hardware evidence (principles 13 and 15).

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
- **Callback preparation experiments (after concrete placement):**
  1. Isolate remaining held-key fallback placement and planner work only with
     a new measured hypothesis; the [shared admission helper](callback-performance-log.md#2026-09-28--shared-concrete-admission-helper-rejected)
     regresses, and the [incremental slot-count trial](callback-performance-log.md#2026-09-28--incremental-admission-slot-count-rejected)
     leaves threshold frequency unchanged. Preserve the ITCM budget and unrelated code/data placement.
     The [ordinary-batch controlled relocation](callback-performance-log.md#2026-09-28--address-controlled-ordinary-live-batch-placement)
     does not establish a production headroom gain.
     Use the scheduler/exchange/publication scopes to isolate remaining
     transport/burst work. The bounded recording/held-key combination repeats
     near 82% peaks; use the [coarser burst attribution](callback-performance-log.md#coarser-diagnostic-scopes)
     to narrow residual admission work. Evaluate matched on-chip SRAM placement
     outside the DMA region, with startup/cache and linked-address audits.
     The two-body live-batch D2 trial leaves mean cost essentially unchanged
     and does not establish a useful peak gain. The incremental sort/voice-setup
     D2 helpers give a sub-80% short pair but reach 87.53% over ten minutes.
     The production-sized integrated candidate improves mean about 1.13% but
     remains above target. Five [debugger cycles per image](callback-performance-log.md#2026-09-29--debugger-sequence-control-and-sram-readback-repeat)
     do not reproduce the earlier fault; all SRAM readbacks match. Resolve the
     original failure and qualify
     longer load/output behavior before adoption; short maxima alone do not
     establish the target margin.
     Per-layer validated snapshots and shared cross-voice exponent memoization
     also fail to improve whole-callback timing. Keep the existing validator;
     the per-batch owned group cache reaches 83.9–84.9% peaks without a mean
     gain. Integrated exact-frame arithmetic fails to repeat its under-80%
     first peak, and their combination also remains above target without a
     mean gain. The
     byte-controlled sample-memory A/B reduces mean only 0.54% and retains
     86.6–86.9% peaks; require a broader measured benefit and explicit source
     ownership before introducing a production sample cache.
     Skipping secondary-source reset and retaining private exponent memos
     across retriggers also fail to establish a useful peak gain; both trials
     are restored. The integrated runtime-helper trial reduces mean about
     0.61% but reaches 85.68% on repeat. Preserve its startup/shared-object and
     unwind constraints; evaluate combinations only after independent timing.
     Specialized Mono/stereo rendering lowers short-run mean about 0.73% but
     reaches 86.37% over ten minutes (seven >=80% callbacks / 600,000).
     The [longer focused capture](callback-performance-log.md#2026-09-29--longer-focused-burst-attribution)
     repeats admission-heavy live/sequencer collisions (19/35 admissions,
     12/16 starts), with no IRQ overlap in the selected >=80% records.
     The held-key free-slot bitmap also regresses mean about 1.07%; preserve
     the original scans. Immutable held-policy reuse also leaves mean unchanged
     and peaks near 90%; its original lookup is restored. The group/render/runtime combination lowers mean about 1.27% but reaches
     81.93% on repeat. Reusing private validation proof raises mean about 0.44% versus the
     group-cache pair. Its combination still reaches 83.87%; finish the
     address-matched next-layer prefetch check before spending the render specialization's additional 4.2 KiB of ITCM.
     Preserve batch boundaries unless release/control/identity semantics are
     explicitly modeled and verified. The
     matched two-body ITCM relocation still reaches 94.18% with only a 0.03%
     mean change; require new evidence before spending that ITCM budget. Starting the
     render loop at its active offset regresses mean about 5%; retain the
     original loop unless a new generated-code hypothesis justifies a revisit.
     Tiny helper inlining, native working masks and dense active-group scans
     did not establish repeatable peak gains; require a different measured
     hypothesis before revisiting them independently. Exact frame arithmetic
     without record growth repeats near 81.4–81.9%; its dense-group combination
     fails to repeat a near-target peak. Use fresh/interleaved controls before
     adoption, and isolate remaining voice setup with focused burst scopes.
     Remeasure after integration onto newer develop,
     then qualify longer load and independent output continuity. Keep the
     post-step handoff boundary and include rare event collisions. Preserve
     admission order, stealing/choke
     policy, rejection invariants and identities.
     Bound expected envelope savings using the [controlled prepared-view evidence](callback-performance-log.md#2026-09-28--handoff-focused-capture-and-controlled-prepared-dsp-trial)
     before widening trigger records or adding borrowed DSP views.
     Keep handoff-selected records as well as total peaks, balance reboot/repeat
     history and use address/byte-matched controls where practical. Correlate
     exact callbacks/windows before attributing outer/inner timing differences.
     Require a demonstrated benefit before another compact snapshot rewrite or
     prepared-view layout; no borrowed pointer may survive in Voice state.
     Establish a measured admission path, then prepare envelope rates, LFO
     constants and filter coefficients in the foreground where lock/live-edit
     ownership permits. Revisit source-fade
     frame preparation only after the record split avoids the measured record
     growth/mean regression, with ordinary and fade-enabled comparisons. Qualify full-ledger
     Mono pressure separately if revisiting admission capacity checks; preserve
     changes made by earlier admissions within a batch.
  2. Revisit custom exponential/sine mappings only with a new candidate
     justified against the recorded polynomial trials and interpolation-table
     preflights; preserve the existing numerical bounds.
     Require numerical/range/exact-unity, pitch/response/stability, listening and
     DWT comparisons; neither polynomial accuracy nor a speed gain is assumed.
  Preserve sample-rate/tempo changes, exact event offsets and per-slice source
  advancement and destination evaluation in any remaining preparation work.
  Preserve the 64 KiB static DTCM cap reserved against stack growth when
  evaluating remaining state layout. Keep each candidate independently buildable
  and compare matched detail-OFF
  images before retaining it; use detailed attribution only to narrow a cause.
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
  to characterize sweep artifacts, aliasing and nonlinear ladder approximation
  error before comparing control smoothing, SVF-input ADAA or a bounded
  nonlinear solve. Adoption needs matched DWT/full-load and listening evidence;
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
