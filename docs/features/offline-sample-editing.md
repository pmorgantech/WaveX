# Offline Sample Editing & DSP Mangling — Design

**Status**: Standalone non-destructive persistence and the first Phase 4 render
operations (trim, PCM16 gain, normalize, fade print, reverse, loop renders and
EII preparation at 27,778 Hz and Emax/DSS-1/Mirage capture recipes) are implemented. The remaining destructive
operations below remain target design in `roadmap.md`.
**Resident workflow, 2026-09-29:** basic PCM processes now render a separate
resident version, publish it to the selected zone and retain one Undo point.
Keyboard audition uses the Voice immediately; saving is separate. EII preparation uses 27,778 Hz; independent Interpolated/Held selection is available on Voice → Osc → Shift (bench acceptance open). Compression/excitation remain planned processors.
**Core rule** (from `architecture.md` §1/§6): destructive sample editing and DSP mangling are **offline render jobs**. They never run in the audio callback, and playback must continue glitch-free while a render is in progress.

Sample Edit's non-destructive audition uses `MSG_SAMPLE_AUDITION` (see the
[wire contract](inter-mcu-protocol.md)): the backend resolves a Pool id to its
card file and current metadata, then previews it through the singleton stream.
Audition never changes Track bindings. Samples without a usable card path
cannot use this preview path; a future RAM-only audition needs its own owner.

## 1. Why offline

Time-stretch, pitch-shift, granular processing, and even simple normalize-over-a-3-minute-file cannot be bounded to the 1 ms audio block budget on a 480 MHz M7 that is also mixing 8 voices. Instead of complicating the real-time path with best-effort DSP, we split the world:

- **Real-time (non-destructive, always available)**: playback rate/pitch interpolation, start/end/loop points, per-voice filter/level/envelopes, slice triggering. These are parameters, not data edits.
- **Offline (destructive, rendered)**: anything that produces new sample data. Output goes to a new file (or new sample-RAM object); the source is never modified in place.

## 2. Edit model

### Standalone edits (as-built)

