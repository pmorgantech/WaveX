# CHOMPI source research for WaveX

**Research date:** 2026-10-01
**Status:** External reference and unscheduled proposals; no CHOMPI code imported.

CHOMPI's release contains useful sampler, slicing, wavetable and effects code for
the same MCU family as WaveX's Daisy backend. This document identifies what is
worth adapting, explains the actual algorithms, and records the ownership,
quality and timing work required before a port. Use the linked source when
evaluating a candidate; this document does not replace WaveX's feature designs
or authorize work beyond the [roadmap](roadmap.md).

## Contents

- [Recommendations](#recommendations)
- [Evidence and release scope](#evidence-and-release-scope)
- [License and reuse](#license-and-reuse)
- [Architecture and execution contexts](#architecture-and-execution-contexts)
- [TEMPO: slices, patterns and clocked delay](#tempo-slices-patterns-and-clocked-delay)
- [WAVE: wavetable playback and source handoffs](#wave-wavetable-playback-and-source-handoffs)
- [TAPE: streaming, overdub and warble](#tape-streaming-overdub-and-warble)
- [Shared DSP and interaction ideas](#shared-dsp-and-interaction-ideas)
- [Bootloader and dependency lessons](#bootloader-and-dependency-lessons)
- [Porting constraints and experiments](#porting-constraints-and-experiments)
- [Source map and related WaveX documents](#source-map-and-related-wavex-documents)

## Recommendations

**Yes, there is reusable material.** The strongest new ideas for WaveX are
TEMPO's movable slice window, WAVE's phase-preserving source transitions,
TEMPO's clocked reverse/pitch delay events, and the compact Mutable Instruments
reverb adaptation. TAPE is also a concrete reference for multi-voice SD
streaming and varispeed overdubbing. MIT permits direct code adaptation with
the relevant notices; each candidate still needs a small, measured port.

The ranking below weighs product fit, novelty relative to current WaveX, and
integration cost. It is an engineering recommendation, not a benchmark result.

| Candidate | What to take | Reuse approach | Where it fits |
|---|---|---|---|
| Movable 16-slice window | Keep a rhythmic sequence while changing the part of the sample it addresses | Adapt the metadata model and interaction; implement validated frame intervals | Phase 4 slicing |
| Frame/table transitions | Read old and new oscillator sources at the same phase during a bounded fade | Adapt the small oscillator concept after fixing phase wrapping and fade retargeting | Deferred Wavetable source, after Phase 2.5; see oscillator design |
| Clocked delay events and freeze | Reverse, retrigger and octave changes on clock edges, with explicit transitions | Extract one bounded effect first; use a separately budgeted delay arena | Phase 5 send effects; an offline variant can fit Phase 4 |
| Reverb plus freeze | Small delay network, diffusion, damping, long-delay modulation and input suppression when frozen | Compare CHOMPI's adaptation with the original MIT implementation and DaisySP | Phase 5 send effects |
| Stream onset caches and reverse block reads | Preload attack/tail PCM; reverse whole stereo frames in foreground | Use as a reference for admission-controlled streaming, with WaveX-owned jobs and rings | Existing Phase 2.5 streaming backlog |
| Prepared half-length playback variants | Reduce source consumption at high playback rates | Rebuild with a defined anti-aliasing filter and explicit asset identity | Future streaming quality/capacity experiment |
| Varispeed overdub | Write interpolated live input into the loop's source-time positions | Separate looper design required; offline tape rendering can reuse the math | Offline work in Phase 4; a live looper is unscheduled |
| Rest masks, octave mutation, A/B compare and bipolar FX controls | Make a few controls produce useful musical variation | Adapt intent and typed state; preserve existing WaveX arp, Scene and MIDI ownership | Arp additions unscheduled; Scenes/macros in Phase 5 |

WaveX already has codec/internal-mix capture, audition, WAV/sidecar saving,
arpeggiation and global LFO controls. CHOMPI is therefore more valuable for
specific DSP and interaction ideas than for replacing these subsystems.
Current implementation and physical acceptance are recorded in the
[roadmap](roadmap.md), [recording design](features/sampling-and-recording.md)
and [hardware checklist](hardware-validation.md).

## Evidence and release scope

The [official announcement][release] describes a September 2026 open-source
release accompanying discontinuation of the original hardware. It describes
the repository as a lasting archive with future maintenance unlikely. WAVE is
labelled beta. Treat this as an inspectable source release, not an actively
maintained dependency.

Code references in this document are pinned to:

- Repository: [CHOMPI-Club/CHOMPI][repo].
- Commit: [a73d732613da684e4de844619b690776f0f50ccf][commit],
  dated 2026-09-29, “CHOMPI Open Source Bundle”.
- Separate application trees: TAPE, TEMPO and WAVE.
- Separate bootloader: CHOMPI v6.4 beta; its README says this version was not
  shipped on production units, which used v6.2. [Bootloader README][boot-readme]

Research covered four workstreams: release/provenance, sampling/storage,
sequencing/interaction, and wavetable/effects/upstream origins. Seven successful
Exa searches returned 35 result entries, with substantial overlap. Direct page
fetches and inspection of the pinned checkout supplied the decisive evidence:
the release is too recent for search snippets to describe its internals well.
Two rejected setup attempts returned no results; the requested-slot count
including those attempts is 45, not 45 independent sources.

The code investigation traced application callbacks, deferred storage,
sample/window addressing, voice and arp state, wavetable loading/playback,
overdub, delay and reverb processing, presets, and bootloader changes. It
compared these with the current WaveX working tree and its canonical docs.
Source-reading observations, independently calculated memory/timing numbers,
and executed host reproductions are distinguished below.

**Verification limits:** only an extracted, unchanged WAVE wavetable class was
compiled for the targeted reproductions. The complete CHOMPI firmware was not
built or flashed. No audio listening, DWT measurements, SD latency tests,
electrical validation or hardware CAD review was performed. The inspected
application entry points have their CPU-load meters commented out; that is
not evidence of spare callback capacity. [TAPE main][t-main],
[TEMPO main][m-main], [WAVE main][w-main]

## License and reuse

CHOMPI's original work is released under **MIT**, including the firmware and
hardware work described by its authors. MIT grants use, copying, modification,
distribution and commercial sale without royalties or a requirement to publish
WaveX's source. The condition relevant to a port is retaining the copyright
notice and permission notice with copies or substantial portions. Preserve the
complete license text, including its warranty disclaimer; an acknowledgements
sentence alone is insufficient. [License][license], [authorship][third-party]

The repository does not relicense all bundled components as CHOMPI-owned MIT:

| Material | Declared license / notice | Practical consequence |
|---|---|---|
| CHOMPI-authored application and hardware work | MIT, CHOMPI Club 2026; authorship credits Electrosmith and Chase Bliss work | Retain CHOMPI's license and provenance for adapted material |
| libDaisy, DaisySP, Daisy Bootloader | MIT, Electrosmith | Preserve their notices; WaveX already uses libDaisy/DaisySP |
| coreJSON | MIT, FreeRTOS/Amazon | Preserve its notice if copied; a new JSON dependency is not needed for this research |
| Reverb, FX engine, limiter and encoder-derived work | MIT, Émilie Gillet / Mutable Instruments | Keep original file notices as well as CHOMPI adaptation provenance |
| Bundled CMSIS | Apache-2.0 | Follow its license and any applicable notices for the files actually reused |
| Bundled ST HAL/middleware/FatFs material | ST Ultimate Liberty / BSD-3-Clause as identified per file | Check the selected files' own headers and license files |
| CHOMPI name, logo, character and trade dress | Excluded from MIT | Use WaveX branding; do not suggest an official CHOMPI release |

This inventory is the publisher's declaration, not a file-by-file license audit
of every vendor or card-profile asset. Follow [THIRD_PARTY.md][third-party]
and the actual selected files. The [trademark notice][trademarks] explicitly
permits modified firmware/hardware distribution under a distinct identity.

For a future code import, record the source commit and modifications, retain
original headers/license files, add an entry to WaveX's
[third-party inventory](LICENSES.md), and include the required notices with
distributed source/firmware. Referencing an algorithm here has not added a
production dependency or imported CHOMPI assets.

## Architecture and execution contexts

### Three instruments rather than one extensible application

| Firmware | Audio model | Storage model | Important limit |
|---|---|---|---|
| TAPE | Seven streaming sample voices, plus a RAM sample buffer and looper | SD-backed playback; large RAM capture/loop regions | Streaming service latency and nearly full SDRAM reservation |
| TEMPO | Two engines: chromatic playback and slices, eight voices each | Preset samples loaded into fixed SDRAM slots | Ten-second stereo PCM16 slots; whole-bank preload |
| WAVE | Eight wavetable voices with filter/envelopes and shared effects | Wavetables loaded into SDRAM at boot | Seven loaded tables, 33 frames of 2048 float samples each |

These are separately built firmware/card environments, with duplicated support
code. The [Configurator documentation][config] explicitly says TAPE and TEMPO
need different card structures and run one at a time. Their alternative memory
layouts are not three engines that can simply be enabled together in WaveX.
[TAPE overview][t-readme], [TEMPO overview][m-readme],
[WAVE overview][w-readme]

### Callback and storage split

CHOMPI usefully separates requests for storage work from sample production,
but its “SD callback” is a **low-priority timer interrupt**, not a foreground
job. The hardware wrapper starts TIM4 with IRQ priority 15. Its callback services
file requests and other housekeeping. The audio callback processes controls,
MIDI/UI work and engine preparation as well as producing audio.
[Hardware timer][t-hardware], [TAPE main][t-main],
[TEMPO main][m-main]

The following describes CHOMPI's observed structure only; WaveX's canonical
system diagram remains in [architecture.md](architecture.md).

~~~mermaid
flowchart LR
    controls["Controls / MIDI / UI"] --> prepare["Audio callback: prepare engines"]
    prepare --> audio["Voice DSP and output"]
    prepare --> queue["File request FIFO"]
    controls --> queue
    queue --> storage["Low-priority TIM4 callback"]
    storage --> fatfs["FatFs / SD"]
    storage --> pcm["PCM rings or preloaded SDRAM"]
    pcm --> audio
~~~

The request records contain pointers to file objects, names, PCM FIFOs, reader
instances or sample-status records. This makes the prototype concise, but the
FIFO alone does not establish object lifetime, exclusive filesystem ownership,
or safe publication between contexts. The vendored FIFO returns false on a full
queue; callers must handle that result. Its indices are ordinary fields rather
than a portable acquire/release publication contract. [TAPE requests][t-stream-h],
[TEMPO requests][m-stream-h], [vendored FIFO][fifo]

For WaveX, keep storage and heavy processing in bounded Daisy foreground jobs;
keep callback-owned state separate from foreground-owned assets. The existing
recording session allocates/prepares capture storage in foreground and exchanges
callback snapshots/acknowledgements. The Sample Registry uses generations,
pins/leases and retirement. These are better integration boundaries than
CHOMPI's raw pointer request records:
[recording_session.hpp](../firmware/daisy/src/audio/recording_session.hpp),
[recording_session.cpp](../firmware/daisy/src/audio/recording_session.cpp),
[sample_registry.hpp](../firmware/shared/audio/sample_registry.hpp).

### Memory lessons

TAPE reserves two buffers of 31,694,848 bytes each: **63,389,696 bytes,
60.45 MiB**, before the other SDRAM objects. TEMPO places its sample storage
after 7,680,000 bytes used by two stereo float delay buffers, then reserves
1,920,000 bytes for recording and 28 fixed preset slots of the same size:
**63,360,000 bytes, 60.42 MiB** for those regions together. These figures are
calculated from source constants, not measured linker headroom.
[TAPE RAM][t-ram], [TAPE allocations][t-main],
[TEMPO sample layout][m-samples], [TEMPO allocations][m-main]

Fixed slots make addressing simple, but reserve the maximum for short samples
and tie preset identity to a memory layout. WaveX should retain its common arena
and registry, count active/retiring assets and render scratch explicitly, and
admit effects alongside samples rather than borrowing CHOMPI's fixed addresses.
Its current memory/stack constraints are in
[architecture §7](architecture.md#7-dma-cache-and-timing-rules-normative);
do not copy CHOMPI's placement attributes or linker assumptions.

## TEMPO: slices, patterns and clocked delay

### A movable window addressed by musical slice identity

The most useful sampling idea is small: start/end controls select a region,
then the slicer divides that region into 16 pieces. Each slice is a pointer and
length into the same resident stereo sample; no separate PCM copy is needed.
The pattern/key identity can remain unchanged while moving the window changes
the audio it addresses. This makes window position a performance control
rather than a destructive edit. [Slice bounds and subdivision][m-slices]

The implemented subdivision is:

1. Convert normalized start/end to frame positions.
2. Compute the region length.
3. Divide that length by 16 using integer division.
4. Point slice i at region_start + i × slice_length, with a stereo PCM16 byte
   offset of four bytes per frame.

The remainder is discarded. Regions shorter than 16 frames produce zero-length
slices; reversed bounds need validation before unsigned subtraction. The
source updates slice bounds directly, so this is not evidence that moving
markers under a sounding voice is click-free or lifetime-safe.
[Slice update implementation][m-slices]

**Proposed WaveX data model, not an accepted schema:**

| Entity | Fields / relationship | Required invariant |
|---|---|---|
| SliceMap | Stable source reference, runtime sample generation, region start/end, ordered marker frames | Source remains pinned while a published map or voice refers to it |
| Slice entry | Map identity and adjacent marker indices | Half-open interval [start, end), at least one frame |
| Instrument mapping | Note/pad → slice identity | Uses the existing Instrument/Zone relationship; no new owner of PCM |
| Published playback view | Immutable map generation and validated source descriptor | A playing voice retains its admitted view across foreground edits |
| Analysis result | Proposed marker set from a foreground render/analysis job | Cannot silently replace a user-edited or newer map |

For equal slicing, markers computed as start + floor(i × length / count),
i = 0…count, cover the entire region, including its remainder. Use sufficiently
wide arithmetic. Either reject a region shorter than the requested count or
explicitly reduce the count; never publish empty intervals.

Example: a 1003-frame region split 16 ways should end exactly at its original
end marker, rather than losing 11 frames through 16 × floor(1003/16).
This is an independent improvement to CHOMPI's shape, not its source code.

Persist source paths/dependency identity and marker frames, not SDRAM pointers
or runtime generation numbers. Separate marker/window edits from destructive
audio rendering. A voice can finish using the old immutable map, or switch
through an explicitly designed fade; the policy must be visible in the feature
design. This fits [Phase 4](roadmap.md#phase-4--offline-editing-and-mangling)
and [offline sample editing](features/offline-sample-editing.md), whose analysis
jobs can already be designed to output markers rather than new PCM.

### Rhythmic variation as separate state

TEMPO combines held-note ordering with five fixed 20-step rest masks,
per-engine divisions, latch, and a probability of octave mutation. Ordering
modes include press order, up, down, ping-pong and random. The rest masks are
literal patterns; they are **not an implemented Euclidean generator**.
Its randomness is not general probability per sequencer step.
[Arpeggiator definitions and mutation][m-arp]

The useful decomposition is:

- The note/slice sequence answers “which item?”
- The rest mask answers “should this clock edge trigger?”
- The clock division answers “when?”
- A bounded mutation answers “which octave or event variation?”

This can make slice performance interesting without adding a new full
sequencer. WaveX already has callback-owned arp runtimes and press identities.
Keep those and consider rest masks/seeded mutation only as later additions;
do not replace the current implementation with TEMPO's vectors.
[WaveX arp runtime](../firmware/daisy/src/audio/arp_runtime.hpp),
[arp design](features/arpeggiator.md)

There is a concrete reason to adapt intent rather than copy the entire class:
the audio callback calls arp Prepare, which processes key requests; addKey
uses vector push_back with no observed pre-reservation. Capacity growth can
allocate in the callback. Ping-pong direction also uses function-static state
instead of an explicit per-engine field.
[Callback call][m-main], [Prepare/addKey/state][m-arp]

A WaveX extension should use fixed capacity, per-Track state and a defined
PRNG seed. Define seed/reset/persistence semantics and how changing the mask
or mode interacts with transport restart, recording and note release.

### Quantize control changes, but retain WaveX's clock engine

In free-running mode, TEMPO defers division changes and applies them at the
master interval boundary. This is a useful performance rule: a knob movement
can request a new division without cutting the current musical interval in
half. MIDI-sync mode changes divisions through a different immediate path, so
do not assume one consistent quantization policy across both modes.
[Clock manager][m-clock]

Its incoming-clock estimator averages 24 tick intervals and low-pass filters
the interval estimate. It includes an empirical delay correction. That is a
reference for a specific product's feel, not evidence of a general PLL or of
validated dropout/reconnect behavior. Also, the internal tempo convention uses
12 clock ticks per base interval: multiplying its internal tempo by 12 does
not alone prove incorrectly generated MIDI PPQN. Avoid transplanting those
units or compensation terms.

For WaveX, apply any new quantization policy to the existing transport and
tempo follower, with explicit boundary/reset rules and physical MIDI-clock
acceptance. [MIDI sync design](features/midi-sync-tempo-follower.md),
[sequencer_transport.hpp](../firmware/daisy/src/sequencer/sequencer_transport.hpp),
[tempo_follower.hpp](../firmware/daisy/src/sequencer/tempo_follower.hpp)

### Clocked reverse/pitch delay and freeze

The active granularDelay implementation is closer to a playable,
event-driven delay than to a general time-stretch engine. It uses two delay
voices; an unused kMaxGrains = 12 constant does not establish a running
12-grain scheduler. Events select retrigger, reverse, octave-up or octave-down
reading, using signed playback rates such as ±1, 2 and 0.5.
[Delay voice and event processing][m-delay]

Two distinct transitions matter:

- An event change crossfades old/new read states over 1024 frames:
  **21.33 ms at 48 kHz**.
- A delay-division change fades between old/new delay read positions over
  256 frames: **5.33 ms at 48 kHz**.

Those durations are calculated from the code's constants. They are not
measurements of CPU cost or proof that every rapid retarget is continuous.
Its stereo read offsets are fixed at 960/480 frames, corresponding to
20/10 ms at 48 kHz. [Delay constants and transitions][m-delay]

Freeze uses a second ring containing wet output. Normal operation records
into the relevant rings; locking suppresses normal buffer evolution and
replays captured material. A through-zero transition is used for the toggle.
The live and frozen stereo float rings together cost **7,680,000 bytes,
7.32 MiB** at the source's ten-second size.
[Delay freeze path][m-delay], [Allocated buffers][m-main]

Worth adapting:

1. Represent a delay read state and its pending transition explicitly.
2. Admit an event on a clock boundary.
3. Crossfade between bounded read states; define repeated-change behavior.
4. Keep feedback, wet level and freeze capture as separate controls.

Do not describe this as independent pitch/time stretching: changing the read
rate changes pitch, and the source does not provide a phase-vocoder, WSOLA or
transient-preserving stretch pipeline. A future WaveX live port belongs in the
Phase 5 send-effect budget; an offline rhythmic mangling recipe can instead
use Phase 4's render transaction. Neither requires importing the entire TEMPO
engine or its SDRAM layout.

## WAVE: wavetable playback and source handoffs

### Oscillator algorithm

WAVE stores 33 single-cycle frames of 2048 float samples per table. Its
oscillator advances a phase accumulator by frequency × 2048 / sample_rate,
linearly interpolates adjacent samples within the selected frame, and wraps
the cycle. Changing a frame or table starts a 960-sample transition.
[Wavetable oscillator][w-tables]

During a transition, it reads the outgoing and incoming frame at the **same
phase** and linearly mixes them. The outgoing pointer is retained even across
a table change. This is the transferable idea: preserve oscillator phase and
retain both assets until the transition finishes, rather than replace a
pointer underneath a sounding voice.

It is not a continuous two-dimensional wavetable scanner. Frame selection is
discrete, with a fade when selection changes. WaveX's proposed WT_POS source
should support fractional frame position: phase interpolation within each
adjacent frame, followed by interpolation across frames. That continuous
position and an asset-change fade are different operations.
[WaveX oscillator source design](features/oscillator-sources.md)

A fade costs extra source reads while active. Two oscillator sources across
many voices can multiply that cost. Keep table leases for both sides, count
simultaneous transitions in admission/performance tests, and define behavior
when a table is replaced, an Instrument is unloaded, or a third change arrives.

### Loader and import contract

The loader scans root .wav filenames, sorts them, and loads up to seven tables.
It seeks to byte **136** and reads 33 × 2048 × sizeof(float) bytes per table.
That is a specific card/export layout, not a general WAV import parser or a
guarantee that arbitrary Serum files share that header.
[Loader][w-tables], [WAVE card format][w-readme]

Calculated resident cost:

| Representation | One table | Seven tables |
|---|---:|---:|
| Source float32 layout | 270,336 bytes / 264 KiB | 1,892,352 bytes / 1.805 MiB |
| Hypothetical q15 layout | 135,168 bytes / 132 KiB | 946,176 bytes / 0.902 MiB |

The q15 row is a design comparison, not an implemented CHOMPI mode or a
claim of equal quality. It would require quantization/error and output tests.

WaveX should use its existing
[RIFF chunk parser](../firmware/shared/wav/wav_header_parser.hpp) plus a distinct
wavetable validator: format, channel count, finite values, frame dimensions,
payload length and declared import metadata. Failure must prevent admission
of an invalid table. Decide how to generate band-limited levels offline;
linear interpolation alone does not provide high-note anti-aliasing.

This reinforces the existing **typed Sample/Wavetable boundary**. A table
frame is periodic oscillator data, not an ordinary sample Zone with a different
loop flag. Table identity, source lifetime, frame-position modulation and
anti-alias preparation belong in the deferred oscillator design, which remains
after Phase 2.5 rather than a new current-phase commitment.

### Two verified source defects

These are small host reproductions using the unchanged wavetable class
extracted from the pinned WavetableManager.h, with platform includes omitted.
They ran inside wavex-devcontainer:latest using C++17 and GCC's undefined-
behavior sanitizer. They are not complete firmware tests or hardware findings.
The temporary harness was compiled with:

~~~sh
g++ -std=c++17 -O1 -g -fsanitize=undefined -fno-sanitize-recover=all \
    wavetable_probe.cpp -o wavetable_probe
~~~

The fixtures and calls below specify the two cases; the temporary harness is
research evidence, not a new WaveX firmware test or imported oscillator.

**Exact phase wrap.** PopSample wraps only when phase is greater than 2048.
At 48 kHz and 93.75 Hz, the increment is exactly four; after 512 samples phase
equals 2048. The next read indexes element 2048 of a 2048-element row before
wrapping. The sanitizer reported:

~~~text
phase before next read: 2048.0; legal row indices: 0..2047
runtime error: index 2048 out of bounds for type 'float [2048]'
~~~

The probe used a zero-filled 33 × 2048 table, Init(48000), setFrequency(93.75),
then 513 PopSample calls. This establishes the boundary defect independently
of any assumptions about musical presets. A port needs a proven phase range
and wrapping for every admitted increment, including exact boundaries;
single-subtraction wrapping also needs a bounded increment contract.
[Phase update][w-tables]

**Crossfade retargeting.** When a fade is below 50%, the class keeps its
original source and fade progress while replacing the destination. This avoids
one restart pattern but can still jump because the new destination differs
from the old destination at that phase.

With constant test frames A = 0, B = 1, C = -1 and zero frequency, start A→B,
render 240 of the 960 fade samples, then select C:

~~~text
retarget at 25%: before=0.248958 after=-0.250000 jump=-0.498958
~~~

These deliberately simple fixtures expose a discontinuity; they do not measure
its audibility with factory wavetables. A robust port needs a bounded policy:
for example, finish/coalesce transitions, or explicitly retain enough state
to fade from the current mixture. Merely preserving the old pointer does not
guarantee continuity. [Frame/table retargeting][w-tables]

## TAPE: streaming, overdub and warble

### Sequential PCM rings, reverse reads and onset caching

Each streaming reader has an 8192-word PCM16 FIFO: **16 KiB of usable audio**,
4096 stereo frames, or **85.33 ms at 48 kHz and unity rate**. Seven such rings
provide 112 KiB of usable PCM, before FIFO sentinel storage, metadata and the
16 KiB file workspace. Refilling below one-quarter leaves approximately
1024 stereo frames, **21.33 ms at unity rate**, before exhaustion.
[Ring constants][t-stream-h], [Refill policy][t-reader]

That margin shrinks with pitch and shared service contention. It is a design
parameter to compare, not proof of seven safe streams on WaveX. The manager
handles one queued request per invocation; the source does not establish an
admission policy based on measured worst-case SD latency.
[File manager][t-stream]

Useful details in the reader:

- Integer source position plus a fractional interpolation position avoids
  storing a whole long-file cursor in one float.
- Forward refill is sequential; reverse playback seeks/reads blocks and
  reverses **whole L/R frame pairs**, preserving channel order.
- Idle preparation can cache the start/end region for a subsequent trigger.
- Read/seek/open requests are tracked to avoid issuing identical work each
  sample. [Sample reader][t-reader], [Reverse block copy][t-stream]

These are pertinent to WaveX's open **concurrent streamed voice** work. The
current singleton SD/ring path must first acquire explicit voice admission,
foreground service priority, source/job identities, cancellation and retirement,
and a measured latency budget. Give a new stream a prepared onset rather than
make an audio callback wait for its first SD read. Measure high-pitch and
reverse consumption alongside recording, imports, browse and render jobs.
[Streaming backlog](roadmap.md#phase-25--sampler-instrument-layer)

Avoid copying the failure behavior: when the reader is short of samples it can
return its last output, rather than expose a well-defined fade/error policy.
Request failure is reported through a separate debug FIFO, and queue insertion
failure can be ignored by callers. WaveX needs bounded retry/cancel semantics
and explicit starvation/recovery telemetry, not successful enqueue assumed
from an unchecked call. [Reader starvation][t-reader],
[File results][t-stream], [FIFO full behavior][fifo]

### Prepared high-rate variants: useful idea, inadequate conversion

TAPE can choose an associated _double file at high combined playback rates,
using roughly half the source stepping against a file made half as long.
The switch includes source-position scaling. Preparing a cheaper playback
representation can reduce streaming pressure without changing the musical
pitch target. [Variant selection][t-reader]

However, FileCopier creates the variant by retaining four bytes for one stereo
PCM16 frame and advancing eight bytes: **decimation by two with no low-pass
filter in that path**. High-frequency source content can alias. Original plus
half-length variants also consume about 1.5 times the PCM storage before
headers/metadata. [Variant generation][t-copier]

A useful WaveX experiment would compare an offline, filtered decimation
variant with baseline reading at high pitch. Use CMSIS-DSP kernels where they
cover the conversion, document filter response and boundary padding, retain
the original, and key the prepared asset by source identity/generation and
conversion recipe. Demonstrate both sound quality and actual SD/callback
savings; “smaller file” alone is not a capacity result.

### Varispeed overdub in source time

The RAM sampler separates signed playback speed, integer read/write heads
and fractional progress. During overdub, old source frames are collected and
rewritten with a decay gain plus interpolated live input, then limited back to
PCM16. Reversal changes traversal direction; control transitions use fades.
[Sampler overdub][t-sampler], [Looper states][t-looper]

Conceptually, for each visited source frame:

~~~text
new_loop_frame = limit(old_loop_frame × overdub_feedback
                       + interpolated_live_input × input_envelope)
~~~

The significant detail is *where the write happens*: live input is mapped
onto source positions swept by the varispeed head. A half-speed pass visits a
different amount of source time per wall-clock interval than a double-speed
pass. The feedback therefore behaves per traversal of a stored frame, not
as a speed-independent decay constant per second.

That can be desirable tape behavior, but the control should promise the
correct meaning. Define whether a future “decay” knob specifies gain per pass
or time in seconds; a time-based choice needs conversion using loop length
and traversal speed. This is an algorithm/model lesson, not an authorization
to introduce a live looper.

WaveX's internal-mix capture already handles recording a fresh take. Mutable
overdub is a different ownership contract: a looper cannot mutate Sample Pool
PCM still shared by Instruments or an offline render. Use a private loop
buffer with explicit playback/save/export transitions. An offline tape-speed
render fits the existing immutable-input/private-output job model.
[Recording session](../firmware/daisy/src/audio/recording_session.hpp),
[Resident renderer](../firmware/daisy/src/audio/resident_sample_render.hpp)

### Warble as smooth random delay motion

Warble selects random target delay lengths, moves a shared delay control
toward each target with a one-pole smoother, and blends the delayed stereo
signal with the dry signal. Both channels use the same moving delay, preserving
coherent stereo timing while the delay motion changes pitch.
[Warble implementation][t-warble]

Its two 1024-float delay lines cost **8 KiB** of sample storage. Targets range
roughly 100–980 samples, or 2.08–20.42 ms at 48 kHz. Random target frequency
and smoothing produce irregular wander; this is not a calibrated model of
tape capstan wow/flutter or of a particular vintage sampler.

The implementation uses a function-static PRNG, ignores the Init sample-rate
argument in its hard-coded time step, and relies on global zero-initialization
for some state. Adaptation should initialize every field, own the seed,
normalize time/rate by sample rate, and define dry/wet phase behavior.
An offline vintage-effect recipe is the smallest fit; a live send effect
requires its own Phase 5 timing measurements.

## Shared DSP and interaction ideas

### Bipolar filter mapping

The DJ filter runs low-pass and high-pass sections in series on each channel.
Its cutoff control increases the low-pass coefficient below the centre and
raises the high-pass coefficient above it, with cubic control curves and
bounded coefficient ranges. This is a useful compact performance control.
[DJ filter][w-filter]

The underlying BasicMMF uses two recursively updated states and resonance
feedback proportional to r + r/(1 − f), where f is a normalized coefficient.
It exposes low-pass, high-pass and band-pass outputs. Its Init argument does
not establish a frequency-in-Hz conversion or sample-rate calibration.
Thus its knob response is an empirical coefficient mapping.
[BasicMMF][w-mmf]

There is no new measured reason here to replace WaveX's filter models.
WAVE also updates oscillator frequency and filter controls per sample for
each processed voice, and computes shared pitch-LFO exponentiation in its
sample loop. Measure those paths before copying their update rate or float
math. Any WaveX filter experiment belongs with the existing
[filter research](features/virtual-analog-filters.md), library comparisons
and callback budget. [WAVE processing][w-engine]

### Compact Mutable Instruments reverb and freeze

CHOMPI's reverb is an MIT adaptation of Émilie Gillet's design. The source
describes a Griesinger/Dattorro topology: four input all-pass diffusers,
followed by two feedback branches with further all-passes, long delays and
low-pass damping. CHOMPI modulates the long delays; the input all-pass
modulation code is commented out. [CHOMPI reverb][m-reverb],
[upstream Elements reverb][mi-reverb]

The FX engine packs delay storage into a compile-time ring allocation with
16-bit stored samples and floating-point processing. Its 32768 uint16 entries
cost **64 KiB** before state. This is compact for the topology but is not a
q15-only DSP pipeline. [FX engine][m-fx-engine]

Freeze raises feedback toward unity, suppresses new input, and removes damping
as its freeze parameter approaches one. This is a useful sustained-texture
control. It needs explicit ramping, bounded gain and output tests to avoid
clicks or runaway tails; a formula with unity feedback is not stability
evidence for every input/state.

The CHOMPI application places the reverb in DTCM. That placement cannot be
copied into WaveX: the delay buffer alone equals WaveX's 64 KiB static DTCM
ceiling, before the existing hot state. Compare a small DaisySP candidate,
the upstream algorithm and CHOMPI's modifications; then choose size/placement
using measured DWT cost, output quality and the canonical stack/memory budget.
[TEMPO objects][m-main], [Memory constraints](architecture.md),
[Performance measurement](performance_monitoring.md)

### Smoothing and stereo dynamics need careful units

CHOMPI frequently uses one-pole smoothing of the form
y += coefficient × (target − y). For per-sample updates, the exponential
time constant is:

~~~text
tau_seconds = -1 / (sample_rate × ln(1 - coefficient))
~~~

At 48 kHz, coefficient 0.001 is about **20.82 ms**, not the approximately
one-millisecond interpretation in a WAVE comment. Coefficients 0.0002 and
0.0001 correspond to about 104.16 ms and 208.32 ms. If a smoother is applied
once per block or per source frame visited, its effective wall-clock time
changes again. Copy the desired time/response, not a magic coefficient.
[WAVE control smoothing][w-engine], [Overdub smoothing][t-sampler]

TEMPO's SimpleCompressor links stereo gain but derives detection from the sum
of the channels. Opposite-polarity L/R signals can cancel in the detector even
when each channel has substantial energy. That makes it a poor general output
protection design. A future stereo dynamics module should deliberately choose
max-channel peak, combined power or another documented detector and test
anti-phase input. Prefer existing library kernels/candidates before a new
scalar dynamics implementation. [SimpleCompressor][m-compressor]

### Bipolar effects controls and A/B performance state

WAVE maps one master FX control to delay on one side and reverb on the other.
TEMPO has a dry centre band and different delay behaviors on either side.
This is useful interface economy: one reachable control moves through
musically distinct states, while feedback/time remain separate.
[WAVE FX control][w-engine], [TEMPO effect control][m-delay]

For WaveX, implement the intent as named macro destinations and calibrated
curves, with the dry midpoint explicit. Empirical gain compensation in CHOMPI
is a reference for listening comparisons, not a transferable calibration.
Keep the normal individual parameters available for saved Instruments/Scenes.
The UI design constraints and [Phase 5](roadmap.md#phase-5--performance-and-polish)
own any eventual panel/touch design.

TEMPO's StateSaver stores A/B states for each engine, including control values,
sample choice, pattern/rest/division/latch and note sequences. It also mirrors
shared-effect values into the other engine's state. A/B comparison is useful
for improvisation and evaluating an edit, but the source's mixed shared/local
ownership and copied vectors should not become WaveX's Scene format.
[StateSaver][m-state]

WaveX should keep Instrument sound edits, Track performance state and
Song/Scene references distinct. Define which fields compare/copy, which persist,
and when recall becomes effective. Reuse the existing Apply/Revert and Scene
contracts rather than introducing a second whole-device preset owner.
[Track and patch model](features/track-and-patch-model.md),
[Scenes design](features/scenes-and-performance.md)

### Portable settings and card preparation

CHOMPI's options and presets are readable JSON, and its browser Configurator
generates a complete card bundle. Defaults are installed before parsing.
This is a useful onboarding idea: validate assets/settings on the computer
and produce a predictable SD layout. [Configurator][config],
[OptionsManager][m-options], [PresetManager][w-presets]

The firmware serialization is more fragile than that product idea. Options
are written again during initialization; serializers append strings into fixed
buffers, and preset identity includes array positions/control indices.
This is not a power-loss-safe transaction or a self-describing interchange
schema. WaveX should retain its existing versioned file/settings ownership
and recovery rules. A future desktop card validator/bundle tool can emit
those formats without changing device state ownership or requiring a new
on-device JSON library. [Settings ownership](features/settings-ownership.md)

## Bootloader and dependency lessons

CHOMPI's v6.4 beta bootloader documents useful reliability improvements:
flash pins/status are brought into a known state, QSPI setup failures are
checked, and DFU flash work is deferred out of the immediate receive path.
Its file lists distinguish upstream bootloader code from CHOMPI board support.
[Bootloader changelog][boot-changelog], [libDaisy patch notes][boot-patch],
[Bootloader source][boot-source]

These are worth comparing against the installed WaveX boot path, but **do not
flash the CHOMPI bootloader onto WaveX**. Its power/codec/LED behavior and boot
version additions are board-specific. The source does not establish a tested
power-fail rollback system for WaveX.

Upstream already merged bootloader v6.4 I/O improvements on 2026-02-23,
addressing flash-operation timeouts after repeated large firmware rewrites.
That is an upstream reliability change, not unique new CHOMPI DSP.
[Upstream pull request 691][daisy-691]

At research time, WaveX's libDaisy submodule was v8.1.0 at
9498417add4a4c76bc10737d5e9f43750a4da639; its QSPI source already has
PreInit and DefaultStatusRegister logic. Thus the report does not recommend
blindly backporting CHOMPI's older driver. A library revision also does not
identify the bootloader actually installed on a physical board.
[WaveX QSPI source](../firmware/daisy/libs/libDaisy/src/per/qspi.cpp),
[Flashing and image identity](flashing.md)

All three CHOMPI applications depend on their own modified libDaisy v5.4.0:
custom boot information/USB identity, TAPE timer/MIDI changes, and TEMPO/WAVE
timer and UART transmit changes. The publisher explicitly warns that pristine
upstream is not behaviorally equivalent. In particular, removed UART
interrupt guards are not a general fix to copy into WaveX's UART transport.
[Dependency adaptation notes][third-party]

The applications also use BOOT_SRAM and their own compiler/optimization
settings. Their ability to fit/run is not evidence that WaveX should move all
code into SRAM, enable global -O3, alter interrupt masking or weaken cache
discipline. Respect the current
[architecture](architecture.md), [callback evidence](callback-performance-log.md)
and [Daisy coding guide](daisy_rt_audio_coding_guide.md).

## Porting constraints and experiments

### Concrete reasons a wholesale transplant would fail

These observations apply the existing
[project principles](project-principles.md); they are not a request for an
unrelated CHOMPI cleanup.

| Observed source behavior | WaveX principle / constraint | Concrete failure mode |
|---|---|---|
| TEMPO arp vector growth reachable from audio Prepare | 1: audio first; 2: determinism | Hidden allocation makes callback duration and heap behavior unbounded |
| FatFs/storage work in a timer ISR | 1, 2, 3: bounded audio and responsibility | Interrupt-context storage latency complicates scheduling and filesystem ownership |
| Pointer-bearing requests and directly mutable sample/window state | 5: one owner; 6: immutable flow | Lifetime/publication cannot be established by queueing a pointer alone |
| Fixed near-full SDRAM layout and DTCM reverb placement | 2, 4: determinism and hardware boundaries | Collides with WaveX's arena, render scratch, stack reserve and current hot state |
| Exact WAVE phase-wrap out-of-bounds read | 1, 2 | Invalid periodic read at an ordinary admitted frequency; reproduced on host |
| Retargeted fade can jump | 1; explicit transition contract | A knob change can create an output discontinuity; reproduced with test frames |
| Raw frame decimation for _double files | 9: library reuse; 10: measure first | Aliasing can be mistaken for a valid playback optimization |
| Disabled load meters and no measurements supplied for WaveX's workload | 10 | Voice counts/mean load are incorrectly treated as worst-case capacity evidence |
| Whole-engine/fork import ahead of acceptance | 8: incremental; 11: architecture before features | Adds overlapping owners/dependencies and moves work beyond the current gate |

Use the relevant source sections above for the call paths and evidence.
Queue/placement observations are static review findings; they were not
reproduced as crashes on a CHOMPI device.

### Small experiments when their roadmap work is authorized

| Experiment | Smallest useful deliverable | Evidence required before adoption |
|---|---|---|
| Slice model | Metadata-only equal/marker map over an existing resident Sample Pool entry | Full coverage of remainder; tiny/invalid region handling; immutable edit handoff; save/load/source identity; listening and Phase 4 gate |
| Wavetable core | HAL-free periodic oscillator plus admitted immutable table descriptor | Exact wrap, large/invalid increments, frame/table retargets, finite input, antialias quality, q15/float comparison, two-source worst-case DWT |
| Delay event | One clocked reverse or octave event over an explicitly sized private ring | Block-size-independent timing, retrigger/retarget/freeze continuity, stereo correctness, memory budget and full-load DWT/output |
| Reverb | One measured send instance with explicit storage/initialization | Tail/gain/freeze stability, anti-phase input, numerical limits, placement and full-load callback/soak |
| Streaming cache | Prepared onset plus one additional admitted stream | Worst SD stalls, high-pitch/reverse use, simultaneous recording/render/import, cancellation/reuse identity, starvation telemetry, zero-underrun soak |
| Prepared variants | Filtered half-rate asset produced by a foreground render job | Spectral/alias error, marker mapping, source invalidation, card/RAM budget and measured I/O reduction |
| A/B/rest-mask UX | Typed state change through existing arp/Scene ownership | Exact recall/restart/record semantics; persistence; physical timing and controls |

Model entities, identity, ownership and valid transitions first. Any adopted
feature needs its own canonical design update, wire round-trip tests if it
extends the protocol, changelog entry, and actionable hardware-validation
entry when implementation reaches that gate.

**Current priorities remain open:** Phase 2 callback capacity and one-hour
soak; recording signal/listening/save/reboot/loaded SD recovery (HV-030 and
HV-001j); arp physical MIDI-clock/recording/persistence/pressure (HV-031);
global LFO/locks/diagnostics (HV-032); and browser/load recovery (HV-034).
Retain the historical 85.3713% and 86.5040% findings and the user's specific
continuation exceptions. This research does not close or supersede any of
those gates. The latest workload-specific evidence remains in the
[roadmap](roadmap.md) and [callback log](callback-performance-log.md).

## Source map and related WaveX documents

All CHOMPI repository references below use the inspected commit, rather than
moving branch links. Ranges identify the implementation to investigate,
not a claim that every line was dynamically exercised.

| Source group | Files worth opening first |
|---|---|
| Release/provenance | [Announcement][release], [root README][repo], [LICENSE][license], [THIRD_PARTY.md][third-party], [TRADEMARKS.md][trademarks] |
| TAPE storage | [FileStreamingManager.h][t-stream-h], [.cpp][t-stream], [SampleReader.h][t-reader], [FileCopier.h][t-copier], [FIFO.h][fifo] |
| TAPE loop/DSP | [Sampler.h][t-sampler], [LooperEngine.h][t-looper], [RamBuffer.h][t-ram], [Warble.h][t-warble] |
| TEMPO sample/arp | [SampleManager.h][m-samples], [SliceEngine.h][m-slices], [ArpeggiatorSequencer.h][m-arp], [clockManager.h][m-clock], [StateSaver.h][m-state] |
| TEMPO DSP | [granularDelay.h][m-delay], [reverb.h][m-reverb], [fx_engine.h][m-fx-engine], [SimpleCompressor.h][m-compressor] |
| WAVE | [WavetableManager.h][w-tables], [subtractiveEngine.h][w-engine], [DJFilter.h][w-filter], [BasicMMF.h][w-mmf], [PresetManager.h][w-presets] |
| Execution contexts | [TAPE main][t-main], [TEMPO main][m-main], [WAVE main][w-main], [hardware.h][t-hardware] |
| Bootloader | [README][boot-readme], [CHANGELOG][boot-changelog], [LIBDAISY_PATCH.md][boot-patch], [bootloader.cpp][boot-source] |
| Upstream references | [Mutable Instruments Elements reverb][mi-reverb], [Daisy bootloader I/O change][daisy-691] |

WaveX references:

- [Architectural constitution](project-principles.md),
  [architecture and memory/real-time rules](architecture.md),
  [implementation order and gates](roadmap.md).
- [Typed oscillator sources](features/oscillator-sources.md),
  [Instrument model](features/instrument-model.md),
  [offline editing/render jobs](features/offline-sample-editing.md).
- [Arpeggiator](features/arpeggiator.md),
  [MIDI sync](features/midi-sync-tempo-follower.md),
  [Scenes/macros](features/scenes-and-performance.md).
- [Daisy coding guide](daisy_rt_audio_coding_guide.md),
  [performance monitoring](performance_monitoring.md),
  [hardware acceptance](hardware-validation.md),
  [third-party licenses](LICENSES.md).

[release]: https://www.chompiclub.com/opensource
[config]: https://www.chompiclub.com/config-tool
[repo]: https://github.com/CHOMPI-Club/CHOMPI/tree/a73d732613da684e4de844619b690776f0f50ccf
[commit]: https://github.com/CHOMPI-Club/CHOMPI/commit/a73d732613da684e4de844619b690776f0f50ccf
[license]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/LICENSE
[third-party]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/THIRD_PARTY.md
[trademarks]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/TRADEMARKS.md
[t-readme]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tape/README.md
[m-readme]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tempo/README.md
[w-readme]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-wave/README.md
[t-main]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tape/code/src/chompi_main.cpp
[m-main]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tempo/code/src/chompi_main.cpp
[w-main]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-wave/code/src/chompi_main.cpp
[t-hardware]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tape/code/src/hardware.h#L414-L438
[t-stream-h]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tape/code/src/FileStreamingManager.h
[m-stream-h]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tempo/code/src/FileStreamingManager.h
[t-stream]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tape/code/src/FileStreamingManager.cpp
[t-reader]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tape/code/src/SampleReader.h#L398-L1096
[t-copier]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tape/code/src/FileCopier.h#L90-L131
[fifo]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tape/code/libs/libDaisy/src/util/FIFO.h
[t-ram]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tape/code/src/RamBuffer.h
[t-sampler]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tape/code/src/Sampler.h
[t-looper]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tape/code/src/LooperEngine.h
[t-warble]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tape/code/src/Warble.h
[m-samples]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tempo/code/src/SampleManager.h
[m-slices]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tempo/code/src/SliceEngine.h#L406-L601
[m-arp]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tempo/code/src/ArpeggiatorSequencer.h
[m-clock]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tempo/code/src/clockManager.h
[m-delay]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tempo/code/src/granularDelay.h
[m-state]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tempo/code/src/StateSaver.h
[m-reverb]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tempo/code/src/reverb.h
[m-fx-engine]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tempo/code/src/fx_engine.h
[m-compressor]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tempo/code/src/SimpleCompressor.h
[m-options]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-tempo/code/src/OptionsManager.h
[w-tables]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-wave/code/src/WavetableManager.h
[w-engine]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-wave/code/src/subtractiveEngine.h
[w-filter]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-wave/code/src/DJFilter.h
[w-mmf]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-wave/code/src/BasicMMF.h
[w-presets]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-wave/code/src/PresetManager.h
[boot-readme]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-bootloader-v6.4-beta/README.md
[boot-changelog]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-bootloader-v6.4-beta/CHANGELOG.md
[boot-patch]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-bootloader-v6.4-beta/LIBDAISY_PATCH.md
[boot-source]: https://github.com/CHOMPI-Club/CHOMPI/blob/a73d732613da684e4de844619b690776f0f50ccf/firmware/chompi-bootloader-v6.4-beta/shared/bootloader.cpp
[mi-reverb]: https://github.com/pichenettes/eurorack/blob/master/elements/dsp/fx/reverb.h
[daisy-691]: https://github.com/electro-smith/libDaisy/pull/691
