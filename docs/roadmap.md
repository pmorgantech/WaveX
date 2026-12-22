# WaveX Implementation Roadmap

**Status:** Canonical implementation order. **Current phase:** Phase 2.
**Last updated:** 2026-12-11.

This document tracks remaining implementation, open decisions and phase gates.
Completed work belongs in [CHANGELOG.md](../CHANGELOG.md) and git history;
bench procedures and results belong in [hardware-validation.md](hardware-validation.md).
Code-complete features stay open there until their physical checks pass.

**Active re-architecture:** the [Voice / Preset roadmap](voice-preset-roadmap.md)
(2026-10-08) replaces the Instrument model with Sample → Voice → Preset → Track.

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
- [Link and callback efficiency audit](#link-and-callback-efficiency-audit--2026-12-05)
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

**Current, 2026-12-10:** the combined eight-Mono workload (MIDI expression
and bursts, arp, live lock recording, internal recording, looped crossfade,
SD audition, Pattern I/O) on the one-oscillator architecture passed ten-minute
gate runs. The ladder peak was **61.93% (STAY)** and the SVF peak **58.45%
(COMFORTABLE)**, with no block at 70% or above. `DEADLINE` saw the whole
interrupt peak at 63.3% with nothing missed. The figures below predate the
late-September remediation and the removal of the second oscillator
(2026-10-09). See
[callback-performance-log.md](callback-performance-log.md#combined-2c-capacity-gate--2026-12-10).
Still open: the one-hour soak and physical listening at this load, and active
USB import (HV-042) running alongside it.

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
  channel formats, one oscillator per voice, modulation, locks, live edits,
  streaming and file operations.
- Repeat the full channel-budget one-hour soak after the admission change,
  including stereo and Mono mixes. Complete physical MIDI and panel-controlled
  filter/gain checks; both output/CV configurations must compile.
- Keep default-disabled DSP comparisons separate from production evidence.
  A voice-count change or backend port needs its own measured decision.
- Finish the remaining raw-DSP physical/stage checks and the 48-frame one-hour
  soak in [HV-051](hardware-validation.md#hv-051--isolated-raw-dsp-and-subsystem-add-back).
  Extend component attribution to full production message handlers, note
  admission/live edits and WAV decoding/ring refill. Preserve the fixed sounding
  fixture when isolating control work and compare matched firmware images.
  Measure frontend console/UART admission under bursts, distinguishing sender
  queue overflow from receiver faults and audio deadline misses. Keep the
  control cadence fixed for component attribution. Extend the separate
  block/control-rate comparison in HV-051f to production only after its fixed
  frame limits and control/timebase assumptions are qualified. Resolve integrated
  callback/driver costs before changing DSP
  algorithms or the backend.

### 2.S — Sequencer out of the audio callback

**Decision, 2026-12-11 (user):** move the sequencer's control logic out of the
audio callback. This supersedes the 2026-12-09 deferral of the main-loop
Pattern-op option in the
[2026-12-08 review](#review-of-the-areas-the-first-pass-skipped--2026-12-08).
Reference: Drumboy Pro (open source, STM32H723) runs its sequencer in a timer
interrupt below audio priority, and its audio block only copies in hits that
are already prepared ([comparison](#drumboy-pro-comparison--2026-12-11)).

**Design (S0, done 2026-12-11):** [sequencer context](features/sequencer-context.md).
A PendSV handler at priority 7, pended by the callback as it exits, owns the
transport, scheduler, Patterns, arp generation, recorder and gate timing. It
prepares the next block as a bounded list of frame-offset operations
(Trigger, Release, End lane, Cut, Mixer recall). The callback applies them in
frame order. Preset resolution, admission, materialization, parameter locks
and round-robin stay in the callback, because they need the voices' state at
that frame; sound and voice allocation do not change. Transport and edits take
effect one block (1 ms) later. MIDI clock in and out are compensated. Live
notes keep their current latency. Total CPU does not fall, so the
[callback-headroom gate](performance_monitoring.md#callback-headroom-gate)
now takes its band from callback + context cycles per period and fails on any
late block. On the RT1170 the same context is the natural candidate for the
M4 core ([migration plan](rt1170-migration.md)).

Stages, one verified commit each:

1. **S1: baseline.** On the detail image and the combined 2.C workload,
   record in the [callback log](callback-performance-log.md) the cycles of
   every stage that moves (`SeqCommands`, `SeqTick`, `SeqExchange`,
   `SeqPublish`, `ArpGenerate`, `SeqSort`, gate preparation, the live-input
   observer), and of those that stay (`MapRefresh`, `SeqResolve`, `SeqLocks`,
   admission). Also measure the clear-burst and live-record row copies, which
   are still unmeasured. Record current D2 SRAM usage.
   *Done 2026-12-11* ([callback log](callback-performance-log.md#sequencer-context-baseline-2s-s1--2026-12-11)).
2. **S2: context skeleton.** Add the PendSV handler, its counters (normal
   images, console verb, `DiagPushMessage`), the empty prepared-block ring and
   the feedback queue. There is no behaviour change; measure the overhead.
   *Done 2026-12-12* ([callback log](callback-performance-log.md#sequencer-context-skeleton-2s-s2--2026-12-12)).
   On the 2.C ladder workload the skeleton adds 2.7k cycles per block on the
   mean (+0.57%). One window peaked at 66.35% with no zone standing out; the
   others stay at or below 62.86% (S1: 62.26%). The context runs at most 4.2k
   cycles, nothing is late or skipped, and the gate band (callback + context)
   is 66.80%, STAY.
**Staging decision, 2026-12-12 (user): refactor first, flip last.** Arp
generation reads the scheduler and the live recorder writes the pending
Pattern, both from the callback. Moving the transport to PendSV before them
(the original S3) would race with both until S4. So S3 and S4 restructure the
code into the context's prepared-block form while the callback still runs the
context synchronously, and S5 alone moves it to PendSV.

3. **S3: transport, Patterns and gates as operations.** Command drain,
   Pattern ops, exchange, commits, Song changes, readback, capture, playhead,
   the scheduler tick, tempo follower and clock out become context state,
   because they share `SeqTransport`. Gate ends, lane ends, cleanup and
   mixer-recall timing become operations. The callback calls the context's
   `Run()` itself after `BlockEnd`, instead of pending PendSV, so L = 1 and
   the one-block-later edits are in effect but still single-threaded. Add the
   MIDI clock in/out compensation and start the host differential test (the
   old and new paths must produce identical trigger frames, layer parameters
   and gate ends). Budget the context for the 16-Track clear burst measured in
   S1: about 100k cycles in the drain plus 118k in the commit, in separate
   blocks.
   *Done 2026-12-12* ([callback log](callback-performance-log.md#sequencer-operations-context-synchronous-2s-s3--2026-12-12)).
   The host differential test matches the legacy derivation over 5,600
   blocks. Melodic gates stay per voice, fed by the block's timebase, because
   gated notes on one lane can overlap; per-lane handles remain for the arp
   in S4. On the 2.C ladder workload the callback alone is 2.7k cycles
   cheaper, and the synchronous context adds about 18.8k per block from QSPI.
   Callback + context peaks at 65.70%, STAY. Memory against the S2 profiling
   image: ITCM −5,360 B, QSPI +9,560 B, D2 +5,440 B, AXI +248 B.
   **Clear burst:** about 130k cycles of context per burst. In 1 of 80
   bursts, the drain and the commit fell in the same block: a 238,832-cycle
   run. Legacy did the same inside the callback. S5 must bound that run (for
   example, by deferring the commit after a heavy drain) before the gate,
   which fails on any late block. The SRAM debug image no longer links
   (see [Memory and image size](#memory-and-image-size)).
4. **S4: arp and live recording.** Arp generation and lifetimes (handles),
   the recorder and live erase become context state. Live input, overflow
   releases, admission results and Track stops reach them through the
   feedback queue. After S4 the callback touches the context only through
   the ring, the feedback queue and the map-info mailbox.
5. **S5: flip and gate.** Run the context from PendSV. Then the differential
   test over recorded workloads, HV-005 sample-offset timing, MIDI clock
   alignment against the current image, the full 2.C combined workload under
   the callback + context gate, and the one-hour soak.

S2–S4 must each leave the sample-offset timing of sequenced events unchanged,
and each re-runs the 2.C workload before its commit.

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

**Gate (2.P):** from the panel alone, jump to Voice, change cutoff with a
pot and hear it, latch Shift and fire a shifted softkey, then BACK out, with
correct LEDs throughout. DIN/USB MIDI notes sound; host and HIL tests pass.

**Phase gate:** program and perform a four-Track pattern with swing from the
panel; remain MIDI-clock-synced to a DAW for ten minutes without audible drift.

## Phase 2.5 — Sampler instrument layer

Continue from the [Track/Voice/Bank model](features/track-and-patch-model.md),
subject to the callback checkpoint:

1. **Polyphony validation (HV-019).** Complete audible-steal/retrigger,
   physical MIDI latency and extended final-image pressure checks. The short
   Mono-fallback screen reached 69.5417%, leaving little room below the
   continuation threshold. Per-pad policy refinements remain proposed; see the
   [allocation model](features/project-menu-and-voice-model.md#voice-and-kit-allocation-policy).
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
   Identify the origin and recurrence of the reader-confirmed FAT/directory
   corruption (HV-001l). Extend repeated-write coverage in the normal locations:
   Voice/Pattern saves with simple, spaced and HIL-generated names, idle and
   while playing; verify clean metadata after reboot and trace the first bad
   metadata write if damage returns. Preserve the raw pre-repair image and
   root/fresh-directory controls. The user's
   [2026-10-11 exception](branch-integration-20261011.md) permits local branch
   integration while storage-origin and loaded-write work remains open;
   physical and release acceptance remain deferred.
   Complete arpeggiator physical MIDI-clock alignment, generated
   note recording, persistence and pressure checks (HV-031). Add admission-controlled concurrent
   streamed voices; the current SD/ring path is singleton-only.
5. **Voice browsing acceptance.** Validate tag editing, saved WXI filtering,
   pagination, visible Browse navigation from every editor tab and storage-error
   recovery in [HV-033](hardware-validation.md#hv-033--voice-tags-and-filtering).
   Complete resident playable-preview acceptance in
   [HV-052](hardware-validation.md#hv-052--playable-resident-voice-preview), including
   physical Audition softkey, held-note cancellation and loaded timing.
   Add cancellable card-file staging for scroll-and-try WXV/SFZ preview with
   preserved original sound/unsaved edits and unchanged Track routing/mix/notes;
   this remains separate from confirmed import and subject to capacity/storage gates.

6. **Sample-map authoring acceptance.** Complete no-Shift touch/encoder/keypad,
   ordered selection across Pool pages, stopped/failed batch feedback, map-mode
   conversion, WXI/Project recall and listening checks in
   [HV-047](hardware-validation.md#hv-047--sample-map-authoring-without-shift).
   Include Memory → Play on keys / To Voice, direct From card assignment and
   New drum kit / Fill pads shortcut acceptance (HV-047 step 6).
   (The oscillator-2 part of this item is void: Stage 1 of the Voice/Preset roadmap removed the second oscillator.) Add multiple-file/folder card selection and useful
   pitch/root suggestions without conflating import with assignment.

7. **Project Instrument Pool migration (authorized 2026-10-05) — superseded
   2026-10-08** by the [Voice / Preset re-architecture](voice-preset-roadmap.md)
   on `feature/voice-preset`. Do not start the remaining steps below; the
   re-architecture reuses the Pool infrastructure that already landed and
   re-scopes HV-048 as its stages land. Original plan, for reference: follow
   [architecture §5.3](architecture.md#53-musical-ownership-hierarchy-target-design-revised-2026-10-08)
   on `feature/instrument-pool`, in independently buildable steps:
   - Add centralized identity-addressed commands and round-trip coverage before
     exposing Pool selection and editing in the frontend. Track playback consumes
     prepared snapshots; linked editing and Duplicate retain independent Track policy.
   - Recover direct-SWD `-Og`/`-O2` build headroom without relaxing linked heap,
     stack or SD/AXI constraints; keep `-Os` functional checks separate from
     production timing acceptance. On 2026-10-06 the default `daisy-debug-build`
     image already failed its "AXI heap reserve must remain >= 16 KiB" link check
     at `3ee0632a` (SRAM 483,544 of 480 KB); moving Voice undo points to
     SDRAM reduced that to 477,912 bytes, still short of the reserve.
   - Qualify Project 2.1 save/load (and 2.0 reads), unassigned/shared Voice retention,
     missing-dependency rollback and test-card replacement of incompatible Projects
     in [HV-048](hardware-validation.md#hv-048--voice-pool-and-project-20).
   - Expose Project Voices / Files / Banks / New, separate editor selection,
     the Voice's Sample map, direct Pool assignment and explicit Assign/Unassign.
     Keep quick sample-to-sound creation explicit. Add multiple/folder sample import
     and ordered assignment to pads without a scratch Track.
   - Add bounded Voice audition without borrowing a Track, then qualify
     linked editing, unassign/reassign, Project reboot/recovery and the full
     16-pad/multisample flow. Sample-only import physical acceptance is
     [HV-046](hardware-validation.md#hv-046--sample-pool-import-without-track-assignment).
   - **Numbered Pool slots and Bank import.** Remaining steps of the
     [slot, Bank and Program Change decisions](architecture.md#numbered-pool-slots-bank-load-and-program-change-decided-2026-10-06)
     (rationale in the [groovebox survey](research/groovebox-sound-organization.md)
     and the [sounds, sets and memory study](research/sounds-sets-memory.md)):
     1. **Pool slot view (UI v3).** The Sounds page is in, as documented in
        [ui-architecture.md § Sounds](ui-architecture.md#sounds-ui-v3-2026-10-07);
        backend and wire commands are in
        ([`MSG_POOL_*`](features/inter-mcu-protocol.md#voice-pool-slot-commands),
        protocol 14), as is Import... into an empty slot from a WXI, SFZ or
        one Bank slot (protocol 15); panel acceptance is HV-048 step 8.
     2. **Project Load: preflight, confirm, replace (decided 2026-10-07).**
        Load currently stages a complete candidate set beside the live one, so
        at 128 slots it needs room for both. Preflight the new Project against
        memory as if the current set were released (explicit pins and unsaved
        takes stay) and refuse with a size report if it will not fit. After the
        unsaved-work confirmation, stop all Tracks, release the current set and
        load the new one. A late card or decode failure leaves the failed
        Voices empty and the Project dirty; HV-048 step 4's full-rollback
        criterion changes when this lands.
     Open concerns, unmeasured: Project and Bank candidates each stage a full
     546 KiB Pool from the sample arena, and whole-Pool copies at commit move
     the same amount in the foreground; Replace selected slots keeps the old
     and new samples of those slots resident together until commit; full-Bank
     load time and foreground stalls; a dense Bank can exceed the 1,024
     distinct-sample limit or the 60 MiB arena and will be refused. Every
     Bank document read rescans the whole Bank index, and Replace complete set
     reads each document twice (probe, then load), so a full Bank costs 256
     index scans (about 5 million host pumps in the 128-slot test); see
     *Bank load optimization* in the backlog.

**Gate:** import a card sample without changing any Track, create and audition
an unassigned Voice, then assign it explicitly and hear it on the Keys; build and
save a 16-pad kit and a multisampled keyboard Voice; load a full Bank into
the Pool and switch a Track's slot with MIDI Program Change; record a chord progression and arp over a
p-locked drum pattern; complete a one-hour zero-underrun soak with both
oscillators active at `WAVEX_NUM_VOICE_INSTANCES`.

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
3. Validate the 27,778 Hz EII conversion at HV-043: listening, keyboard audition,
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
5. Validate EII and DSS-1 playback at HV-043j/HV-043k: next-note selection,
   Revert and .wxv/Project recall, listening (divisor-stepped pitch, EII
   images below the root, DSS-1 truncation at each resolution), and eight
   voices at the worst-case clock against the 70% gate. The EII note-to-N
   table, its S3528 code, the DSS-1 predivider law and its sample number
   format are assumed; record any hardware evidence that settles them.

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

### Vintage sampler accuracy — 2026-12-10

A host harness built against the real capture code and a replica of the DOC32 read path
compared the recipes with published specifications (Mirage musician's manual,
Emax service manual, MAME's ES5503 and Mirage drivers, ConvertWithMoss).
The user asked (2026-12-10) for all fixes, with accurate simulation as the
goal wherever the math allows, and for processing to land in a copy that can
be A/B'd against the original quickly. One stage, one verified commit, in this order:

1. **Mirage capture rate.** The manual's parameter 73 default is 34 µs
   (29,412 Hz), the DOC32 scan rate; the 30,000 Hz recipe made every root note
   skip a source frame about 574 times a second. Also exclude the code the
   hardware reserves as its end marker, so levels run −127..+127.
2. **Capture resampler precision.** The 128-phase table is used without
   interpolation; the resulting timing error limits the resampler to 70 dB SINAD at
   1 kHz and 50 dB at 10 kHz, below the 12-bit recipes' own floor. Interpolate
   between phases; record before/after harness results in
   [offline editing](features/offline-sample-editing.md).
3. **Modelled input filters, starting with the Mirage.** The hardware samples
   through a 24 dB/octave CEM3328 low-pass (at most 15 kHz) rather than a brick
   wall. Fold that response into the capture kernel as its continuous-time
   equivalent, so aliasing matches the hardware path.
4. **EII coding.** The open-source eii-emu (GPL-3.0, built from the
   service schematics), emu2utils' e2codec and ConvertWithMoss agree: 10 MHz/360
   = 27,777.8 Hz, and the AM6072 codes the prediction error of a leaky
   integrator (pole 50/51) in a closed loop, not the signal. The input passes
   an S3528 7th-order elliptic low-pass at 12.5 kHz while sampling. Adopt all
   three, with the level set from the largest per-sample step, as the
   hardware's slope limit requires.
5. **DSS-1 DAC resolution.** Add the 10/8/7/6-bit settings as recipes.
6. **Process into a copy with A/B.** Processing already produces a new Pool
   sample; keep both versions resident and swap between them with one key,
   instead of Undo discarding the result. Name results after source and recipe.
7. **DOC32 band-limited reconstruction.** The host-frame box aperture folds
   the DAC's ultrasonic images back into the audible band (−26 dB at 13.6 kHz
   for a 5 kHz tone). Replace it with band-limited steps; measure callback cost
   before and after. *Done in code 2026-12-10: fold-back at the measurement
   floor (−85 dB or lower); DTCM +5,184 B, D2 callback code +480 B.
   Measured 2026-12-11 on eight DOC32 voices: mean 33.1% → 46.4%, peak
   48.4% → 62.6% of the block budget (STAY, under the 70% gate); see the
   [callback log](callback-performance-log.md#doc32-band-limited-steps--2026-12-11).*
8. **Research.** *Done 2026-12-11*. Findings, source grades and links are in
   [hardware research](features/vintage-sampler-math.md#hardware-research--2026-12-11).
   - **Confirmed:** DOC32's 29,411.76 Hz scan rate. The stock OS enables 32
     oscillators.
   - **Corrected:**
     - The DSS-1 resolution setting is a live playback mask, and its input
       filter is a fixed 20 kHz.
     - The EII's S3528 is set from the sample's recorded rate, not the
       played pitch.
     - The Mirage NE570 compresses mic-mode input only; it has no expander.
     - The Emax E-chip is log-DPCM. ConvertWithMoss decodes it with the
       AM6072 law and a 0.9805 leak, close to the EII's 50/51.
   - **Legacy Save As EII path:** no current sender. The Save-a-copy softkey
     is disabled and points to Process, and no script or test sets
     `SAMPLE_FILE_FLAG_EII_PREPARE`. Retire it rather than migrate it.

Implementation stages from the research, in order. Capture fixes come first
because they are offline and cost no callback time. Cost estimates scale the
measured DOC32 step engine: about 166 cycles per voice per host frame, or
1.7% of the 10,000-cycle budget at 480 MHz / 48 kHz.

9. **Remove the legacy Save As EII path.** *Done 2026-12-12.* The user
   asked for removal with no legacy load. The file-copy EII bit, the
   `SAMPLE_META_EII_PREPARED` tag, its sidecar and Project bytes (now
   reserved zero; tagged files fail to load), `MuLaw::Prepare`, the
   `EiiResample` alias and the disabled Save-a-copy softkey are gone.
10. **Emax capture coding.** *Done 2026-12-12.* Closed-loop log-DPCM with
    the AM6072 law, leak 0.9805 and code gain 0.4375, truncated to the 12-bit
    DAC; RF5609 modelled as the S3528 elliptic prototype at 0.45 of the rate
    (assumed); all six 8 MHz/N rates as Process choices. The fitted constants
    and the cutoff ratio stay "inspired" pending a hardware dump.
11. **DSS-1 capture corrections.** *Done 2026-12-12.* Every DSS-1 recipe
    samples through the fixed 20 kHz low-pass (a 4-pole Butterworth, assumed),
    so 32, 24 and 16 kHz captures alias. The 48, 24 and 16 kHz rates are new
    Process choices. The resolution recipes already truncated. The modelled
    filter kernels now keep 16 taps of pre-ringing.
12. **Variable-clock playback modes, EII first.** *Done in code 2026-12-12;
    over budget: eight voices at about 1.5 edges per frame overrun the
    callback (see the [EII and DSS-1 screen](callback-performance-log.md#eii-and-dss-1-playback-screen--2026-12-12)).* Use EII: 10 MHz over the nearest integer divisor
    (stepped pitch), DOC32's step engine generalised to any clock with up to
    two edges per host frame, and a fixed S3528 elliptic per source at 0.45
    of the recorded rate, not tracking pitch. See
    [EII playback](features/vintage-sampler-math.md#eii-playback-as-built-2026-12-12).
    Measure eight EII voices against the 70% gate at HV-043j.
13. **DSS-1 playback mode.** *Done in code 2026-12-12; over budget: eight
    voices at 64 kHz peak at 89.1%.*
    Use DSS-1: 32 MHz over the nearest integer divisor, 64 Hz to 64 kHz (the
    predivider law is unknown, so this is an assumption), on the EII's step
    engine, with no reconstruction filter. The 12/10/8/7/6-bit truncation
    is part of the persisted playback value (4–8), so it needed no new .wxv
    field. It applies at the next note, not live: playback choices are baked
    into the prepared trigger and have no live path. See
    [DSS-1 playback](features/vintage-sampler-math.md#dss-1-playback-as-built-2026-12-12).
    Measure eight DSS-1 voices at the 64 kHz worst case against the 70% gate
    at HV-043k; if they cross it, plan an 8-tap step table or a voice cap.
    **Variable-clock cost (2026-12-12, capped 2026-12-13).** The screen
    shows that both modes cross the gate. Per edge they cost several times
    DOC32's 166 cycles: about 600 for EII and 430 for DSS-1. The user chose
    accurate rendering over a cheaper Held-plus-steps approximation (the
    listening A/B in `logs/listening-ab-20261213/`), so admission now caps
    these notes with a shared budget, `WAVEX_CLOCKED_VOICE_BUDGET`: two EII,
    three DSS-1, or one EII and one DSS-1 (see
    [voice model](features/voice-model.md#render-channel-reservation-and-mono-persistence)).
    **Measured 2026-12-19** (the DWT half of HV-043j/k): the Held baseline
    has risen to a 48.4% peak, so the budget was resized to 14 units of
    7,200 cycles, EII 7 and DSS-1 4. Two EII beside six Held voices peak at
    69.2%; four DSS-1 reached 71.0% and are no longer admitted (see the
    [cap screen](callback-performance-log.md#eii-and-dss-1-voice-cap-screen--2026-12-19)).
    Two EII sit 0.8% under the gate, so any callback growth needs a
    re-screen. Not screened: EII at its two-edge bound and the mixed
    EII + DSS-1 case. Profiling one edge (about 25k cycles to recover the
    fourth DSS-1) and a cheaper step remain open; a faster backend (RT1170)
    may lift the cap.
Stages 14 (Mirage paired oscillators) and 15 (Mirage mic-mode compressor
and input cutoff) were declined on 2026-12-12; the research for them stays in
[hardware research](features/vintage-sampler-math.md#hardware-research--2026-12-11).

**Not buildable without measurement.** These are recorded under
[Outstanding hardware verification](#outstanding-hardware-verification).

- **Emax playback mode.** Unknowns:
  - the E-chip's output rate;
  - its log table;
  - the leak's update rate;
  - volume being applied before integration.
- **Mirage per-voice demultiplex RC network** (430 Ω, 620 Ω, 15 nF).
  Simulate it before adding a pole to DOC32.
- **DSS-1 sample number format**, which sets the truncation bias.

Listening acceptance stays with HV-043h/HV-043i.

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
HV-038; full-Bank recovery and Voice portable saves remain in HV-016 and
HV-036. Resident Program Change acceptance is HV-048 step 7. The
2026-11-25 Daisy audit fixes passed their DWT and link checks; the rebind
silence and cut-frame recovery checks remain in HV-053. The SD downgrade check
is HV-054, deferred indefinitely: the bench has no CRC-prone card.

MIDI clock out repays dropped ticks at double rate, at most one bar (96
ticks; kept by decision 2026-11-26, so a longer stall leaves slaves behind
until the next Start/Continue). The double-rate catch-up has not been run
against a hardware slave.

DOC32 band-limited steps cost about 166 cycles per DOC32 source-frame
(2026-12-11). Eight DOC32 voices peak at 62.6% of the block budget, up from
48.4%. That is under the 70% gate, but DOC32-heavy combined workloads have
less headroom than the 2.C gate run. Cheaper variants, if needed, are an
exact 125-row table at 48 kHz, a shorter kernel, or ReadDoc in ITCM.

The vintage-sampler research (2026-12-11) left some machine facts that no
published source settles. Each needs a hardware dump, a measurement or a
circuit simulation:

- **Emax playback** (blocks a playback mode): the E-chip's output rate, log
  table and leak update rate.
- **Emax capture constants**: the fitted 0.9805 and 0.4375 are unconfirmed.
  Check them against a RAM dump of a known input.
- **Emax input filter**: the RF5609 cutoff ratio.
- **DSS-1**: the predivider law, the input low-pass order, and the sample
  number format that sets the truncation bias.
- **EII**: the note-to-N table.
- **Mirage**: the per-voice demultiplex RC response, and the parameter 74
  Hz scale.

Recipes built on assumed values carry the assumption in their names and in
[hardware research](features/vintage-sampler-math.md#hardware-research--2026-12-11).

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

- Complete the Home → card → Load & Play panel/listening and interrupted-load
  checks in [HV-050o](hardware-validation.md#hv-050--presets-flattened-keys-layers-program-change-bank-40-project-40-the-global-cursor-and-mode-and-tab-navigation),
  including external MIDI, full Voice/Preset Pools and a playing Pattern.

- Complete softkey destination/action label legibility, touch/panel input and
  listening acceptance in [HV-050p](hardware-validation.md#hv-050--presets-flattened-keys-layers-program-change-bank-40-project-40-the-global-cursor-and-mode-and-tab-navigation).

- The header's Voice chip wraps to two lines on the Sample pages when a Voice is
  bound (`V1 Init Saw` beside the four-tab strip, seen 2026-10-20); the chip's
  label should clip to one line. Cosmetic; fix with the next header change.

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

### Drumboy Pro comparison — 2026-12-11

This is a source review of [Drumboy Pro](https://github.com/Randomwaves/Drumboy-Pro)
firmware V1.10, which runs display and audio on one STM32H723 at 550 MHz. It
fits on one MCU for four reasons:

- Its expensive DSP is per bus. Two filters, two effects, a reverb, an EQ and
  a limiter are shared by ten monophonic layers, and no layer has its own
  filter.
- The whole application runs from internal flash, with 32 KB + 32 KB of L1
  cache.
- 44.1 kHz at 550 MHz gives about 25% more cycles per output frame than
  48 kHz at 480 MHz.
- Its sequencer prepares hits in a lower-priority timer interrupt.

Do not copy its monophonic layers, its timer-step sequencing, or its
unsynchronized `memcpy` hand-off between interrupts. These items come from
the review:

- **Sequencer out of the callback.** Scheduled as
  [2.S](#2s--sequencer-out-of-the-audio-callback).
- **Non-finite output guard.** Drumboy tests the exponent bits of each output
  block, a check that works with or without `-ffast-math`. On a hit it clears
  every filter and effect state, plays one silent block and counts the event.
  WaveX only checks individual parameters with `isfinite`. A NaN latched in a
  resonant ladder or SVF state would therefore keep that voice broken until it
  ends or is retriggered. Add the per-block test after the master mix. On a
  hit, clear the voice filter states and count it in `DiagPushMessage`. This
  is a small change; A/B it with DWT.
- **SAI stream recovery.** This extends item 4 of
  [deadline instrumentation](#deadline-and-reliability-instrumentation--proposed):
  after counting OVRUDR, restart the SAI stream from the main loop, at most
  once per 500 ms. Drumboy restarts its I2S stream on an RX overrun, because
  word alignment can shift.
- **Per-sample loop candidates.** These extend the block-invariant item in the
  [callback efficiency audit](#link-and-callback-efficiency-audit--2026-12-05),
  and each needs its own A/B:
  - A unity-pitch forward path: when the increment is exactly 1 and the slice
    crosses no loop or crossfade boundary, skip interpolation and read the
    block at once.
  - Envelopes advanced once per block, with an in-block linear ramp outside
    the attack stage. This changes envelope resolution, so decide before
    trialling it.
- **Shared send-bus effects.** This is an unscheduled idea, not an accepted
  design. Filters and effects on sends cost O(1) in the voice count. It is a
  product decision, not remediation.
- **Stereo voices stay as built (user decision, 2026-12-11).** A stereo sample
  is one voice instance using two of the eight channels, with one filter per
  side before panning and shared envelopes, LFOs and modulation. Splitting it
  into two mono voices panned left and right was considered and rejected: the
  filter count is the same, modulation work doubles, and the two sides could
  drift or be stolen separately.

### Startup Project — proposed

An optional setting to load a chosen Project, with its `sounds.wxb`, from the
card at boot instead of an empty session. Proposed with the main menu (Voice/Preset
roadmap decision 21); not decided. See the
[Voice/Preset roadmap](voice-preset-roadmap.md#deferred).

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


### ESP32-P4 ownership and recovery acceptance — 2026-10-01

Remaining backend-session recovery acceptance covers exact ID/revision/geometry
reuse, delayed-packet injection, timeout/reconnect, short-reboot detection,
clock rollover and recovery under sequencer/SD/UI load
([HV-034](hardware-validation.md#hv-034--frontend-note-browser-and-load-recovery)),
plus backlight preview/blank/wake ordering
([HV-018](hardware-validation.md#hv-018--8-inch-display-bring-up)),
touch inactivity timing ([HV-041](hardware-validation.md#hv-041--settings-ownership-and-project-restoration))
and produced-versus-delivered encoder/pot steps under queue/render pressure
([HV-045](hardware-validation.md#hv-045--browser-touch-navigation-and-saved-recording-loop-editing)).
Use matching protocol-12 images for the reboot checks. These are Phase 2
reliability gates; preserve the separate capacity, recovery and full-phase gates.

### ESP32 frontend audit — 2026-09-22

The combined frontend reviews cover input, UART/router/listeners, response
caches, browser ownership, Play note/control lifetime and feature-page request
handling. Their physical acceptance remains open in HV-034.

The user authorized review findings 1–8 on 2026-09-22. Their remaining physical
acceptance is [HV-034](hardware-validation.md#hv-034--frontend-note-browser-and-load-recovery).
Implementation and host/build results are recorded in the changelog; neither
closes the Phase 2 hardware, capacity or recovery gates. Audit follow-up
hardware procedures remain in HV-034; unrelated maintenance stays below.

### ESP32 backend review — 2026-11-25

Review of `firmware/esp32/main/` and `components/frontend_contracts` (UI out
of scope). Not urgent individually; remove each entry as its fix lands.

- **Suggestion — panel loop load:** the priority-5 panel task scans all eight
  pots every 2 ms and commits pot NVS inline. Measure its CPU share before
  slowing the pot schedule. The console `PANEL` verb now reports `load`
  (permille of the last 1 s), `maxpass` and `maxpots` (worst µs since
  boot). Still needed: a bench reading with pots turning, LEDs animating and
  a calibration save, then decide.

### Daisy backend audit — 2026-11-25

Review of `firmware/daisy/src/`. The seven critical/high findings are fixed
(see CHANGELOG). Not urgent individually; remove each entry as its fix lands.

**Medium, open**

- **Recovery-pass BUSY:** boot requests can briefly answer BUSY while the
  mount recovery pass runs. Measure how long the pass takes on a full card.

**Backlogged (decided 2026-11-27)**

- **SFZ import:**
  - Not played yet: regions with `trigger=release`, `first`, `legato`
    or `release_key`, and regions with `sw_down`, `sw_up` or
    `sw_previous`. They are skipped and counted. Release triggers need a
    note-off path.
  - Keyswitches are fixed at import. Only the `sw_default` articulation
    plays (or the first `sw_last` met when the file has no default; strict
    SFZ would be silent until a key is pressed). Switching at runtime needs a
    per-Track keyswitch state.

**Low**

- **Structure:** splitting `audio_engine.cpp` is not planned for now
  (decided 2026-11-27).

### Link and callback efficiency audit — 2026-12-05

Read-only review of the UART link (both MCUs) and the Daisy audio callback.
Neither is wasteful: steady link traffic is under 2 kB/s (under 0.5% of the
4 Mbaud wire), and the callback's newest measured worst case is 22.7% of
budget with 8 voices sounding (2026-11-27), 60.3% on the 2026-10-18 loaded
screen. The items below are improvements, not defects; each Daisy timing
change needs a before/after DWT measurement
([coding guide](daisy_rt_audio_coding_guide.md)). Placement findings came
from an ELF about 5 h older than a507433a: re-check with `nm` before acting.
Remove each entry as its fix lands.

**Link — pacing (measured 2026-12-05; tail fix deferred)**

`LINKWAIT` and `scripts/bench_link_wait.py` measure it on the Daisy. With
ESP32 UI traffic (mode changes, cutoff edits) at 6907826a + instrumentation:

| Phase | RX wait avg / max | TX wait avg / max |
|---|---:|---:|
| Idle | 42 µs / 213 µs | 45 µs / 621 µs |
| Looped SD audition | 69 µs / 1,778 µs | 41 µs / 2,032 µs |
| Audition + held notes | 86 µs / 2,038 µs | 51 µs / 2,512 µs |

No CRC, sync or sequence errors, no underruns. The audit's "up to ~5 ms"
estimate was wrong: a frame usually waits under 0.1 ms. The ~2 ms tail is a
single SD read in progress: profiling captures show one `PumpWavIO` call
peaking at 2.5 ms, 2.2 ms of it in `sd_refill`. So:

- **More `LinkProcess` call points around the pumps would not shorten the
  tail**, because the wait happens inside one pump call. Not worth doing on
  its own.
- **Deferred (decided 2026-12-05): note timing jitter during SD reads.**
  While an SD audition streams, an ESP32 frame (a note from the UI or
  forwarded MIDI) can wait up to ~2 ms on the Daisy, plus up to 1 ms to the
  next audio block; idle the tail is ~0.2 ms. Re-measure with
  `scripts/bench_link_wait.py` before reopening, and add a listening check
  if it is suspected audibly. Cutting it needs link service during the SD
  read: e.g. a restricted hook in the SD DMA wait that parses frames and
  dispatches only note on/off/CC into the engine's lock-free queues,
  deferring everything else. Handlers must not re-enter FatFs or storage
  state, so this needs a reentrancy audit of the note path. Expected gain:
  worst case ~2 ms to ~0.2 ms for notes while streaming; average unchanged.
- **TX starts once per pass.** Same profile: average 41–51 µs, tail ~2.5 ms
  from the same SD read. Kicking `process_tx_queue()` from `UartLinkSend`
  when idle is cheap but only trims the average; bulk throughput (browse
  pages, waveform runs) at one frame per pass is ~20 passes for a
  1280-column run, tens of milliseconds, not user-visible. Low priority.

**Link — CPU and copies (small)**

- **Link CRC soak.** The Daisy computes link CRCs on the H7 peripheral
  (`WAVEX_DAISY_UART_HW_CRC`) and both MCUs use a table CRC in software,
  checking each received frame once. Boot timings for a 2,048-byte payload:
  Daisy peripheral 6,289 cycles, table 14,360, old bitwise 123,233; ESP32
  table 24,628, bitwise 247,687. Light-traffic checks show no CRC, sync or
  sequence errors; a loaded soak (browse pages, waveform runs, meters) is
  still open. Dormant SPI: `TxQueue::Push` (`spi_transport.hpp`) still
  re-runs the CRC on frames `InspectFrame` already checked and on frames the
  sender just built; make it structural-only if SPI is revived.
- **Copies.** Daisy RX copies each byte four times: DMA buffer → `RxPending`
  (ISR) → scanner storage → 2 KB stack payload in `ParseUartPacket` →
  handler struct. Scan the detached span in place and hand handlers a pointer
  into scanner storage. On the ESP32, `dequeue_tx_entry`
  (`esp32/main/links/esp_uart_link.cpp`) copies the whole 2,072-byte entry for
  every frame, even a 14-byte note, while holding `s_uart_mutex` (which MIDI
  and UI producers wait on); `uart_write_bytes` then copies it again. Copy
  only `frame_len`. ESP32 RX: driver ring → 256 B temp → scanner → stack →
  struct.
- **Redundant cache maintenance.** The clean/invalidate calls in
  `uart4_dma_transport.cpp` act on `.sram1_bss`, which libDaisy's MPU setup
  marks non-cacheable. Confirm against the MPU table, then remove.

**Link — cadence and wire (minor)**

- **Playhead is polled, not pushed.** `EnvelopePanel::serviceCursor`
  (`esp32/components/ui/components/envelope_panel.cpp`) requests it every
  50 ms while the view is enabled, even when nothing plays (~880 B/s plus a
  Daisy round trip each time). Push it from the Daisy while playing.
- **Browse pages pad names.** `FileEntryWire` (`protocol.h`) is 65 bytes with a
  fixed `name[48]`; a 20-entry page is 1,323 framed bytes (~3.3 ms of wire),
  much of it padding for short names. Variable-length names would shrink it.
- **ESP32 link task wakes 100×/s when idle.** `uart_task` blocks on
  `xQueueReceive(..., 10 ms)` and each wake takes the note mutex for
  `inter_mcu_service_note_releases()`. ~0.1% CPU; block until the next
  release/stall deadline instead.

**Callback**

- **Modulation is re-evaluated per event slice, not per block.**
  `RenderSequenceSlice` (`audio_engine.cpp`) calls `TickModulation` for every
  slice, and `drain_sequencer` makes one slice per distinct event frame. Per
  voice per slice: a sources copy, two envelope `AdvanceBlock`s (double
  divides), two LFO `Advance`s (`arm_sin_f32`, in QSPI) and
  `EvaluateModMatrix`, then `RenderAdd` setup again (filter retune when cutoff
  is modulated, `RegionFade::Prepare`). Estimated (not measured) ~500 cycles
  per voice per extra slice, ~1% of budget per slice at 8 voices, landing in
  the burst blocks that set the peaks. Evaluating the matrix once per block
  and advancing only envelopes/LFOs per slice changes deliberate behaviour:
  decide before trialling.
- **Block-invariant work in the per-sample loop** (`VoiceManager` render loop,
  `ReadLinearOrHeld`, `VoiceFilter::Process`, `SvfFilter::Process`). The
  disassembly reloads SVF coefficients and writes filter state back every
  sample because `out_l`/`out_r`/`peak` may alias voice members, re-tests
  filter mode/topology/boundary/drive/slope, envelope stage and
  playback/loop/crossfade/layout flags, tests `i < start_offset` per sample,
  and spills inside the loop. Estimate (uncertain) 10–20 cycles per voice per
  sample, ~1–1.6% at 8 mono voices. Fix: `__restrict` the output pointers or
  copy coefficients/state to locals per slice; start the loop at
  `start_offset`. Avoid multiplying templates by mode. The [current ITCM
  budget](callback-performance-log.md#daisy-review-fixes-and-itcm-usage--2026-12-13)
  leaves 9,112 bytes in the profiling image. The 2026-09 fade local-copy trial was
  mixed (−1% with fades, +0.4% without), so A/B it.
  **Tried 2026-12-05, regressed, reverted:** `__restrict` mix pointers, a
  block-peak local and starting at `start_offset` together made
  `voice_render` 7,560 cycles (6.8%) slower under the 8-voice modulation
  bench, repeatably. Untested: `__restrict` alone without the block-peak
  local (the suspected cost). Details in the
  [performance log](callback-performance-log.md).
- **QSPI code called every block** (ITCM→QSPI veneers in the ELF; tail
  latency from cache misses rather than mean cost):
  - **Tried 2026-12-05, regressed, reverted:** the first three bullets below
    together (inline `GetCycles`, `BeginBlock` in ITCM, non-`memset` silence
    fill) removed the veneers but cost about 1,200 cycles of callback average
    under load and ~800 at idle. Not isolated per change. Details in the
    [performance log](callback-performance-log.md).
  - **Layout sensitivity (measured 2026-12-05):** these QSPI callees share the
    I-cache with the main loop's code, so any QSPI shift moves stages by a
    few hundred cycles (`voice_events` +360 for a one-line shift, +800 for
    +24/+32 B) with no code change. That item's "BeginBlock in ITCM" actually
    went to D2 and shifted all D2 code by 776 B. Check every A/B with
    `scripts/elf_layout_diff.py`. ITCM is for heavy hot-path code only: of
    the ~40 QSPI callees, only `exp2f`/`arm_linear_interp_q31` (per route per
    voice per slice, 284 B) and `arm_sin_f32` (per LFO per slice, 136 B)
    qualify. **Done 2026-12-06:** those three moved to ITCM (modulation
    −550, callback −1,050, worst block −4,800); `BeginBlock`'s idle case is
    tested inline (−550); `.text` is aligned to 8 KiB so ITCM/D2 size
    changes no longer shift QSPI cache sets. The rest stay in QSPI: profiler
    calls exist only in profiling images, `__aeabi_ul2d`/`llround` run a few
    times per block while playing, `lround` only when recording, and
    `sqrtf` is already `vsqrt.f32` inline (the call is the errno path).
  - `Profiling::GetCycles` (`profiler.cpp`, a one-line `DWT->CYCCNT` read) is
    an out-of-line QSPI call, twice per callback even in normal builds. Make
    it an inline header function.
  - `VoicePreview::BeginBlock` (776 B) runs every block from QSPI. Place it.
  - The callback's silence fill compiles to two newlib `memset` calls in QSPI
    every block when nothing streams. Use an explicit loop the compiler cannot
    turn back into `memset` (`-fno-tree-loop-distribute-patterns` for the
    file, or a small vector fill).
  - `__aeabi_ul2d` (uint64→double, QSPI) has 9 call sites in
    `drain_sequencer` and 5 in `Transport::Tick`; `_fixunsdfdi` is already in
    D2 but `_floatundidf.o` is not. Moving it needs the first-use audit in the
    [optimization notes](callback-optimization-notes.md).
  - `arm_sin_f32` (per LFO per slice) and `arm_linear_interp_q31` / `exp2f`
    fallback in `EvaluateModMatrix` stay in QSPI deliberately (comments in
    `wavex_itcm_sections.ld`); revisit only with measurements.
- **Minor:** `LadderZdf` multiplies `in * drive_scaled_ * input_gain_` per
  sample (precompute the product, ~1 cycle/sample); the SVF `UpdateCoeffs`
  divides ~4 times per retune (`cutoff / sample_rate` could multiply by a
  stored reciprocal; the earlier cutoff-cache trial showed no gain);
  `RegionFade::Prepare`'s 64-bit divide runs only when fades overlap. Already
  known and not re-opened: the ladder `Clip` divide (LUT trial rejected) and
  `std::tan` above 12 kHz (open experiment).

**Checked and fine:** scanner compaction (one `memmove` per scan; the O(n²)
`FlushStalled` is cold and bounded); `switch` dispatch and no per-message heap
on both MCUs; per-packet logging compiled out; all messages packed and small;
UART4 and its DMA at priority 7 below SAI (the ISR only copies, `Detach` is
O(1)); ESP32 RX ring 8 KB / TX 4 KB, link task above MIDI; idle wire use is
heartbeat only (~52 B/s, matching the 50 tx / 50 s baseline). The callback has
no `std::function`, virtual calls or logging in inner loops; profiling, detail
scopes and the output probe compile out; the meter `sqrtf` veneers are only
the errno fallback after `vsqrt` and never run; the double-precision envelope
was measured free.

### Daisy backend audit — 2026-12-07

Static review of `firmware/daisy/src/` (UART link, SD path, audio callback,
memory layout) plus `nm`/`size` on `build/wavex-daisy.elf` of 2026-12-06.
Nothing was built or measured: every item is a hypothesis until a DWT
before/after or a bench check says otherwise. Remove each entry as it is
fixed or disproved.

Re-found and already recorded in the 2026-12-05 section above, not repeated
here: note jitter during SD reads, TX starting once per pass, the four RX
copies, redundant UART cache maintenance, per-slice modulation, block-invariant
work in the sample loop, and the ITCM→QSPI callees.

**Storage — correctness (inspect first)**

- **SD waits are unbounded in practice.** libDaisy's `SD_read`/`SD_write`
  spin on the completion flag and then on card state, each with the vendor
  30-second timeout. A wedged card therefore stops link service and
  heartbeats for up to a minute per transfer while audio keeps running.
  Owning the diskio (about 100 lines) gives a 1–2 s bound and the place for the restricted link-service hook that the
  2026-12-05 deferred item describes.

**Storage — streaming efficiency**

- **Stream reads still split into head, middle and tail.** Since 0c7b176b
  each refill reads to the slot plus the file offset's cache-line phase, so
  the middle goes straight to the slot, and only FatFs' tail sector bounces
  (a 512-byte copy). A read still costs up to three card commands, about
  1.6 ms on average and 2.2 ms at worst. Ending each read on a sector boundary
  drops the tail read but needs partial frames carried between slots.
- **Loop rewinds walk the FAT.** `_USE_FASTSEEK` is enabled but no link map
  (`cltbl`) is installed on the streaming `FIL`, so a backward `f_lseek`
  restarts from the file's first cluster and reads FAT sectors one at a time.
  On a large looped file that is tens of single-sector reads against a ring
  that holds about 42 ms. Install a link map at open (buffer in AXI SRAM).

**Link**

- **RX backlog drops a whole span and nothing retransmits.** `RxPending`
  holds twice `WAVEX_DAISY_UART_INTER_BUF_SIZE`; on overflow it discards the
  pending span, and ACK/NACK frames are only logged. At the configured baud
  that is roughly 10 ms of continuous inbound traffic, so it needs a
  main-loop stall of that length *and* a sustained sender; steady traffic is
  far below it. It becomes real if a stalled SD write (100 ms and up) meets a
  burst of notes: a dropped note-off is a stuck note. Mitigation is the same
  link-service hook; until then, watch `rx_overflow` in `UARTSTATS` during
  recording saves.
- **ISR re-entrancy depends on code elsewhere.** `ProcessRxPosition` runs from
  both the UART4 and the RX DMA stream handlers and is only safe because
  `main.cpp` later sets them to the same priority. Set the priorities inside
  `Uart4Dma::Init` so the driver carries its own invariant.

**Memory**

- **AXI SRAM is 96% full**: `.data` + `.bss` is 504,304 of 524,288 bytes
  (about 20 KB left for the heap, 4 KB above the 16 KiB reserve the linker
  asserts).
  D2 has about 69 KB free after the DMA window, `.wavex_callback_text` and
  `.wavex_background`. Buffers that are never SD targets can move there
  (IDMA cannot reach D2, so SD buffers stay in AXI). Largest AXI residents:
  `s_seq_transport_storage` (120 KB), `s_rb` and `s_sample_io` (32 KB each),
  `SfzLoader` `s_parser` (28.8 KB), `s_current_file_entries` (28 KB).
- **Callback state in cached AXI while DTCM has room.** `s_track_mixer`,
  `s_mixer_controls`, `s_global_lfo`, `s_midi_modulation`, `s_master_gain`,
  `s_mix_meter_window` and `drain_sequencer`'s `events`/`selected` arrays
  (about 7 KB together) are read or written every block from `.data`/`.bss`.
  DTCM holds 36.9 KB of its 64 KiB static budget. Moving them removes their
  dependence on main-loop D-cache pressure. Layout-sensitive like every
  placement change: A/B with `scripts/elf_layout_diff.py`.

**Corrections to the audit as first reported (2026-12-07 chat summary)**

- It quoted an 88.67% peak from a September log entry; the current figures
  are the 22.7% / 60.3% above.
- It proposed `__restrict`, a block-peak local, starting the loop at
  `start_offset`, and an inline `GetCycles`. All were trialled on 2026-12-05
  and regressed as bundles (only `__restrict` on the mix pointers later
  landed, c8735e63). Any retry must isolate one change per A/B.
- It proposed a float block-ramp amp envelope; the double envelope was
  already measured free.

#### Deadline and reliability instrumentation — proposed

Goal: tell apart "DSP too slow", "callback started late", "memory/cache
variance", "storage starved the ring" and "the link lost or delayed it" from
counters alone, in normal (non-profiling) images.

What exists: the inner callback interval `s_dwt_callback_cycles` and its max
(all builds); `CallbackBudgetWindow` with ≥70/80/90%/over counts and longest
over-budget run (profiling builds only, and its own comment says it is not a
DMA deadline detector because dispatch and output conversion are outside
it); per-IRQ preemption accounting (detail builds); ring underruns and
low-water; `LINKWAIT`, `UARTSTATS`, SD latency in `DiagPushMessage`.

Gaps, with the cheapest way to close each:

1. **Complete interrupt execution.** Wrap the SAI DMA stream handler that
   drives the callback (`--wrap`, as `disk_read` already is) and take
   `DWT->CYCCNT` at entry and exit. That includes HAL dispatch and libDaisy's
   int↔float conversion, which the inner interval excludes. Keep last, max
   and a ≥90% count.
2. **Entry latency.** At wrapper entry read the stream's `NDTR`: the distance
   already consumed past the half/complete boundary is how late the handler
   started (preemption by same-or-higher priority work, or an IRQ-masked
   section in the main loop). Keep the max. Resolution is one word, about
   10 µs.
3. **Missed deadline.** At wrapper exit, test whether the same stream's
   half/complete flag is already set again. If it is, the callback overran a
   whole block and the codec replayed stale data: count it. Also keep the
   minimum exit slack from `NDTR` (frames left before the boundary); that is
   the true headroom in the DMA's own clock rather than one inferred from
   cycles.
4. **SAI under/overrun.** `HAL_SAI_Transmit_DMA`/`Receive_DMA` enable the
   OVRUDR interrupt source, but the SAI IRQ line is not enabled in the NVIC
   and the firmware defines no handler (only the raw-DSP bench does), so a
   hardware underrun is currently invisible. Poll both blocks' status
   registers once per callback, count OVRUDR (and frame-sync errors), clear
   through the clear-flag register. No new interrupt.
5. **Always-on budget counts.** Move ≥90%, over and longest-run from the
   profiling image into normal builds (a few compares per block; A/B it).
6. **Reporting.** Add the counters to `DiagPushMessage` (wire change: bump
   `PROTOCOL_VERSION`, flash both MCUs, round-trip test) and to a console
   verb for HIL.

Reading the result:

| Symptom | Counter that moves | Points at |
|---|---|---|
| Inner cycles high, entry latency low | budget ≥90% / over | DSP load |
| Inner cycles vary for an identical workload | max − avg spread, QSPI-callee stages | cache / placement |
| Entry latency high, inner cycles normal | NDTR at entry | masked section or a higher-priority ISR |
| Missed-deadline or OVRUDR with cycles in budget | exit flag, SAI status | dispatch / clocking, not DSP |
| Ring low-water falling, callback normal | low-water, SD latency | storage refill |
| Late or stuck notes, callback normal | `LINKWAIT` rx max, `rx_overflow`, seq drops | link service / main-loop stall |

#### Output delay and the processing window — investigated, no change proposed

The cited technique (one extra frame of output delay to use more of the
window) applies when the render deadline is shorter than the block period.
Here libDaisy's RX half/complete event starts the callback and the output is
written to the same half of the circular TX buffer, so the nominal deadline
is one full block. What is not known statically is how far the TX stream
leads RX (TX FIFO prefill and start order); if TX leads by N frames the real
window is (48 − N) frames. Instrument 3 above measures it directly (TX
`NDTR` at the RX event). At a 22.7% / 60.3% worst case there is nothing to
recover yet.

If headroom ever becomes the limit, the equivalent lever is a two-block DMA
buffer with two 48-frame engine ticks per interrupt: one block (1 ms) more
output latency, the deadline averaged over two blocks so a burst block can
borrow from its neighbour, and half the dispatch/conversion overhead. The
1-block = 1-ms control tick (`timebase.hpp`) is preserved because the engine
still ticks in 48-frame units. Cost: live-note quantization doubles unless
live notes get a frame offset like sequencer events already have. Not
recommended now; revisit only if exit slack falls under about 25% in real
use.

#### Wasted-work candidates — from the same reference

Each is the WaveX analogue of one optimisation in the reference; none is
measured.

- **Unused computations.** `TickModulation` advances env2 and env3 and scans
  all eight matrix slots for every sounding voice on every slice, whether or
  not any route uses them (voice LFOs already return early when disabled).
  Precompute, when a Voice is published, a compacted active-route list and a
  used-source mask; skip the envelope advance and the scan when empty. The
  callback also computes RMS sums, two `sqrtf` and a telemetry mailbox
  publish every block for consumers that read at tens of hertz: keep peaks
  per block and publish on a divider. libDaisy converts every input frame to
  float each block although only recording and monitoring read it (small,
  and needs a vendor change: lowest priority).
- **Parameter unpacking in recurring processing.** See the trigger-path
  findings in the review below.
- **Repeated decoding.** Resident loop crossfades mix tail and head per
  sample on every pass (`ReadLinearOrHeld` crossfade branch,
  `ReadHeldCrossfade`); the streaming path already prebakes its loop head
  (`s_loop_head`). Prebaking the crossfaded seam when the loop is edited
  removes the per-sample weight and mix and the second SDRAM read stream.
- **Unused tables.** None found: `nm` shows no CMSIS FFT, twiddle or
  bit-reversal tables in the image; the only large read-only table is
  `RomWaveforms::kTables` (139 KB, QSPI, in use).

#### Review of the areas the first pass skipped — 2026-12-08

Sequencer callback path, SFZ loader and voice maps, storage jobs and USB
host. Read by delegated reviewers; the items marked ✔ were re-read against
the source afterwards, the rest are as reported. Struct sizes are estimates
from field lists. Placement claims come from the 2026-12-06 ELF: re-check
with `nm`. Not read at all: the compiled-out SPI link, `bank_session.cpp`,
`preset_session.cpp`, `pool_session.cpp`, `project_patterns.cpp`,
`project_songs.cpp`, the SFZ opcode parser body, the loader's editor and
project/bank/preset APIs (`sfz_loader.cpp` 2312–2882, 3304–4120), and
`VoiceManager::TriggerBatch`. Several storage files were only partly read.

**Sequencer (inside the callback)**

- ✔ **Edit commits land on the busiest block.** `CommitPendingPattern`
  (`sequencer_transport.hpp`) runs in the block that crossed a step boundary,
  the same block that carries that step's triggers. `SEQ_OP_CLEAR_TRACK`
  zero-fills a whole row in the mirror and commit zero-fills it again in the
  live Pattern (a row is about 3.6 KB, a Pattern about 57 KB); sixteen
  clears in one drain is two full-Pattern fills. A live-recorded note marks
  its whole row dirty, so each note costs a row copy for a one-step change.
  Options: commit in the next event-free block, a lazy per-row "cleared"
  flag, step-dirty bits for recorder writes.
  *Already measured (found 2026-12-09, [callback log](callback-performance-log.md#full-row-edit-burst--2026-11-27)):*
  a 16-Track mute burst after a launch peaks at 32,770 cycles (6.8%), no
  more than the launch alone; on the loaded Pattern workload `seq_commit` is
  4,098–12,712 cycles and `seq_mirror` 1,825–13,644 in peak blocks (≤3% of
  a block each); Song exit is 12–13k cycles since the October fix. The ESP32
  sends one `CLEAR_TRACK` per user action (current Track only), so sixteen
  clears in one drain needs a backed-up queue, like the mute burst.
  *Measured 2026-12-11 (2.S S1):* the 16-Track clear burst costs about
  100k cycles in the drain and 118k in the commit, in separate blocks, with
  a 64.4% worst callback under the 2.C load; the mute burst over the same
  rows costs 6k and 28k, so the row copy is not the cost. Live recording
  costs at most 9.3k per note.
  - *Structural option (proposed 2026-12-09, deferred 2026-12-09):* apply pattern
    ops on the Daisy **main loop** to the staging Pattern instead of in the
    callback, and publish by pointer swap at the step boundary. The callback
    keeps only the O(1) swap and `RefreshTracks` for touched rows; op
    semantics, mirror syncs, clear fills and row copies leave it (and with
    them most of the QSPI-resident sequencer code listed below). Uses the two
    Pattern buffers that already exist (no third 57 KB buffer: AXI is 96%
    full); the foreground brings the retired buffer up to date after the
    callback acknowledges the swap. Ordering with transport commands is kept
    by putting a commit token in the existing command queue. Open points: the
    live recorder writes the Pattern from the callback today and would post
    events to the foreground instead; live-erase must still suppress the
    step in the block it fires (a scheduler-side skip, data erased later);
    `BuildSlotPage`/`BuildNotes` could then read the staging copy in the
    foreground. Deferred: the measurements above put the most it could save
    at roughly 10–25k cycles in an edit-bearing block, against moving the
    recorder, live erase and readback out of the callback. Revisit only if
    the clear-burst or recording measurement exceeds about 10% of a block,
    and try the lazy "cleared" flag and recorder step-dirty bits first.
    **Superseded 2026-12-11:** the user decided to move the sequencer out of
    the callback entirely; see [2.S](#2s--sequencer-out-of-the-audio-callback).
  - *Rejected alternative:* making the ESP32 the Pattern authority and
    sending the Daisy changes. The link already carries edits as 14-byte
    ops and the ESP32 grid model is a view cache, so this would add nothing
    there; the Daisy would still have to apply changes at a safe point (same
    callback cost), compound ops (clear, copy) would become kilobytes of
    step writes through a 4 KiB RX backlog, sample-accurate recording would
    need cross-clock-domain timestamps or a second writer, and the Daisy,
    which owns the card and saves Patterns, would hold a second copy of the
    truth.
- **MIDI-clock tempo hand-off — checked, no change needed.** The first
  version of this entry said `SetTempo` re-anchors every block. It does not:
  `InstantaneousBpm()` changes only when `OnMidiClock` updates the period or
  phase-error estimates (or the lock state changes), and `SetTempo` returns
  early on an equal value. So the re-anchor runs once per MIDI clock
  (48/s at 120 BPM), a few double divides each. Drift from repeated
  re-anchoring is rounding only (well under one frame per hour); the
  float-quantized tempo bounds the scheduler's open-loop phase error at
  about 0.1 ms per hour in the worst case where all rounding has the same
  sign.
- ✔ **Work every block while stopped.** `run_changed` is true whenever the
  transport is stopped, so `EndSequence(0xffff)` scans every voice each
  block, then `EndSequence(muted)` scans again after rebuilding the mute mask
  from sixteen `enabled` flags a row apart (sixteen cache lines). Edge-trigger
  the stop cut; cache the mute mask at commit/adopt.
- **Per-block double conversions with nothing due.** The scheduler's
  `AppendRange` converts tick→frame for all sixteen tracks every block and
  `CurrentTick` is recomputed several times with a divide each. Cache a
  per-track next-trigger frame and a global minimum, invalidated on tempo
  change or reschedule.
- **Callback-reachable sequencer code still in QSPI** (Song section change,
  edit commit refresh, pattern ops, MIDI clock, `LocatePosition`, `fmod`):
  `SetPattern`, `ClampAndRescheduleTrack`, `Seek`, `ApplyPatternOp`,
  `SyncPendingTrack`, `AdoptPattern`, `InstallSongEntry`, `ArmSongBoundary`,
  `CopyPatternRow`, `LocatePosition`, `NoteRecorder::Erase`,
  `TempoFollower::OnMidiClock`. Candidates for `.wavex_callback_text`, under
  the 2026-12-05 layout-sensitivity rules.
- **`LocatePosition` loops over the Song in the callback**: two passes over up
  to 128 entries in double on the first MIDI clock after Start/Continue.
  Precompute cumulative ticks in the foreground.
- **Command-queue overflow is log-only.** Capacity 32; a dropped Stop or
  pattern op gets no NACK, so the ESP32's view diverges. The drain also
  pauses while a Song exit awaits foreground preparation, so a foreground
  stalled in SD I/O backs it up. Add a drop counter to telemetry and reserve
  a slot for Stop. Reaching 32 is plausible, not demonstrated.
- ✔ **Page and notes requests coalesce**: only the last request per block is
  answered; earlier request ids never get a reply. Impact depends on the
  ESP32 retry.
- ✔ **The arp merge sort is unstable** (`apply_sequencer_block`, formerly
  `drain_sequencer`: `std::sort` keyed
  on frame and track only, up to 80 events). With an arp active, same-frame
  order across lanes is not deterministic, which changes which hits lose at
  admission. Use a full key.

No problem found in the pattern-exchange hand-off, epoch handling or request
validation; whole-Pattern hand-offs are pointer swaps.

**Voice maps and SFZ loader**

- ✔ **Voice-map republish recomputes unchanged Tracks.** `PrepareTrack`
  (`sequencer_voice_map.hpp`) bumps the Track revision unconditionally, so
  `CopyLiveFrom`'s unchanged-skip never applies, and a filter or envelope CC
  sweep re-prepares the linked Tracks once per main-loop pass. Measured with
  `VMAPCOST` (2026-12-09): 21k cycles for an empty Track and 110k (229 µs)
  for an 11-key Track, about 8k per key. A 128-key Preset would be about 2 ms
  per pass (extrapolated, not measured). Left as is for typical Voices. If a
  large Preset needs it: compare content before bumping, cache tune ratios
  per Voice, or send live filter/envelope edits through the live-params
  mailbox alone.
- ✔ **`Begin()` reconstructs about 70 KB in the message handler** (parser,
  mapped Voice, SDRAM document) on every browser-cursor probe, including
  `.wxv` files that never use the parser. Reset lazily where each is first
  used.
- **Loader steps that are more than one card operation per pass**:
  `PlanSampleCopy` (three `f_mkdir`, up to 33 `f_stat`, `f_getfree`, which
  scans the FAT when FSInfo is invalid); `SaveCopy` (the ~10 KB document
  written in sub-sector calls plus open/close/rename); `ReadWxv` (whole
  file); `ReadSample` (32 KB read plus 32 KB copy); `StepFallbackSearch` (up
  to ~16 `f_opendir` per pass).
- **Trigger-time cost**: `Select` scans up to 128 keys in SDRAM per note
  unless the Track is a direct drum map (build a per-note first-key index at
  prepare); `Materialize` copies ~200 bytes per layer, up to four layers;
  `FadeGain` does a float divide when a fade flag is set (store the
  reciprocal). No `pow`/`exp` at trigger.
- **Error paths**: a card pull mid-save orphans earlier copied files and the
  folder (`FailCopy` unlinks only the current file); replacing a probe skips
  `CancelFallbackSearch` and leaves a `DIR` open; `s_resident_saving` may
  survive `Reset` (plausible); pool hits are not retained between probe and
  commit, so a recycled id could bind the wrong sample (plausible).
- **Memory**: no heap. `s_parser` is about 30 KB (its comment says 20);
  several paths put ~0.8 KB of buffers on the stack.

Publication to the callback is safe: the copy goes to the producer's private
slot and the swap is atomic.

**Storage jobs and USB host**

No stack or D2 buffer reaches SD DMA: every `FIL` and job object is in AXI
`.bss`.

- ✔ **USB import `Prepare()` is unbounded in one pass.** `Map`
  (`usb_copy_io.cpp`) calls `f_lseek(offset + 1)` once per cluster, and the
  unaligned seek makes FatFs read that data sector: a maximum-size import is
  tens of thousands of blocking USB reads, plus the destination mapping,
  preallocation, sync and directory work, all in one pass. The main loop is
  frozen for tens of seconds. Walk the chain a bounded number of clusters per
  pass and without the +1 seek.
- **Browse has no storage-owner gate.** The listing is now read 32 entries
  per pass (e46bfa30), but nothing stops a browse during a USB copy, when the
  SDMMC interrupt is disabled, so it would wait out the vendor timeout
  (plausible, not tested; USB import has not run on hardware, HV-042).
- ✔ **Jobs do not check the media generation.** Only the card service, the
  write probe and the SD layer reference `MediaGeneration()`;
  bank/project/sample/recording/pattern jobs do not, and `OnSdCardEvent`
  cancels none of them. A card pulled mid-job fails through multi-second
  timeouts and then `Finish()` issues more path-based closes and unlinks;
  held states could run them against a swapped card (plausible). Latch the
  generation at start and abandon without I/O on mismatch.
- **`f_mkfs` is one synchronous call with a 4 KB work buffer**
  (`FormatCard`): the link is unserviced for its whole duration. Larger AXI
  work buffer and a busy notice first.
- ✔ **A stale `<wav>.wxs.bak` blocks Save As to that name.** Prepare returns
  `SAMPLE_FILE_EXISTS` if the backup path exists; recovery and cleanup remove
  only `.wxs`.
- **Import leftovers are not recovered**: the imports folder is not in the
  recovery scan, so a power loss mid-import leaves a preallocated `.part`
  file until manual cleanup.
- **Write chunks are not sector-aligned** (`recording_save.cpp`,
  `sample_file_job.cpp`): 4 KB chunks starting after the 44-byte header
  become a one-sector flush plus a seven-sector write each pass. Make the
  first chunk 4096 − 44 bytes.
- **Recovery unlinks by name** (`save_recovery.cpp`): after an interrupted
  `f_rename` two directory entries can share one cluster chain, and unlinking
  either frees the live file's clusters (plausible, narrow window).
- **USB failure is terminal**: a 1 s read timeout calls `AbortRead()`, which
  stops the host until reboot; an SD failure sets the quarantine flag, which
  is never cleared.
- **Browse names truncate at 47 bytes** in the index used to resolve a
  selection back to a path, so longer filenames resolve to nonexistent
  paths.
- **Multi-operation passes**: project publish (stat, unlink, two renames,
  unlink), project assets (getfree, three mkdir, two stat), card cleanup
  (open plus up to 33 seek/reads, then unlink). `f_unlink` of a large file
  walks its whole FAT chain.

### Melodic follow-ups

The [as-built melodic contract](features/melodic-sequencing.md) resolves gate,
one-shot, overlap, tempo and Stop ownership. Portamento/true legato, per-lane
probability/microtiming, scale-constrained pitch editing and external melodic
MIDI output remain deferred. Scale snapping specifically depends on the
unimplemented Phase 5 tuning/root/mask model; current note entry is chromatic.
Hardware acceptance stays in HV-024; do not treat
host tests or a short callback screen as the full Phase 2.5 gate.

### Daisy allocation and real-time efficiency audit — 2026-10-01

The remaining Phase 2 work is qualification of the allocation/ISR/callback
changes against the supplied H750 notes and refined callback directions.
Keep the user's continuation exception and historical capacity findings; these
checks do not introduce a new phase or close any physical gate. Implementation
and experiment evidence live in the [changelog](../CHANGELOG.md),
[callback log](callback-performance-log.md) and
[optimization decisions](callback-optimization-notes.md).

- **Heap/stack and replacement pressure — HV-016n/o:** exercise full Bank/Project,
  shared-sample, render/Undo and active-import workloads on identified normal
  and profiling images. Verify bounded heap failure/recovery, stack margin,
  allocator reclamation and stable callback-visible pointers. Preserve the
  64 KiB stack reservation and >=16 KiB linked heap reserve; the SRAM
  debug profile retains separate physical qualification below.
  Correct its remaining SampleFileJob FIL/write-buffer DMA placement within
  that budget before SRAM-debug Save/Save As acceptance (HV-016k).
  Resolve the selected HIL Bank Save copy / Project navigation failures and
  the non-isolated render/Undo release failure recorded in HV-016o; standalone
  render/Undo passes do not close the combined-workflow gate.
- **USB lifecycle and control loss — HV-021e:** qualify physical reconnects,
  FS/HS class reconfiguration and unavailable/saturated optional trace. Retain
  the dropped-console-byte setup failures from the selected DP-004/DP-007
  screens; successful retries do not establish loss-free operation.
  Complete HV-021a capture integrity through the checked firmware writer,
  including bridge/native capture, reader-pause and reconnect checks.
- **UART interruption — HV-034:** measure full-size RX bursts and the complete
  IRQ-disabled interval, ISR-entry delay and end-to-output completion. The
  measured short handoff body does not qualify those larger intervals.
- **Callback pressure — HV-005/HV-019:** repeat full-queue transport/editor bursts,
  Song transitions, stereo SVF/ladder modulation and mixed-channel rendering,
  with physical MIDI, SD and recording. Preserve sample-offset ordering,
  release/Stop behavior and sub-block modulation; extend coherent profiler
  captures to independent output, listening and the required one-hour soak.
- **Resident capacity — HV-016o/HV-042:** extend the selected real Kit/Voice
  allocation comparison to constrained/fragmented memory, cancellation,
  recovery and active USB import. Size distributions include non-PCM runtime
  allocations; compare against the identified idle reservation. Reopen a PCM
  locality/cache experiment only if correlated evidence on a new working set
  shows source stalls dominate; the completed DP-006 trial does not justify a
  general callback cache.

Procedures and partial results remain in the
[hardware checklist](hardware-validation.md). Use current linked maps and exact
image hashes, coherent DWT windows and physical output evidence; ordinary
foreground allocation at owned publication/retirement boundaries remains valid,
while callback/ISR allocation, blocking work and DMA in DTCM remain prohibited.

### Performance, build, and transport

- **Song-exit handoff qualification:** complete HV-005f physical MIDI/IRQ latency
  and listening beyond the shared/distinct-source timing recipes in HV-005g.
  Exercise exits immediately around section boundaries and foreground stalls:
  scheduling must stop promptly, the Project loan must survive until adoption,
  and queued edits must retain order. Measure fallback restart latency separately
  from callback capacity. Preserve the prior >90% copy-based exit findings in
  [Song attribution and confirmation](callback-performance-log.md#loaded-pattern-and-song-attribution).
- **Pattern publication qualification:** follow the
  [light-load comparison](callback-performance-log.md#2026-10-13--owned-pointer-pattern-publication)
  and [matched eight-Mono loaded comparison](callback-performance-log.md#2026-10-13--matched-loaded-pattern-publication-comparison)
  with a matched whole-copy/pointer run on the corrected keyboard-note fixture
  and isolated first-edit/Song-exit costs. The earlier default benchmark used
  silent pad triggers on keyboard Voices; its loaded timing covers live/arp audio,
  not sequencer retrigger pressure. Include
  edits immediately after replacement, queued-launch cancellation, outgoing edits,
  capture/load and Song exit through the prepared ownership handoff.
  Use `scripts/bench_pattern_swap.py`, the HIL sequencer suite and HV-005/HV-019;
  a light launch screen does not close loaded timing or physical acceptance.
  Retain the historical higher-pressure cases and complete independent output
  for the distinct-source fixture in HV-005g.
  Retain the baseline repeat's single recording clip for level/listening checks;
  callback timing success does not establish clean output.
  Reassess all performance assumptions on RT1176: copy/locality costs, code/data
  placement and IRQ/bus contention need new target measurements, not scaled Daisy
  cycle counts or inherited optimization acceptance.
- **ESP32 rendering on two draw units:** LVGL draws in software on one unit
  (`CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT=1`, no PPA, no IRAM placement). A full Voices or
  Presets grid frame takes about 118 ms, and navigation to first frame is 200-290 ms on
  the heavy pages. Try two draw units (needs LVGL's OS layer so the second unit runs on
  the other P4 core), measured with `scripts/bench_page_switch.py` on the UI-profile
  image. Then evaluate IRAM placement of the hot draw and layout paths and, separately,
  one bounded PPA retry (`display_manager.cpp` records the earlier cache-coherency
  trouble).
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
- **DSP preparation qualification — HV-005e:** extend the
  [Beads-inspired octave-table and common-reader trials](callback-performance-log.md#2026-10-13--beads-inspired-modulation-and-playback-trials)
  to the remaining physical timing/listening checks.
  Keep image-layout effects separate from algorithm cost and retain historical
  high-pressure findings. Isolate cutoff/pitch lock mapping cost before retrying
  a cache or introducing foreground-prepared Pattern data; keep callback Pattern
  ownership and lookup memory explicit. Sine LFOs, fades and integer note ratios
  are already tabulated. Repeat all placement and performance assumptions on RT1176.
  Filter tuning above 12 kHz and saturation tables need independent
  response/stability/listening checks. The HV-051 DSP audit identifies the
  ladder rational soft clip as a bounded LUT candidate. The
  [512-interval CMSIS q31 trial and cutoff cache](callback-performance-log.md#2026-10-18--ladder-cutoff-cache-and-saturation-lut-trials)
  are rejected on measured production timing; any different table must justify
  its conversions/placement and marginal-resonance decay. The optional DOC32
  conversion path remains a separate, unmeasured reader experiment.
  Keep PCM16 storage with float rendering until matched DWT evidence justifies
  a format change. Qualify silent-source filter decay and inherited FPU
  flush-to-zero state separately; the continuously sounding fixture does not
  cover denormal timing. A 64-frame / 750 Hz production trial must first resolve
  the recording path's fixed 48-frame buffers/guard and audit fixed 1 kHz
  control/timebase assumptions, then repeat full-load timing/listening checks
  and the one-hour soak. The HV-051f component benchmark excludes those paths.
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
  prepared-map summary. Revisit larger PCM working sets only if correlated
  measurements implicate source stalls: the existing
  [byte-controlled source experiment](callback-performance-log.md#2026-09-29--byte-controlled-resident-sample-memory-comparison)
  shows only a 0.54% mean gain for its small-loop fixture and does not justify
  a general callback PCM cache. Narrow the remaining pre-callback dispatch outliers:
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

- Validate the foreground WXI SDRAM reservation through cold boot, Voice
  save/load, Bank and Project workflows (HV-016k). Use current map files for
  headroom, not old SRAM percentages.
- Restore `-Og` SRAM-debug build headroom, then qualify cold boot, debugger
  halt/resume, Voice/Bank/Project persistence and failed SDRAM bring-up
  (HV-016k). On 2026-12-21 the `-Os` image links again with about 22 KB above
  the 16 KiB heap reserve: the Bank session, Project session and sample file
  job code moved to ITCM in this layout only (57.5 of 64 KB used). On it,
  `tests/hil/test_sd_alignment.py` fails 3 of 4 by design: the probe buffer is
  in D2, so the D2-to-AXI bounce takes the transfer before the alignment guard
  sees it. Run that file on the QSPI image. Keep debugger timing separate from
  QSPI capacity/soak evidence.
- Consider gating USB CDC logging only after field logging through the UART
  bridge is confirmed. Removing unused USB host IRQ linkage requires a justified
  libDaisy submodule change.
- The callback-detail profiling image (`WAVEX_PROFILE_CALLBACK_DETAIL=ON`)
  misses the 16 KiB AXI SRAM heap reserve by 3,400 bytes at `3ad98058`.
  Free SRAM or shrink the detail buffers before stage attribution is needed
  again. Ordinary profiling has 504 bytes above the reserve.

### UI and frontend maintenance

- **Menu navigation redesign (2026-12-13).** The user found navigation
  awkward and button-heavy. A softkey audit found about 50 softkey pairs
  doing an encoder's job, common actions only on Shift, and encoder pushes
  ignored on six pages. Decisions (user, 2026-12-13):
  - `NAV_A` chooses and `NAV_B` changes, with no edit mode.
  - Shift stays one-press, but holds only rare or destructive actions.
  - Stage A comes first, then the Voice editor.

  The conventions are in the
  [design brief](ui-design-constraints.md#the-paste-ready-brief). Stages, one
  commit each:
  - **A:** either encoder push works on every page; conventions recorded.
  - **B:** Voice editor (Osc, Env, Amp, Filter, Mod, LFO, Tags). Apply and
    Revert move to the normal row. Playback mode becomes a pick list,
    shared with Process as a common component. Done 2026-12-13 (7fe14830).
  - **C:** Map and Pads, Pad Sound, the Samples overlay and the Card picker.
    Done 2026-12-13 pending HIL (8af1cd17). Known gaps: the Samples overlay pages only by
    encoder (its Previous / Next keys are gone, so touch-only use cannot reach
    sample 9 onward); the sample browser page has no widget test.
  - **D:** Steps, Locks and Notes. Done 2026-12-14 pending HIL (this
    change): `NAV_B` walks the Track or pad row, Mute / Solo / Locks join the
    normal row, Play / Stop / Arm are dropped for the global PLAY_STOP key,
    and Notes' Mode and Quantize become encoder-driven cards. Known gap: a
    Locks value is changed by encoder only after a push moves the light to
    VALUE; there is no coarse step.
  - **E:** the Voices, Presets and Banks browsers, Bank Files, Projects and
    Pattern Files. Done 2026-12-14 pending HIL (this change): `NAV_B` moves a
    16-slot page, a page-number strip keeps touch access, and the `Page n/8`,
    `< Track` / `Track >`, `Open name` and `Previous 20` / `Next 20` keys and
    the Shift copies of the normal row are gone. Known gap: Load on Projects
    and Pattern Files still takes a typed name. The browse protocol lists
    only WAV, Voice and Bank files, so a list of saved Projects or Patterns
    needs a new `BrowseFilter` value and a Daisy change.
  - **F:** Perform, Arp, Mixer, the Save page and settings. Done 2026-12-14
    pending HIL (this change): Octave and Semi are encoder fields on Perform,
    All Off stays one press on the normal row, Scenes is a Mixer view with its own
    slot panel, the Save page's option cycles are encoder-driven rows, the
    settings pages lose Edit / Done and Diagnostics gains a page strip for touch.
    Known gaps: the USB import listing has no touch paging; the Diagnostics page
    strip and its smaller cards have not been seen on the panel.
  - **G:** Sample Record, Samples/Memory and its pickers, Sample Edit, Review,
    Patterns, Songs, Tracks, Polyphony and Preset Edit. Done 2026-12-14
    pending HIL (this change). Every page the redesign audited is now
    converted. Known gaps: Songs' Move up / Move down stay Shift keys (no
    encoder reorder); the Voices > Import browser mode still has Previous 20
    / Next 20 and tag keys; Sample Edit has no pinch zoom (zoom is a
    parameter).
  - **Follow-up:** Load Projects and Pattern Files from a list. Done
    2026-12-14 pending HIL: `BrowseFilter::Projects` / `Patterns` list the
    saved `.wxp` / `.wxpat` files, and Load on both pages pushes a list page
    instead of taking a typed name.

  Each stage updates its widget tests and the HIL label lookups.

- Investigate the frontend-only restart that left authoritative Track/Arp
  state unavailable until Daisy reboot (HV-034, 034-fe-restart). Reproduce and
  isolate the UART recovery failure before closing reconnect acceptance.
- Migrate remaining raw HIL/sample-edit setup to the current boot-scoped
  protocol and require complete region/loop readback before loaded-recovery
  acceptance (HV-034). The short Track-Arp runner checks do not qualify its
  unconfirmed sample-region setup.
- Add diagnostic packet delay/drop controls for HV-034 recovery acceptance.
- Add authoritative bulk Track mix and master-meter readback before exposing
  their remaining Project/Mixer indicators.

#### 8-inch display bring-up

- [ ] Investigate font sizes and vertical layout on the 1280×800 panel.
  The display adds 80 pixels of height. Evaluate content space below the
  title/status bar, page tabs and soft-buttons on the real panel.
- [ ] Check the UI v2 chrome on the panel: seven header tab chips beside the
  Settings/Diagnostics titles, the context line yielding to a status pill,
  softkey role colours under RGB565, and the Graphite palette's contrast.
- Move the Voice and Play tab bars into the header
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
- If ten-contact support is adopted, add a GT9271-capable read path; the current
  GT911 driver rejects reports above five.

### Samples, instruments, and browsing

- **Groovebox survey proposals (2026-10-07, undecided).** From the
  [survey](research/groovebox-sound-organization.md): Program Change on a
  global auto channel selecting a Pattern; opening a Project whose samples do
  not all fit with missing samples flagged instead of refusing; per-step sound
  locks drawn from the Pool; "Make unique" for a shared sound; pad settings
  (choke, output, note) kept separate from pad content. Purge-unused was
  recommended and declined by the user. Each needs a user decision first.
- **HIL coverage for resident Program Change** needs a Daisy console readback of
  Pool slots (slot, identity, name) so tests can address slots; the earlier
  card-recall block was removed from `test_bank_files.py` (2026-10-07).
- **Bank HIL after the Recall/Preload retirement (2026-10-07).**
  `test_bank_files.py` now imports with the Banks page's Add selected; those
  steps are unrun on hardware (HV-016). Its cold-PCM admission step was dropped
  because imported sounds own their samples and cannot be unloaded; restore it
  once the Pool can delete a sound.
- **Bank load optimization (2026-10-07, not started).** Every
  `BankFileJob::ReadInstrument` reopens the `.wxb` and rescans its whole index
  before seeking to one slot, and Bank import reads each selected document
  twice (preflight probe, then load), so Replace complete set on a full Bank
  costs 256 index scans plus 256 document decodes. Candidates: keep the file
  open with its validated index for the life of one job and seek straight to
  each slot (re-checking only size/identity); have the preflight collect only
  zone paths (or retain the decoded documents in sample-arena scratch when they
  fit) so the load pass does not decode again; read each distinct WAV header
  once across both passes. Measure the current full-Bank time on hardware
  first (HV-048 step 6) so the gain is known.
- **Sounds, sets and memory study follow-ups (2026-10-07, undecided).** From the
  [study](research/sounds-sets-memory.md):
  - A named **Setup** that recalls each Track's Voice choice (and chosen
    MIDI/mix/arp/allocation fields), separate from mixer-only Scenes so old
    Scenes never start changing sounds.
  - **Sample identity:** Samples are deduplicated by card path today, so a
    library WAV edited on the card can silently change a saved Project. Consider
    content identity or Project-managed immutable copies.
  - **Safe cleanup variants** distinct from removing sounds: free audition
    cache, and remove samples no working Voice references. Never drop
    zones or layers because the sequencer did not play them. The user declined
    purge on 2026-10-06; these need a fresh decision.
  - Destructive sample edits on shared audio need an explicit "new sample"
    versus "replace for every user" choice.
- Reproduce non-frame-aligned WAV data artifacts with a minimal fixture; identify
  the parser/stream fault before changing offsets.
- Define reference-aware rename/delete/reorder behavior and protocol.
- **Voice "save with samples" progress:** the copy reports only its final
  outcome through `MSG_VOICE_ZONE_SYNC`, so a multi-megabyte save looks busy
  with no progress until it finishes. Save duration has not been measured: the
  whole four-test HIL file, including a 2.7 MB copy, ran in 5.85 s (HV-036).
  Not urgent while the frontend has no control for the flag. Revisit when that
  control is built, or if 036c measures saves long enough to need a progress
  bar. Options: reuse `MSG_VOICE_STATUS` progress fields, or add bytes copied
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

- **HIL: the ESP32 console port hangs up mid-reply (2026-12-12).**
  `logs/esp32.log` shows `device disconnected (hang-up)` about every 7 s
  during a HIL run, even with one logger pair. A STATE reply that is cut at
  a reconnect loses its trailing keys. `test_grid_tap_toggles_once…` then
  fails with `KeyError: 'seqbits'` on develop 6191fd75 and on 2.S S3, and
  `softkey 'Create' has no geometry` hits `test_song_exit` intermittently.
  Bench runs that call `make logs-start` without stopping earlier loggers
  stacked six logger pairs on the port, and about 675 hang-ups followed;
  `pkill -f scripts/serial_log.py` cleared them. Find the remaining hang-up
  source (USB path, logger reconnect, or the P4's USB-Serial/JTAG). Then make
  `cmd()` detect a truncated reply (for example, with a terminating key) and
  retry it.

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
