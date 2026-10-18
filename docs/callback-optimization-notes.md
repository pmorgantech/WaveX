# Accepted Daisy callback optimizations

**Decision: 2026-09-29.** The user accepted the combined candidate measured at
**81.62% / 80.93% peak callback utilization** and requested that it be committed
so development can move on. This supersedes its earlier rejection against the
experimental 80% target. The complete experiment history remains in the
[callback performance log](callback-performance-log.md).

## Contents

- [What is retained](#what-is-retained)
- [Measured result](#measured-result)
- [Lessons and remaining validation](#lessons-and-remaining-validation)
- [Related documents](#related-documents)

## What is retained

- **Envelope-rate reuse (2026-10-18).** Each envelope caches its effective ADSR
  settings; unchanged live snapshots reuse the original rates. Sample-rate
  initialization and choke overrides invalidate the cache. Stage/level and
  sample-offset behavior are unchanged. Two loaded 48-frame / 1 kHz screens
  peak at 60.20–60.30%, against 65.02–66.16% for repeated baseline images, with
  only a small mean saving. See the
  [isolated trials and limits](callback-performance-log.md#2026-10-18--envelope-and-region-fade-preparation-trials).
  Region-fade caching is not retained; longer soak/listening gates stay open.
- **Owned admission-group cache.** The callback owns the slot state and derived
  group view. Slot mutations invalidate the view; admission still applies the
  original validation, release, stealing and choke rules. Private validation
  bypasses and held-key caches from other trials are excluded.
- **Mono/stereo render specialization.** Select the channel path outside the
  sample loop. Preserve sample values, start offsets, filter state and slice
  behavior; the host oracle compares against the original render implementation.
- **Deferred voice DSP within one callback.** Admission, group identity, RNG/age,
  envelopes, releases, chokes and event offsets remain immediate. Each pending
  slot owns its trigger parameters and trigger-time clocks/pitch state. Source,
  filter and LFO setup runs before modulation, rendering, live edits, voice
  inspection or callback exit. Replacement can supersede unobserved setup;
  rejection cannot mutate it. No borrowed prepared-map pointer or musical event
  is carried into a later callback. Init explicitly clears the pending mode/mask.
- **Selected callback code in CPU D2 SRAM.** The linker selects emitted admission,
  sorting, recording, mixer and setup bodies before the generic QSPI text rule.
  A separate section follows the first 32 KiB DMA region. Boot copies it after
  hardware/ITCM initialization and before peripheral/audio use, cleans the copied
  D-cache lines, and invalidates the instruction cache with ordering barriers.
  The post-link placement guard verifies selected bodies and section bounds.
- **Three runtime objects in the same section.** `_aeabi_uldivmod.o`,
  `_fixunsdfdi.o` and `_udivmoddi4.o` have audited post-copy first uses. Only the
  latter object's unwind sections are discarded. Startup-used libc and other
  runtime objects stay in QSPI; do not broaden selectors without auditing all
  aliases and first uses.

The data and execution ownership rules are in
[architecture §7](architecture.md#7-dma-cache-and-timing-rules-normative).
The memory caps and workload are unchanged.

## Measured result

Same combined workload: 48 frames at 48 kHz, 480 MHz, eight active voices,
16 burst Tracks, four layers, ladder filters, dual sources, loop crossfades,
modulation, live locks, MIDI expression/bursts, Mono fallback, arpeggiator,
streaming, internal recording and Pattern save/load.

| Run (UTC suffix) | Mean cycles | Peak cycles | Peak utilization |
|---|---:|---:|---:|
| 100229 | 273,702.24 | 391,771 | 81.62% |
| 100512 | 273,608.44 | 388,465 | 80.93% |

Each screen passes 135 bursts, one Pattern cycle, 960,000 recording frames,
18 complete windows / 90,000 inner callbacks, zero missing windows and zero
sampled SD underruns/drops. These are two 90-second screens. Inner threshold
windows and outer profiling intervals differ; the outer peak is retained even
when the corresponding run has no inner >=80% count.

| Image | SHA256 |
|---|---|
| Profile (measured) | `435ea62f2b9fab241db645207ea0919dcda4c3f9e4dcfcaf9ac24c4fbb684147` |
| Normal | `ee5c8febfd6805323dbe55539434243d671a2de7eccf2a57710f78e8f08a9703` |
| Detail | `3a14757203e1a6db26beeea1194dededfa8d597a130a4b53735f5522359f8b12` |

The acceptance rebuild reproduces all three binaries byte-for-byte
(`logs/accept-combined-*`); all 1,001 Daisy tests and six placement controls
pass. Host validation comprises cached/fresh admission and eager/deferred exact
sample comparisons.
must fit: normal/profile/detail ITCM is 64,000 / 64,408 / 62,872 bytes; static
DTCM is 64,960 bytes, leaving 576 bytes below the project cap.

## Lessons and remaining validation

The combination is accepted as a whole. The experiments do not establish that
every component independently improves the mean or worst case. Small code
changes affect layout, cache behavior and rare maxima. Address-matched controls
and repeated/longer runs are necessary before attributing a gain.

Deferral can skip setup, but admission, queue work and rendering remain large.
A separate detailed image skipped eight of sixteen DSP setups in its worst
selected callback. Other callbacks rendered between replacements and needed
all setup. Preserve that audio and event ordering when revisiting the design.

**DP-006 review disposition (2026-10-01):** the audit's proposed first
SDRAM-versus-SRAM experiment had already been completed on 2026-09-29. In the
[one-byte-controlled comparison](callback-performance-log.md#2026-09-29--byte-controlled-resident-sample-memory-comparison),
four interleaved runs use identical PCM and placement; SRAM improves pooled
mean by about 0.54%, while its 86.90% / 86.58% peaks remain above the 80% target.
These findings do not justify the lifetime, prefetch and fallback machinery of
a general callback cache. Retain the existing resident readers. This resolves
the proposed experiment, not locality for every sample/pitch/mixed-channel
working set. Reopen a narrowly scoped candidate only if new correlated evidence
shows source stalls dominate. Historical outer peaks also retain the DP-008
mutable-window limitation; no capacity or output gate is closed by this decision.

**DP-007 stereo preparation (2026-10-01):** `VoiceFilter::SetTuningFrom`
copies the active topology's prepared tuning into the second channel at the
existing update sites. Channel histories, mode, slope and drive remain locally
owned; changing topology resets the incoming history. Processing retains local
coefficient values, with no cross-channel pointer in the sample loop. Different
sample rates use the ordinary tuning path. Host exact-output tests preserve the
former independent preparation across modulation and transitions. See the
[matched screens](callback-performance-log.md#2026-10-01--stereo-filter-preparation-dp-007)
for the measured magnitude and image-layout limits; physical listening stays open.

[HV-019](hardware-validation.md#hv-019--note-group-allocation-policy) retains:
longer/mixed-channel capacity and soak, independent output checks on this exact
bundle, normal-mix listening, earlier partial-block output findings, and the
unreproduced SRAM/debugger fault. A clean 330-second SSL probe belongs to a
different image; it does not qualify this bundle. Acceptance of the measured
peaks authorizes continuation and does not mark those checks passed.

The [2026-10-18 ladder cutoff-cache and saturation-LUT trials](callback-performance-log.md#2026-10-18--ladder-cutoff-cache-and-saturation-lut-trials)
retain neither candidate. On the same loaded 48-frame / 1 kHz recipe, the
baseline peaks at 60.14%, the cache at 60.19%, and the CMSIS q31 LUT at 70.58%.
The LUT also changes marginal-resonance decay. Keep the original rational clip;
these results do not rule out independently measured high-cutoff tuning work.

## Related documents

- [Exact combined trial](callback-performance-log.md#2026-09-29--deferred-dsp-combined-with-grouping-render-and-runtime-changes)
- [Full optimization history](callback-performance-log.md)
- [Profiling procedure](performance_monitoring.md)
- [Remaining roadmap](roadmap.md#next-steps-and-backlog)
- [Build and flash instructions](flashing.md)