Sample Edit requires confirmed metadata from the current backend boot. Link
expiry, reboot or missing metadata retires its markers, pending drag/seam work
and waveform; choose a resident sample again after recovery. Both endpoints
check the [boot identity](inter-mcu-protocol.md#sample-boot-identity-protocol-11)
for marker/seam commands, including commands queued before a reboot.

Sample gain follows the same dB law in resident playback and streamed audition:
-24 dB attenuates rather than mutes, 0 dB is unity, and +12 dB amplifies.
The streaming producer uses the vendored CMSIS q15 scale kernel with a Q13
coefficient and saturates PCM overflow; the callback does no gain conversion.

Sample Edit's shifted **Save** opens a confirmation screen and stores trim,
loop, crossfade, gain, fades and the metadata channel mode in `<complete WAV filename>.wxs`
(for example, `Kick.wav.wxs`). **Save As** asks for a new basename and copies
the entire original WAV byte-for-byte plus those edits into the same directory.
With the default Range All, Level Keep, Fades Keep and Reverse Off selections,
Save As makes an unchanged copy. Names contain 1–47 ASCII letters, digits, spaces, hyphens or underscores, with
no leading/trailing spaces; the backend appends `.wav`. Existing targets are
never overwritten. Save As leaves the current sample and Track bindings alone;
load the new copy through Browse. It does not crop, normalize or bake gain into PCM.

The sidecar is a WXCF 1.2 type-8 document (1.0/1.1 remain readable), defined and tested in
[`sample_file.hpp`](../../firmware/shared/wxcf/sample_file.hpp). It stores file
geometry and edit parameters, excluding runtime IDs, paths, names and Pool
ownership. Byte 43 is reserved and must be zero; it held the EII preparation
tag until 2026-12-12, and sidecars carrying that tag no longer load. Bounds and geometry must validate before any edit is applied.
Geometry matching detects length/format changes, not replacement PCM with
identical geometry; this version has no content hash. Missing sidecars mean
unedited defaults. Invalid or unreadable sidecars fail loading instead of
silently playing a different region. A valid `.wxs.bak` can recover a missing
or invalid final sidecar; I/O errors are surfaced.

Fresh standalone WAV loads, newly imported Voice dependencies and
nonresident stream opens restore the sidecar. An already resident Pool record
keeps its session edits. Project recall uses its captured sample edits and
ignores external sidecars, preserving the Project snapshot's authority.

The Daisy foreground job owns a metadata snapshot and all file handles.
Save As reads/writes at most 4 KiB per pump; callback PCM is unchanged.
The job stops the singleton audition stream, cancels waveform work and excludes
competing storage mutations. Existing resident voices can finish; note-off and
transport Stop remain available. The UI polls correlated status and never
replays a save automatically after lost replies or reconnects. An SD peripheral
I/O failure attempts a lower clock only after the job closes its handles,
keeping 4-bit mode; the failed save remains visible and requires an explicit
retry. Remount can fail after a bus fault; automatic recovery remains open in
[HV-025](../hardware-validation.md#hv-025--standalone-sample-saves).
Boot/insertion starts at the configured fast rate again.

Every output is closed successfully before publication. Save writes a uniquely
named temporary sidecar, renames the prior valid final to `.wxs.bak`, then
publishes the temporary file. The backup is retained until the next save.
Save As publishes its sidecar first and its copied WAV last. Failed operations
remove only files owned by that operation. An interrupted copy can leave an
orphan sidecar or uniquely named temporary file, which blocks name reuse until
inspected/removed on a computer. FAT publication of a WAV/sidecar pair is not a
power-loss-atomic transaction. See [HV-025](../hardware-validation.md#hv-025--standalone-sample-saves)
for the passing two-board save/recall checks and remaining physical recovery
work; host tests do not establish card durability.

### EII preparation (as-built groundwork, 2026-09-28)

Use **Key Map / Pad Map → Shift → Process → EII prep**. The foreground job
renders a new **27,778 Hz** buffer and publishes it to the selected zone with
one-step Undo. Save is separate. The old native-rate Save As mu-law operation
was removed on 2026-12-12.

Since 2026-12-10 the recipe follows the hardware path documented by the
service manual and the open-source eii-emu (GPL-3.0, built from the service
schematics), emu2utils' e2codec and ConvertWithMoss:

- **Rate:** 10 MHz / 360 = 27,777.8 Hz (an 8254 channel timer); stored as
  27,778 Hz. It was 27,700 Hz before, 4.8 cents flat.
- **Input filter:** an AMI S3528 switched-capacitor low-pass, 7th-order
  elliptic, programmed for 12.5 kHz while sampling. Modelled as 0.1 dB ripple
  and 51 dB stopband (`sampler_input_filter.hpp`), folded into the capture
  kernel like the Mirage's CEM3328.
- **Coding:** the AM6072 mu-255 DAC codes the prediction error of a
  switched-capacitor leaky integrator, `y[n] = 50/51 · (y[n−1] + dac[n])`, in a
  closed loop (e2codec's encoder; the integrator's components set 50/51). The
  integrator output is the sound. G.711's 132-bias levels are exactly 4× the
  AM6072's, so PCM16 32124 is the DAC's full scale 8031.
- **Level:** the integrator limits slope, not level. A scan pass finds the
  largest per-sample step `|x[n]/f − x[n−1]|`, stereo-linked, and sets it to
  DAC full scale, like an input gain set just below slope overload. The same
  scan's peak sets one stereo-linked output gain, so filter overshoot never
  clips before normalization; the output then saturates at PCM16 full scale.

The coding noise therefore follows the signal's slope. A host harness measures
SINAD on −1 dBFS tones of 70 dB at 100 Hz, 51 dB at 1 kHz, 39 dB at 5 kHz and
33 dB at 10 kHz; plain mu-law PCM gave a flat 38.7 dB. Silence stays zero. No
dither is applied. The scratch workspace (169 KB) comes from the sample arena
and is released on completion, cancellation or failure. Work yields in bounded
chunks.

The live buffer and saved WAV remain **PCM16**, so this gives no packed-8-bit
RAM saving. They contain the decoded integrator output at 27,778 Hz. Duration
is rounded to the nearest output frame; markers are mapped to output boundaries,
and collapsed regions/loops are rejected. Root tuning is unchanged. No emulator
has been verified against a real unit; DAC nonlinearity, noise and the
playback reconstruction filter are not modelled.

The result carries no preparation tag; its name and rate identify it. The
`SAMPLE_META_EII_PREPARED` provenance flag was removed on 2026-12-12, with no
legacy load: the sidecar and Project bytes that stored it are reserved zero,
and files that still carry the tag fail to load.

All filtering, normalization and companding are foreground work; playback reads
already decoded PCM. Listening, panel flow, recovery and concurrent-render timing
remain open in [HV-043](../hardware-validation.md#hv-043--eii-offline-preparation-and-tagging).

### Resident process workflow (as built, 2026-09-29)

Open a populated **Key Map / Pad Map → Shift → Process**. Turn the encoder or
tap a row in the operation list: Normalize, Reverse, Trim, Print gain, Print
fades, or a Mirage/EII/Emax/DSS-1 capture recipe. Then press Process or click
the encoder. A spinner, a bar and the percentage track the job. The job
renders a separate PCM16 buffer, then switches only the selected zone. Play keys
to hear the result; Undo restores the previous binding without an Accept step.
Shift → Waveform selects the current result in Sample Edit. The existing saved
render/review workflow remains available for file exports and loop rendering.

One foreground edit job and one Undo point are retained across page navigation.
A subsequent successful edit replaces Undo; cancellation/failure preserves it.
A replaced Instrument or changed sample binding invalidates that history.
Other zones and Tracks keep their original samples, including shared imports.
Already sounding notes keep their PCM; new notes use the published result.
Edits and Undo mark the Voice edited; saving clears its saved sound state.

The Pool now tracks internal leases independently of user pins and Track use.
Replaced versions are retired, not freed at publication. Foreground collection
waits for idle keys, voices, arpeggiator and transport, then uses the existing
callback stop acknowledgement before reclamation. Long uninterrupted performance
can therefore retain multiple retired versions; no-space errors preserve the
current sound and Undo. This adds no DSP or new work inside the callback.

Save sample writes the current PCM and sidecar into `/wavex/edits` under a new
name. Voice, Bank snapshot and Project saves first materialize pathless
sample dependencies through the same foreground writer. Project sample metadata
is captured after those paths exist. A failed save retains the resident sound
and Undo; already published dependencies may remain on the card for reuse.
Normalization uses one peak across both channels; reverse preserves whole frames,
Trim rebases metadata, and printed gain/fades clear their metadata controls.
Print fades refuses an active playback crossfade. Compression, excitation and
resident loop rendering remain extensions to this shared lifecycle.

Host tests cover the transaction, private output, shared-source retention,
cancel/stale completion, save failure, Project dependencies and UI polling.
Device compilation is distinct from panel/listening/performance acceptance;
[HV-043f](../hardware-validation.md#hv-043--eii-offline-preparation-and-tagging)
remains open.

### Additional sampler capture recipes (as built, 2026-09-29)

The recipes in [`sampler_capture_recipe.hpp`](../../firmware/shared/audio/sampler_capture_recipe.hpp)
describe capture conversion only. They reuse the bounded foreground polyphase
FIR, CMSIS-DSP dot products and the resident transaction above. Coefficients
are generated once per admitted job in leased sample-arena scratch, not in the
callback. The destination keeps its actual sample rate; frame duration, markers
and zone overrides are remapped before publication.

| Process choice | Stored rate | Converter approximation | Level policy |
|---|---:|---|---|
| EII prep | 27,778 Hz | 8-bit mu-255 closed-loop DPCM, 50/51 integrator | Step-based coder gain; stereo-linked peak normalization |
| Emax-inspired | 27,778 Hz (also 10,000, 15,625, 20,000, 31,250 and 41,667 Hz: 8 MHz/N) | Closed-loop log-DPCM: AM6072-law byte per difference, leaky accumulator (0.9805, gain 0.4375), output truncated to the 12-bit DAC | Step-based coder gain; stereo-linked peak normalization |
| DSS-1-inspired | 32,000 Hz (also 48,000, 24,000 and 16,000 Hz) | Uniform signed 12-bit levels in PCM16 | Preserve input level |
| DSS-1-inspired, DAC 10/8/7/6-bit | 32,000 Hz | The 12-bit word with its low bits dropped (rounds toward −∞) | Preserve input level |
| Mirage-inspired | 29,412 Hz | Uniform signed 8-bit levels in PCM16, −127..+127 | Preserve input level |

Linear conversion rounds to the nearest representable signed level, saturates
at converter limits, uses no dither and preserves exact silence. Quantization
can remove sufficiently quiet content; Normalize remains an explicit separate
process. Metadata gain is retained for the linear recipes. Rate and PCM are
authoritative on Save/reload; no new recipe identity tag or on-disk version is
introduced.

The common 64-tap capture filter is tabulated at 128 fractional phases; each
output sample blends the two nearest phases (2026-12-10). Nearest-phase
selection alone limited the resampler to 70 dB SINAD at 1 kHz and 50 dB at
10 kHz. With blending, a host harness measures ~94 dB, the PCM16 floor, from
100 Hz to 12 kHz, and the 12-bit recipes reach their 73 dB ideal at −1 dBFS.

**Modelled input filters (2026-12-10).** Where a machine's input filter is
documented, the recipe samples through it instead of a brick wall, so content
above the recipe's Nyquist aliases as far as that filter allows. The capture
kernel is the source band's windowed sinc convolved with the filter's impulse
response. That response comes from sampling the filter's continuous-time
frequency response at 1,024 points (`sampler_input_filter.hpp`). For a
band-limited source this is equivalent to running the analog filter at an
unlimited oversampling rate; a bilinear IIR at the source rate would put a
4-pole filter's 20 kHz attenuation at −47 dB instead of −17.7 dB.

| Recipe | Input filter | Basis |
|---|---|---|
| Mirage-inspired | CEM3328, four identical poles at 15 kHz, no resonance: −1.8 dB at 5 kHz, −6.4 dB at 10 kHz, −12 dB at 15 kHz | Musician's manual parameter 74 fully open (50 Hz–15 kHz, 24 dB/octave); MAME `enmirage.cpp` routes the sampled input through a voice CEM3328 |
| EII prep | S3528 7th-order elliptic, 12.5 kHz passband edge, 0.1 dB ripple, 51 dB stopband | EII service manual; eii-emu's analysis of the OS 3.1 sampling setting |
| Emax-inspired | RF5609 7th-order elliptic (the S3528 prototype), passband edge at 0.45 × the recipe rate | Service manual names the RF5609 clocked by a timer; the cutoff ratio is undocumented, so 0.45 is an assumption |
| DSS-1-inspired, every rate and resolution | Fixed 20 kHz low-pass, modelled as a 4-pole Butterworth: −0.5 dB at 12 kHz, −3 dB at 20 kHz | Service manual: an op-amp filter (IC67/IC68) fixed at 20 kHz for all four rates, so 32, 24 and 16 kHz captures alias; its order is undocumented, so the Butterworth is an assumption (2026-12-12) |

The capture adds the filter's group delay (42 µs for the CEM3328) without
moving markers. Band-limiting the analog response to the source band gives
it pre-ringing before t = 0, which matters where the filter is still open
at the source's Nyquist (the DSS-1's 20 kHz filter is −4 dB at 22.05 kHz).
The kernel keeps 16 taps of it (2026-12-12); dropping them had cost the DSS-1
model 0.2–0.4 dB. The capture workspace borrowed from the sample arena is
169 KB for every recipe (33 KB before), sized for a 256-tap response. Host tests hold the Mirage recipe's tone gains within
0.15 dB of the analog model.

These are creative approximations, not measured circuit emulations. The common
filter does not reproduce each machine's analog input/output
filters, converter nonlinearity, noise, internal coding or clock timing. Stereo
support extends the original mono capture concept. Interpolated/Held remains
independent and is never selected by processing or Undo. Compression/excitation
and an Ensoniq EPS/EPS-16 Plus/ASR-10 recipe remain separate decisions.

Primary source grounding: the [E-mu Emax owner's manual](https://www.vintagesynth.com/sites/default/files/2017-05/EmaxManual.pdf)
gives the nominal 28 kHz setting as 27,777.8 Hz; its
[service manual](https://www.cyborgstudio.com/wp-content/uploads/usermanuals/EmaxServiceManual_text.pdf)
specifies 12-bit converters and distinguishes internal compression from
companding. The E-chip's 2:1 compression is log-coded DPCM (2026-12-12): the
recipe encodes in a closed loop against the decoder ConvertWithMoss uses,
`y = 0.9805 y + 0.4375 level`, with AM6072-law levels. Those constants were
fitted to spectra, not documented, so the recipe stays "inspired" until a RAM
dump of a known input confirms them. Like the EII, the coder's gain is set
from the largest per-sample step and the result is peak-normalized. The 12-bit
ADC ahead of the coder is not modelled (its noise sits far below the DPCM's).
At 10 and 15.625 kHz the elliptic response outlasts the 256-tap response
limit for high-rate sources and is faded at its tail. See
[hardware research](vintage-sampler-math.md#hardware-research--2026-12-11). Korg's [DSS-1 brochure](http://korgforums.com/support/brochure/DSS-1_1986_Brochure.pdf)
and published [Making It Happen guide](https://audiopro.r-massive.com/Korg/Korg_DSS-1_Making_It_Happen_(REVAMP).pdf)
ground the 12-bit sampling system; this preset selects its 32 kHz capture mode.
The DSS-1 can lower a patch's DAC resolution to 10, 8, 7 or 6 bits
([Sound On Sound review](https://www.soundonsound.com/reviews/korg-dss1)); the
four variants print that into the capture. The service manual confirms the
mechanism: HC08 gates zero the word's low bits at playback, so the bits are
dropped, not rounded, and the offset is half a step. The sample's number
format, and so the offset's sign, is undocumented. The setting is a live
per-patch playback parameter on the hardware; these recipes print it.
The [Ensoniq Mirage musician's manual](https://www.deepsonic.ch/deep/docs_manuals/ensoniq_mirage_dsk-1_dsk-8_musicians_manual.pdf)
rounds the default to 30,000 samples/second in its overview, but parameter 73
(Sample Time Adjust) defines the default as a 34 µs period, 29.4 kHz: the
DOC32 scan rate, so a default-rate sample plays at its root note one frame per
scan. The recipe uses 29,412 Hz (2026-12-10; 30,000 Hz before, which skipped a
frame about 574 times a second at the root note). Uniform 8-bit quantization
is this recipe's explicit approximation, not an EII compander. Levels stop at
−127 because the chip's offset-binary code 0 marks the end of a sample.

Host checks cover source rates, chunk identity, silence, quantizer bounds,
anti-alias attenuation, marker mapping, shared-source ownership, Save and Undo.
Physical/listening, recovery and concurrent-render acceptance remain at
[HV-043h](../hardware-validation.md#hv-043--eii-offline-preparation-and-tagging).

### Immediate offline edits with Undo (target, 2026-09-29)

This is the common workflow for **all operations that produce PCM**: EII
preparation, normalize, compression, excitation, trim, gain/fade printing,
reverse, resampling and later mangling. Processing is an edit, not Save As.
There is no separate Accept step or compulsory preview mode. After a successful
render, play the edited sound from the keyboard through the current Voice;
**Undo** restores the previous sound. Save/Save As persists the current result.
Compression and excitation are requested operations, not implemented processors.

#### Data and ownership

| Entity | Source of truth | Constraint |
|---|---|---|
| Edit target | Track, oscillator, stable zone slot, expected binding revision and source Pool ID | Replace only the addressed binding; selecting a shared Pool sample must not silently edit other Instruments or zones |
| Render request | Operation, validated parameters, source geometry/metadata snapshot and source identity | Immutable after admission; a correlated request ID prevents duplicate processing |
| Candidate version | New Pool identity, separate PCM16 allocation, actual rate, frame count, remapped markers and preparation provenance | Foreground-owned while rendering; never mutate source PCM or expose partial output |
| Undo record | Previous binding and its sample metadata/zone overrides, playback setting, dirty state and retained sample identity | Retains the previous buffer independently of user pins and Track ownership |
| Published sound | Complete prepared binding snapshot referring to the finished candidate | Callback consumes immutable state; no render work or reclamation in the callback |
| Saved asset | WAV/sidecar path assigned after successful persistence | A pathless edited sample remains playable and visibly unsaved; a Pool ID is never persisted as file identity |

The initial scope is a selected zone/sample within the current oscillator.
Processing a whole multisampled oscillator is a later explicit batch operation,
with complete admission and publication for the batch. Standalone Sample Edit
can update its selected Pool version without assigning an arbitrary Track;
keyboard audition requires an explicit Voice/zone editing context.

Use a bounded, initially one-operation Undo record for the active edit context.
A subsequent successful process replaces that record; a failed or cancelled
process preserves it. Page navigation must not discard it.

**A/B (as built 2026-12-10).** Processing never alters the original: the
result is a new Pool copy, named `<source> <operation>` (for example
`kick Mirage`), and Save stores it as a new file under that default name. The
Undo record keeps leases on both the original and the copy, so either can be
bound at once. On Process, slot 0 offers **Hear original** or **Hear
processed**, naming the version a press binds. A swap changes only the
zone's binding, so the next notes play the other version; sounding notes keep
theirs. **Undo** from either version returns to the original and drops the
copy. Processing again starts from the version you hear: from the original it
replaces the copy, from the copy it chains, and the pair becomes copy / new
copy. A leased version is not garbage, so swaps clear the retirement flag the
binding change sets; the collector would otherwise stop every Track on each
press to find that out. Before this, each Process also cost one such stop. The UI exposes the
operation name, for example **Undo EII prep** or **Undo Normalize**. Additional
history/Redo is separate work with an explicit RAM budget.

The existing `InstrumentSoundUndo` retains sound parameters only. It cannot own
this history without a new sample-lifetime contract. Pool `used_by` bits and
the user pin alone also cannot represent an Undo hold. Add explicit foreground
leases for source, candidate and Undo ownership; every unload, eviction,
Instrument replacement and Project transition must honor them. Old PCM stays
allocated until neither bindings nor Undo/job leases need it **and** the existing
callback retirement/stop acknowledgement proves no sounding voice or prepared
map can still reference it. Never free it merely because a new map was published.

#### Process, publish, undo, save

1. Snapshot the addressed binding and metadata. Reserve the complete destination
   plus bounded scratch while preserving the current sound and Undo buffer.
   Insufficient RAM fails visibly before changing either; do not fall back to
   editing a playing buffer in place or silently clear Undo to make room.
2. Render in bounded foreground chunks while the current sound keeps playing.
   Cancellation and failure release only candidate resources. Competing edits
   of the target are rejected or invalidate the job by revision; never attach a
   late result to a replacement Instrument or a newly selected Track.
3. Validate the complete output, prepare the replacement binding, then publish
   it through the immutable handoff. The new sample is current and the Voice
   is dirty; refresh the waveform/rate/markers. Subsequent keyboard notes use
   it without a Save, Assign or Accept action. Already sounding notes retain
   their existing snapshot; do not exchange their PCM pointer mid-note.
4. Undo restores the preceding binding, markers/overrides, preparation and
   playback settings through the same handoff. It restores only this edit's
   state, preserving unrelated sound edits made since. Dirty-state bookkeeping
   must compare revisions, not blindly clear a Voice-wide flag.
5. Saving an unsaved result writes its PCM and metadata, then publishes its
   durable path. Voice/Project saving must materialize those dependencies
   before persisting references. A failed save preserves the playable edit and
   Undo. Save does not re-run processing or silently discard Undo. Never overwrite
   a shared source asset as an incidental consequence of saving the edited sound.

The wire contract and status/readback for these transactions belong in
`protocol.h` and its round-trip tests before engine/UI integration. Reconnects
query authoritative state; they do not repeat an uncertain mutation. The
current file-copy job and streamed review player do not supply RAM keyboard
audition or this ownership model.

#### EII preparation and independent playback choice

The EII recipe uses **27,778 Hz**: input filtering and rate conversion →
stereo-linked peak and slope scan of the resampled result → closed-loop DPCM
→ normalization → PCM16 candidate. The resampler preserves root pitch and duration to output-frame
rounding; region/loop indices and explicit zone overrides are remapped to the
new frame grid. Validate collapsed short loops rather than publishing invalid
bounds. Filtering state and fractional resampler position persist across chunks.
Normalization follows resampling so filter peaks cannot clip the quantizer and
quiet material uses its full range. Silence remains zero. Keep the real output
rate in the asset; do not convert it back to 48 kHz before playback.

**Interpolated / Held** is a separate oscillator playback setting, carried into
each source's prepared state and persisted with the Voice. EII conversion
preserves the current playback choice; selecting a mode does not re-render PCM.
An oscillator's mode applies to all its zones. Held initially means the explicit
host-grid sample-and-hold approximation described in
[the playback research](vintage-sampler-math.md), not exact historical DAC timing.
Both modes use the source-rate/pitch accumulator. Decode remains offline.

The [Emax, Korg DSS-1 and Mirage capture recipes](#additional-sampler-capture-recipes-as-built-2026-09-29)
now use this boundary. Use it for a future **Ensoniq**
profiles, each with independently specified capture rate/filter and quantizer.
Confirm which Ensoniq model the request's “ops” denotes before defining it.
Do not make these aliases for EII mu-law or claim hardware accuracy without
primary documentation and listening evidence. Ship EII first; the common edit
and Undo lifecycle must not depend on the selected profile.

This design supersedes the earlier mandatory A/B/Accept and file-backup Undo
proposal. The legacy native-rate Save As wire operation remains compatible.
Implementation order and callback measurement gates are in
[Phase 4](../roadmap.md#phase-4--offline-editing-and-mangling).

### Playback channels

The **CHANNEL** tile selects Recorded, Left, Right or Mono Sum `(L+R)/2`.
Recorded preserves stereo; the other modes select one mono signal. A mono
source remains mono in every mode. Streamed audition sends mono to both
stereo outputs. Resident notes apply the sample selection before the
Voice oscillator's Mono setting and reserve one render channel for a
mono result, two for stereo. Held notes retain their trigger snapshot;
subsequent notes use the edited selection. The current audition restarts
with the confirmed edit, matching other sample edits.

Channel selection changes neither source PCM nor absolute markers. The
waveform revision advances so cached traces cannot retain the old mapping.
Single traces are labelled Mono, L, R or `(L+R)/2`; stereo retains L/R lanes.
Save/Save As and Project snapshots already persist this metadata field.
Snap and numeric seam checks continue to inspect native source L/R, even
when the selected waveform shows one channel.

### Stereo markers, seam checks and playback crossfade

Touch a parameter tile to select it for the navigation encoder; its push
advances focus. Drag anywhere on a tile, including its fill bar and knob, to
adjust it. Region and loop handles use the continuous waveform while held;
choose **Regular / Seam** in the LOOP card while looping is enabled. Regular
keeps loop markers in the continuous waveform; Seam aligns end | start for
inspection and encoder editing. Active drags retain their coordinate system
until release. Enabled loop marker edits retain the 256-frame streaming minimum.
Saved recordings accept metadata edits while Recording remains visible;
unfinished takes and render/Undo leases remain protected.

Focus START, END, LOOP START or LOOP END, then use **Shift → Snap**.
The Daisy searches at most 512 source frames either side of the marker.
A stereo candidate must cross zero in **both native channels** at the same
frame boundary; a zero endpoint counts. The mono sum is never used to find a
stereo crossing. Among candidates, choose the lowest worst-channel endpoint
magnitude, then the nearest position, then the earlier position. If no shared
crossing exists, leave the marker unchanged. Trim and minimum loop bounds
constrain the search. The wire API permits a radius up to 2048 frames.

A request carries the content generation and complete expected edit. The
backend rejects a stale edit or missing sample instead of snapping newer
markers. The UI holds further marker edits until that correlated reply or a
two-second timeout; it never automatically replays the mutation. A timeout is
not proof that a snap failed. Check the markers before retrying.

Focus CROSSFADE or either fade control, then use **Shift → Check Seam**.
The two waveform halves display **raw** audio using the selected channel mode at exclusive loop end
and loop start. The numeric check reports the crossfaded source jump separately
for each channel as a percentage of full-scale PCM amplitude, before gain,
region fades and Voice processing. It does not certify an inaudible splice:
slope, phase, transients and listening still matter.
Crossfade does not rewrite the displayed waveform or its content generation.

CROSSFADE defaults off and accepts 0–20 ms, in one-millisecond steps. The
actual overlap is bounded to 2048 source frames, half the loop length, and a
remaining loop period of at least 256 frames. An overlap shorter than two
frames is off; the info strip shows the effective overlap in frames. Over
those final N frames, linear complementary weights blend the outgoing tail
with the first N loop frames, using exactly the same ramp for both channels.
At exclusive loop end, playback resumes at `loop_start + N`; the repeating
period is therefore `loop_end - loop_start - N`, **shorter than the raw loop**.
The blend has exact endpoints and cannot boost identical correlated signals.
It can attenuate opposing phase; audition before saving. Region fade-out is
suppressed while crossfade is active so it does not fade the blended seam to
silence. Region fade-in is capped to finish by the resumed loop head, so later
passes do not restart that fade and introduce another level discontinuity.

Resident voices hold immutable crossfade parameters per trigger; an edit
changes subsequent notes. Streaming audition uses a fixed 32 KiB foreground
loop-head cache (8 KiB used by Stage A stereo; capacity includes TDM8), populated
through the existing aligned SD staging buffer in at most two reads. Blending
precedes gain, fades and resampling. Editing the
current audition reopens it and discards queued PCM from its old markers;
other auditions and Track bindings are unchanged. Neither path modifies source
PCM or allocates an additional voice. Existing samples and older files default
to crossfade off. Standalone sidecar 1.1 and Project 1.4 retain the setting;
Project recall remains authoritative over external sidecars.

Physical seam listening, display interaction and callback-load evidence are
tracked in [HV-026](../hardware-validation.md#hv-026--stereo-snap-seams-and-crossfade).
These checks do not close the larger Phase 1.5 gate.

### Oversized samples

The Daisy owns resident admission. The frontend does not refuse a load by
comparing container size with cached free RAM: resident path reuse needs no new
PCM allocation, file headers are not PCM, and the allocator can change before
a request arrives. Free-memory telemetry remains diagnostic.

Resident loading is all-or-nothing. Never report a truncated prefix as the
complete sample, evict another Track implicitly, or reinterpret absolute
markers relative to a partial buffer. If the complete allocation cannot be
admitted, retain the current Pool/Track state and report the load failure.
Browser streaming can audition files that do not fit RAM, but Sample Edit
requires a resident Pool identity and the complete sample in RAM. File-backed
editing is out of scope by user decision on 2026-09-21; it is not a Phase 1.5
gate requirement.

### Destructive edits (trim, level, fades and reverse as-built; other operations target)

Save As offers `Range: All/Trim/Loop` and a cycling `Level: Keep/Gain/Norm`, defaulting
to Range All and Level Keep on each
entry. With Range Trim,
the Daisy writes a canonical PCM WAV containing only the selected START–END
frames. It supports the source's mono/stereo PCM16/PCM24 geometry and copies
sample bytes without changing gain or channel selection. The new sidecar
resets region bounds to the complete rendered file, rebases an enabled loop
when it lies inside the selection, and otherwise disables looping. Gain,
fades and channel mode remain non-destructive metadata. Gain On applies the
saved sample-wide gain to PCM16 using the same CMSIS-DSP q15 scale kernel as
streaming audition, then resets gain metadata to unity. It can be combined
with Trim; a PCM24 source is refused for Gain. Level Norm first scans the
selected PCM16 range for its absolute peak, then uses CMSIS-DSP q15 scaling
to print that range to full-scale peak. Silence stays silent. Normalize ignores
the saved gain and resets output gain metadata to unity; Trim can be combined
with it. Gain-only and Normalize-only outputs retain the original region and
loop bounds. `Fades: Print` applies the saved region fades to PCM16 in the
same bounded render, alone or with Trim and either Level mode. It clears fade
metadata on the copy so playback does not fade twice; samples outside the
saved region remain byte-for-byte unchanged when Trim is Off. An active loop
crossfade is refused because its playback fade rules differ. `Reverse: On`
reorders complete mono/stereo PCM16 or PCM24 frames in bounded backward
reads. It can combine with Trim, Level and fade printing. The new sidecar
mirrors the region and loop bounds and swaps fade-in/out durations; if fades
were printed, both durations are zero. The source is never rewritten. Both passes yield
after each block of at most 4 KiB. The source, Pool
identity, current Track bindings and held voices are unchanged; load the new
file through Browse. The existing correlated status reports progress and
completion, and the source file job's temporary WAV/sidecar publication and
failure cleanup apply. Only one storage job runs at a time.

`Range: Loop` changes the action to **Render loop**. It extracts one repeating
period of the enabled PCM16 loop, using the same native mono/stereo crossfade
weights and overlap limits as playback. With overlap N, the output starts at
`loop_start + N` and ends at the exclusive `loop_end`; the final N frames blend
against the original loop head. With crossfade off, it simply extracts the loop.
The new sidecar loops the complete output and clears crossfade and region fades;
gain and channel selection remain metadata. This mode intentionally omits the
source's attack/release region. It requires at least 256 source loop frames.
Level, Reverse and fade-print options reset and disable while Range Loop is
selected; their combinations remain available for All/Trim. PCM24 loop rendering
is not supported. Output uses the same cancel, progress, collision and publication
path as other renders. The source and current Track assignments are unchanged.

Crossfade rendering reads only the current chunk's matching loop-head span into
the existing fade scratch, then restores the source cursor. There is no whole-file
or whole-loop allocation. A pump reads at most two 4 KiB spans and writes one,
with smaller chunks chosen by the DWT feedback below. All work is foreground-only.

The Save As page offers Cancel only after correlated status confirms the job
is active. It sends the active request ID, then waits for the terminal
`CANCELLED` status. Daisy closes handles and removes only temporary files it
owns. Leaving the page does not cancel or replay an operation, and link loss
does not imply cancellation succeeded.

This establishes chunked PCM publication with adaptive DWT feedback on scan
and copy chunks. Each job begins at 4 KiB; a step over 2 ms
halves the next chunk down to a 512-byte floor, while eight steps under 1 ms
double it up to 4 KiB. The maximum measured step cycles and overrun count are
logged when a job completes. This is feedback, not a hard deadline: FatFs
open/close/rename and an individual SD transfer can exceed 2 ms even at the
minimum chunk. The singleton audition stream still closes at save admission.
Stream high-water scheduling, other FX and bulk assignment replacement remain
open.
Card portability, interruption recovery and loaded playback are in
[HV-039](../hardware-validation.md#hv-039--trim-rendered-sample).
Slice/choke persistence and the remaining render pipeline are future work.

### Review and assign a saved render (as-built)

After this page confirms a successful Save As, **Shift → Review copy** opens
the saved path beside the source sample identity. **Load result** explicitly
loads the saved WAV into the Pool through the existing correlated resident-load
path. It requires enough free RAM and a resident-playable PCM16 file. A failed
review load does not modify the saved file; check Browse if the path or card
is unavailable. The result stays pinned in the Pool after leaving the page, so the
normal Pool controls own its later unload.

**A: Source** and **B: Result** request the singleton streamed audition using
their Pool identities and current metadata. They restart their own regions;
this is listening comparison, without synchronized transport or loudness
matching. **Stop** and page exit request preview stop. No automatic audition,
load retry or Track replacement follows a save, timeout or reconnect.

**To Voice** opens the cursor Voice's assignment editor with the result
selected; choose a pad/key zone and press **Assign sample** there. Its normal
Voice readback and edit checks still apply. Loading for review and switching
A/B never change Track assignments. Lost connections expire the retained Pool
identities, and leaving the review page requires an explicit result reload on
re-entry. The source must be reopened from Sample Edit after its identity expires.
Listening, panel interaction and loaded sequencing acceptance remain in
[HV-039](../hardware-validation.md#hv-039--trim-rendered-sample).

The saved-render review above is the current file-first workflow. Its target
replacement is [immediate editing with Undo](#immediate-offline-edits-with-undo-target-2026-09-29):
render to a new resident version, publish to the addressed binding, then save
separately. A filesystem backup is recovery data, not the in-session Undo record.

## 3. Render scheduler (Daisy main loop)

The main loop is already cooperative (`PumpWavIO`, link servicing). Renders join it as a chunked state machine:

```
while (job.active) {                       // one call per main-loop iteration
    read chunk (≤ N frames) from source    // resident PCM; SD input requires stream arbitration
    process chunk (CMSIS-DSP kernels)      // budget-bounded, see below
    write chunk to private destination    // RAM edit buffer; export/save uses a temp file
    update progress counter (report every ~250 ms)
    yield                                   // return to main loop
}
```

**Budget target**: keep render steps near 2 ms, measured with DWT. The current
adaptive chunk only bounds PCM work in scan/copy phases; FatFs and SD latency
cannot be preempted. The hard ≤2 ms rule remains a target until measured on
hardware and storage scheduling is redesigned.

**Priority rule**: if streaming playback is active, `PumpWavIO` runs first each loop; render steps are skipped whenever any stream's prebuffer is below its high-water mark. Renders are throughput-elastic; playback is not.

**Memory**: render scratch is the dedicated partition defined by `kRenderScratchBase` / `kRenderScratchBytes` in `firmware/daisy/src/sdram_layout.h`. The final 4 MiB also contains the Sample Registry and foreground WXV document; those reservations are never render scratch. The 60 MiB sample arena remains available to playback. No heap allocation mid-job.

## 4. Operation catalog (implementation order)

| Tier | Operations | Notes |
|---|---|---|
| 1 — trivial, ship first | trim/crop, gain, normalize, fade in/out, reverse, mono↔stereo, DC removal | single-pass or two-pass (peak scan + apply); validates the whole pipeline |
| 2 — resampling | sample-rate convert, pitch-shift-by-resample (speed change), **crossfade loop** (`xfade_loop(loop_start, loop_end, xfade_ms)` — renders a crossfaded loop seam to a new file + sidecar loop markers; requested by `voice-model.md` §11 for zone loops) | windowed-sinc polyphase; CMSIS-DSP FIR interpolate/decimate kernels (`arm_fir_interpolate_q15` etc. — one motivation for the CMSIS-DSP 1.17 upgrade, which fixes an OOB coefficient access in FIR interpolation) |
| 3 — character/mangle | bit-crush, compression, excitation, drive/saturation, ring-mod against an oscillator, comb/flanger print, filter print | preserve envelope/filter state across chunks; use the common resident edit/Undo lifecycle |
| 4 — heavy DSP | time-stretch & pitch-shift (phase vocoder or WSOLA — recommend **WSOLA** first: integer math friendly, no FFT memory pressure), granular freeze/scatter, spectral gate | needs overlap state carried across chunks; design each as a streaming processor with explicit carry buffer |
| 5 — analysis | transient detection for auto-slice, loudness scan, silence trim | feeds the slicer UI; runs as a render job that outputs markers (sidecar), not audio |

Further [vintage sampler grit](../architecture-notes.md#vintage-sampler-grit)
can extend the current EII preparation and host-grid Held mode with independently
specified capture profiles, pre/post filtering, saturation and fractional-edge
reconstruction. New callback DSP needs its own measured runtime gate. Complete
offline prints remain optional; linear bit-crushing alone does not satisfy this
request.

## 5. Waveform editor UI (ESP32 side)

- **Preview tiers**: Daisy measures min/max envelopes per window (the `MSG_ENVELOPE_REQ`/`MSG_ENVELOPE_CHUNK` path; the `EnvelopeCache` already keeps runs per tier). ESP32 caches tiers in PSRAM keyed by (sample_id, generation); zoom switches tiers, scroll pans within one.
- **Interaction**: touch to place/drag markers, encoder A for fine position (sample-accurate), encoder B for zoom. Softkeys: Trim, Normalize, FX…, Slice, Render.
- **During render**: editor stays interactive on the cached preview; progress bar overlays; audition of untouched regions keeps working.

## 6. What is explicitly out of scope for the real-time path

To keep the boundary crisp, these must **never** be added to the audio callback, however tempting: FFTs of any size, file I/O, sample-format conversion of whole files, allocation, and any operation whose worst case scales with file length rather than block length. If a "live mangling" performance feature is wanted later (e.g. live granular), it gets its own bounded real-time design with preallocated buffers — it does not reuse the offline operations.

### Standalone PCM save geometry (FA-005)

Generic edited PCM writing validates rate, channel/frame geometry, sidecar edits
and overflow-safe WAV data/file/byte-rate counts before filesystem work. It has
no recording-duration limit; native-rate mono/stereo resident results above
5,760,000 frames can be saved and cold-loaded with their metadata. Capture
admission and the recording writer retain the 120-second limit. Save borrows
immutable PCM and failures preserve the playable result and Undo. The separate
4 MiB Voice dependency admission remains deliberate and unchanged; this
does not make large edited samples recallable through Voice/Project loading.
Physical acceptance remains HV-025, HV-030 and HV-043f.

### Resident render plan (FA-006)

After resolving this Zone's region/loop overrides, one foreground output plan
owns the source metadata, output frames, channel-derived byte count and capture
workspace requirement. Both allocation and rendering consume it. Trim reserves
only the selected region's PCM, so it can succeed without room for a second full
source. Its markers rebase to zero; shared source PCM/metadata remain immutable.
Candidate allocation failure, cancellation and stale publication retain the
current sound and previous Undo and release candidate storage/leases. Hardware
RAM-pressure and audible Undo acceptance remain HV-043f.

### Process mutation delivery (FA-007)

The UI retains mutation ID, target/sample/revision and queue-admission time
separately from GET correlation. An admitted mutation with no active/completed
evidence becomes unconfirmed after five seconds even while heartbeat and GETs
remain healthy. It never replays automatically. A GET issued after that deadline
must return authoritative idle state before controls become ready; the page
keeps an outcome-unconfirmed notice so the user checks the sound before retrying.
Matching retained completion resolves the request. Positively observed active
jobs retain ownership beyond that timeout and across navigation/reconnection;
lost active completion requires another idle read. Page re-entry refreshes
readback without erasing the retained mutation. Hardware delivery fault checks
remain HV-034/HV-043f.
