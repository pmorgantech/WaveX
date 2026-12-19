# Sampler Voices and Sample Ownership

**Status:** Backend Voice Pool ownership and Project 2.0 persistence are
implemented on `feature/voice-pool` (2026-10-06). The existing editor and
import UI still address a selected Track; separate Pool selection, identity-based
commands and unassigned audition remain roadmap work. See
[architecture §5.3](../architecture.md#53-musical-ownership-hierarchy-target-design-revised-2026-10-08)
for the target and migration boundary. Bank recall/preload and MIDI Program Change
are described in [bank-persistence.md](bank-persistence.md).

## Contents

- [1. Entities and ownership](#1-entities-and-ownership)
- [2. Sampler data model](#2-sampler-data-model)
- [3. Note resolution](#3-note-resolution)
- [4. Loading and lifetime](#4-loading-and-lifetime)
- [5. Persistence](#5-persistence)
- [6. Protocol](#6-protocol)
- [7. UI and remaining work](#7-ui-and-remaining-work)
- [8. Kits](#8-kits)
- [9. Validation](#9-validation)

## 1. Entities and ownership

| Entity | Identity and owner | Relationship |
|---|---|---|
| Track | Index in the Daisy `Tracks` table | References zero or one Voice; owns MIDI routing and performance settings |
| Voice | Voice Pool-owned sound with boot-scoped identity/revision | Ordered sampler Zones and voice-scoped modulation slots |
| Zone | Index in a Voice | Key/velocity range, sample reference and playback overrides |
| Sample Pool record | Resident sample id | Shared by Zones across Tracks; owns metadata and an allocator handle |
| Voice instance | Callback-owned playback slot | Copies complete trigger parameters and borrows immutable sample storage |
| Bank | `.wxb` file of 128 numbered Voices | Target: Load Bank fills the 128-slot Pool ([decision](../architecture.md#numbered-pool-slots-bank-load-and-program-change-decided-2026-10-06)); as built, recall imports one Pool object and assigns targets |

All resident samples use the same Pool, whether loaded individually or through
an import. There is no longer a separate SFZ-private sample table.
The foreground owns registry mutations; the audio callback must not traverse
partially constructed records.

Sample dependencies are retained by the Pool's Voice owner mask,
including sounds with no assigned Track. `used_by` derives the Track references
for display. A manually imported sample can also be pinned. Removing a
Voice requires zero Track references and a matching revision; Duplicate
creates an independent definition that shares Sample assets. A sample's data cannot be freed until every callback
reference, including queued triggers and sequencer maps, has been retired.

## 2. Sampler data model

The authoritative engine types are
[`voice.hpp`](../../firmware/daisy/src/audio/voice.hpp),
[`sample_pool.hpp`](../../firmware/daisy/src/audio/sample_pool.hpp), and
[`sample_registry.hpp`](../../firmware/shared/audio/sample_registry.hpp).
The current Voice has a bounded Zone array. A Zone contains:

- A Pool sample id, inclusive key/velocity ranges and root note.
- Coarse/fine tuning, gain/pan, region and loop overrides.
- Filter/envelope values, choke group and playback flags.

A zero region/loop override inherits the resolved sample record where the
resolver specifies it. Do not duplicate sentinel handling in a UI or a second
resolver. Source positions are frames at the source sample rate.

The current engine is sampler-based. The target Voice's single sample-player
oscillator, additional envelopes/LFOs and Bank format are described in the
Track/Voice model; the presence of corresponding WXV fields does not
mean the audio renderer consumes every field.

## 3. Note resolution

The main-loop note handler resolves the addressed Track through
`SfzLoader::ResolveNote()` and the Voice's bounded Zone scan:

1. Match key and velocity ranges, respecting the fixed layer-trigger limit.
2. Resolve each sample id through the common Pool into resident PCM and
   metadata.
3. Compose root-note tuning, source/output rate, zone gain and playback
   overrides into complete `VoiceTriggerParams`.
4. Queue those values for callback-owned `VoiceManager::Trigger()`.

Kit pads (the zones of a drum Voice) also carry allocation settings that the
engine prepares with the zone: a pad limit (0 = Inherit, no pad cap), a steal
group (0 = the pad alone) and Protect. They shape admission only; see
[the allocation policy](project-menu-and-voice-model.md#voice-and-kit-allocation-policy).
Other Voice modes ignore them. Choke groups are a separate mechanism.

Drum mode disables note-relative pitch tracking. Layering and velocity
crossfade are bounded by the model's trigger capacity. Choke groups use
a short release; note-off releases the addressed Track/key except one-shot
voice instances. Root note comes from the Zone rather than a hard-coded C4 fallback.

The note wire byte distinguishes explicit Track addressing from incoming MIDI
channel addressing. MIDI channels can fan out to matching Tracks according to
their configured `midi_in`; they are not unconditional Track indices.
See [inter-mcu-protocol.md](inter-mcu-protocol.md) for that contract.

Sequencer preview triggers use foreground-resolved snapshots instead of
reading the mutable Voice table in the callback; see
[sequencer.md](sequencer.md).

## 4. Loading and lifetime

`SfzLoader` is a cooperative main-loop state machine. It parses/probes
references, checks memory admission, retires the replaced Track's voice instances,
loads aligned SD chunks, and commits the new Voice.
[SFZ import](sfz-import.md) owns syntax/opcode support and file conventions.

A failed preflight or late load failure preserves the previous Track binding,
Voice and PCM. Commit creates a new Pool object only after all dependencies
succeed; replacing or unassigning a Track retains its old Voice and sound
Undo. Explicit removal releases only that Voice's otherwise releasable
Sample dependencies. Pool admission is bounded at 128 Voices; refusal never
evicts or silently overwrites a sound.

Resident format and memory admission limits come from the shared policy and
`hardware_config.h`; the current resident renderer accepts PCM16 mono/stereo.
Long concurrent streamed voices remain roadmap work. The singleton streaming
audition is a separate path and does not imply a resident Pool entry.

## 5. Persistence

The shared [WXCF container](../../firmware/shared/wxcf/wxcf.hpp) supplies
little-endian header/chunk I/O. The
[WXV codec](../../firmware/shared/wxv/wxv.hpp) defines the voice chunk
layout; [track-and-patch-model.md §3.3](track-and-patch-model.md#33-persistence-wxv-over-wxcf)
explains its typed oscillator structure.

WXV saves stamp format **2.1** in the WXCF file header (file type 1),
independently of firmware and protocol versions. Format 2.0 was the Stage 3
stored-format reset; 2.1 (Stage 5) appends the per-pad allocation fields to the
zone record (pad limit 0 to 8, steal group 0 to 8, protect flag). A reader
refuses every earlier version with `BadVersion`
and the Daisy reports `VOICE_ERROR_BAD_FILE` (the ESP32 says the Voice is
invalid or from an older WaveX version and must be recreated). There is no
read compatibility for 1.x: the OSC2 chunk skip, the legacy ARP chunk, the
ignored oscillator type and mix bytes, and the short FILT/LFO/oscillator-header
forms are gone. WXV encoding/decoding, loader ingestion, new drum Voices, naming and
new-copy saves exist. The Pad Map saves to 0:/wavex/voices/<name>.wxv
through a request-specific temporary file. It checks every write and close,
then renames the closed file. Existing destinations are refused; there is no
unlink-and-replace window. Failed writes/close/rename never replace a saved copy.
Power-loss recovery remains a hardware gate; FAT directory updates alone
are not a proof of crash consistency.

Save snapshots the Voice into the existing document mapper in the main
loop. Stored zones use card paths, preserve sparse pad indices, and include
the current Voice filter, amp envelope, modulation slots and zone
overrides. Unsupported future oscillator/envelope fields normalize to current
defaults in the new copy; the original file stays untouched. Sample PCM and
Sample Pool marker edits are separate from this Voice save.
Before creating the temporary file, save checks each stored zone's on-card WAV
using the same resident format and `WAVEX_VOICE_MAX_RAM_SAMPLE_BYTES` admission
policy as recall. It checks one dependency per foreground pass across the
zone map. Pool residency does not bypass this check: a directly loaded
sample can be playable but too large for Voice recall. Missing files and
unsupported payloads reject the save through the existing Voice error
status, preserving the current name, Track bindings, Pool ownership and sound
undo point. This checks individual dependencies; it does not reserve memory
for a future session or guarantee that the card files remain unchanged.
Streaming audition stops before a save takes the shared SD path; resident
voice instances continue. Bank serialization and [Project 2.0 persistence](project-persistence.md) are implemented.

## 6. Protocol

Use the current catalog in [inter-mcu-protocol.md](inter-mcu-protocol.md)
and the definitions in `protocol.h`.
`VOICE_OP_SFZ_PROBE`, `VOICE_OP_SFZ_LOAD` and
`VOICE_OP_SET_MOD_SLOT` are implemented. The loader also recognizes WXV input;
the historical SFZ op names do not restrict its accepted extension.

Kit creation, naming, pad assignment/clear/choke and new-copy saves use
the shared Voice operations and sixteen-pad synchronization snapshot.
Per-pad sound edits use the dedicated operation/readback contract in the
[protocol catalog](inter-mcu-protocol.md#per-pad-sound-editing-additive-to-protocol-6).
Key Map editing and confirmed selected-Track Bank recall are implemented; MIDI
Program Change recall remains target work. New operations require shared
definitions and round-trip tests before consumers.

## 7. UI and remaining work

Voice's Sample tab opens Pad Map. Its sixteen pads select and audition
the General MIDI drum notes (`VOICE_PAD_FIRST_NOTE` onward) on the selected Track. Assign opens a paged resident-sample picker;
load WAVs through Sample → Browse and WXV/SFZ through Voice Browser.
Choke controls edit the selected pad. Shift exposes Rename, Save copy, Clear
pad and New drum kit, which confirms replacement before showing
the name keyboard; Sound and Process are on the normal row. Save copy requires a new filename.

Sound edits cutoff and amp attack/decay/sustain for the selected populated pad.
The first edit copies the Voice defaults into the zone, then changes
the selected field. Inherit clears that shared filter/envelope override.
Edits affect subsequent hits; sounding overridden voice instances keep their copied
cutoff and amp envelope when Voice controls move. Resonance remains
Voice-owned. One-shot pads ignore note-off, so release is not exposed.
Save copy preserves the overrides through the existing WXV fields.

Voice sound controls on Osc, Env, Mod, Filter and Amp preview
automatically. The backend keeps one per-Track undo point for filter cutoff /
resonance and Voice amp trim gain / pan; it does not snapshot PCM
references, key maps, zones or names. The first edit establishes the baseline,
and the shared Apply/Revert actions commit or restore that sound baseline.
Successful WXV saves commit the audible working values; a failed save keeps the
undo point. Changing pages or Tracks retains it, while replacing the
Voice clears it. Amp edits address Voice trim gain and pan rather
than the master volume.

The Voice Filter editor selects one of four per-voice-instance modes: low-pass,
high-pass, band-pass or notch, and which topology renders it: the WaveX
state-variable filter (`SVF`) or the zero-delay-feedback four-pole ladder
(`Ladder`). Both are Voice-owned, travel with the Voice between
Tracks and Banks, persist in WXV and are restored by Revert; zones never
override either. Cutoff and resonance retain their existing float ranges. The
WaveX state-variable path returns LP, HP, BP or Notch from the shared filter
state; the ladder renders LP, HP and BP as its weighted stage sums at the
slope and Notch as input minus its 12 dB band-pass tap, an approximation
that nulls at the cutoff. Under the one RES control the ladder
self-oscillates from about 74% and the SVF, which cannot, rises to Q 16;
both sit near +13 to +15 dB at 70%. Slope (12 or 24 dB) and drive are
Voice-owned as well: on the SVF the slope adds a second TPT stage and
drive raises and soft-saturates the input with the same gain law as the
ladders while soft-limiting the resonance path; on the ladders the slope
picks the 12 or 24 dB tap and drive pushes their input stage. On every
topology drive 0 is the clean filter and more drive is louder and dirtier. All four filter settings preview
on held notes, undo with Revert and persist in WXV. At zero
cutoff, high-pass and notch pass the input while low-pass and band-pass are
silent. At or above Nyquist, low-pass and notch pass while high-pass and
band-pass are silent, on both topologies. Changing mode preserves the
first-stage state and clears only the second stage whose input changed;
changing topology retunes the incoming filter and starts it from cleared
state; source cursors are unaffected either way.

The current handoff updates sounding voice instances for Voice gain/pan, oscillator
level/mix/coarse/fine/key tracking, Env 2/3 and LFO settings while preserving
each voice instance's source cursor, loop/sample references, zone gain/tuning, envelope
phase and LFO phase/note age. Gate/free admission policy applies to the next
note. Map/sample assignment and Voice replacement still use their
voice-stop/next-note boundaries.

Key Map, dedicated Voice Browser, Bank/Track pages, and expanded
oscillator/envelope/LFO editors remain target work.

## 8. Kits

A kit is a drum-mode Voice. It has the same Voice Pool ownership, shared
Sample Pool references, note resolver and WXV persistence as a keyboard
Voice. Pad assignment retires voice instances and prepared maps of all Tracks referencing the
edited Voice before dropping references. A sample
used by another pad or Track remains resident. Choke groups are Track-local:
two kits can both use group 1 without choking each other.

Each sequencer step selects a MIDI note and resolves the matching Track's
prepared zones at that note and velocity. Notes from `VOICE_PAD_FIRST_NOTE` address the sixteen
kit pads, in General MIDI order from `VOICE_PAD_FIRST_NOTE` (pad 1 is the GM kick,
pad 3 the snare, pad 7 the closed hi-hat); sparse pads remain silent. Pad Map and Play can audition the pads
independently.

## 9. Validation

Host tests cover Voice resolution, tuning/layer bounds, rendering,
format codecs and cooperative loader ownership/failure transitions.
Packet dispatch tests prove routing separately from real loader tests.

Selected two-board HIL covers sparse kit creation, pad assignment and sound
editing, WXV save/reload, inheritance reset, step-note selection and preservation
of another Track's resident voice instance. Callback workload measurements and saved-file
restart checks are recorded in
[callback-performance-log.md](../callback-performance-log.md).

Bench verification must still establish audible SFZ root notes and loops,
layered release/choke behavior, concurrent Track imports, memory refusal,
MIDI routing and arbitrary power-loss recovery.
See [testing_guide.md](../testing_guide.md) and the roadmap's hardware gates.

## Related

- [Track/Voice target](track-and-patch-model.md)
- [Oscillator source boundary](oscillator-sources.md)
- [Modulation](param-locks-and-modulation.md)
- [Architecture](../architecture.md)


## Expanded Voice storage foundation (2026-09-12)

> Stage 1 of the Voice/Preset re-architecture (protocol 16, WXV 1.2) removed
> the second oscillator, the oscillator mix and the Wavetable placeholder:
> a Voice has one sample-player oscillator with up to 32 zones. This
> section and "Two sample sources per voice instance" are corrected below; the
> two-oscillator behavior no longer exists.

The engine model and WXV mapper retain one oscillator map, three
envelopes, two LFO parameter sets, trim/tuning, filter tracking
and modulation amount, velocity curve, tags, output and poly mode. A cutoff
edit followed by Save preserves these stored settings. The loader plans up
to 32 zone references and deduplicates paths across the map. Removing a zone
releases a sample only when no other zone still uses it.

Output/poly mode are retained
legacy settings, not a claim that their routing/voice-instance policy is active.
Saved allocation now has its own optional WXV chunk and explicit legacy defaults;
see [allocation ownership](project-menu-and-voice-model.md#voice-and-kit-allocation-policy).

Normal firmware stores the foreground Track records in cacheable D2 RAM,
constructed explicitly after System initialization. DMA buffers remain in
their existing regions. The SRAM-debug layout places those records in its
spare AXI range and moves document scratch within its guarded budgets.
Both layouts compile; the host tests cover field preservation, sample
deduplication and sample retention when one of several zones sharing it is cleared.

## One sample source per voice instance

The oscillator resolves its key/velocity map: each valid match becomes one voice instance
layer, in stable zone order, and the existing four-layer limit remains.
Oscillator level applies before the shared filter. Voice trim gain and
tuning compose with each zone's settings. A zone's filter, amp, pan, choke and
note-off overrides apply to its own layer.

Each source keeps its own native-rate compensation, tuning, region, loop
and fade; region fades apply before the filter. Reaching the source end
releases the envelope. MIDI note-off and Track stop retain their shared-voice-instance
behavior. Pitch and normalized position locks affect the source using its own
region and tuning.

The voice instance is stereo if its resolved sample requires it; otherwise it is mono.
Each stereo side has independent filter state with one shared envelope and
Voice/zone placement. Mono panning retains its linear law; stereo uses
balance, preserving both channels at center.
Stored oscillator pan fields remain reserved; independent stereo oscillator
panning is not exposed. The transport can read/edit oscillator level,
coarse/fine tune, key tracking and Mono.
Except for Mono and reconstruction mode (next-note settings), those edits update sounding voice instances through the bounded prepared handoff while
preserving the source cursor and zone-specific gain/tuning. Voice > Osc
exposes level, coarse/fine tuning and key tracking plus a Mono toggle with
authoritative readback. Drag or step values, then use Shift >
Apply or Revert. Opening Voice only reads the
selected Track and never binds the Browser's last loaded sample.

The editor preserves untouched floating-point settings exactly and accepts the
complete saved WXV level/tuning ranges. A changed Voice revision discards
a stale draft; pending operations are polled for their retained result. A
timeout refreshes the authoritative state without blindly retrying a mutation.
The map saves through existing WXV copies. Key Map edits the 32 keyboard zones.
Assignment, clear and key/velocity ranges share one Track revision.
The voice-stop barrier protects replacement,
and clearing a zone retains samples used elsewhere in the map.
Pad Map edits the fixed drum pads. Envelope/matrix
editing is described below. The backend now owns two per-voice-instance LFO parameter
sets on the Voice, and the LFO touch page plus four-mode filter editor
are built. Additional modulation destinations remain open.

The oscillator UI milestone historically passed 258 ESP32 host tests, 379
shared tests and both device builds. Two-board tests verify staged apply/revert,
copying, Track-entry preservation and WXV recall. The historical pre-LFO,
pre-filter-mode two-source callback gate is recorded at 65.6921% peak over
605.2 seconds with zero underruns in
[the performance log](../callback-performance-log.md). These checks do not
close the one-hour phase soak or physical-panel gate.

Historical: the second-map Key Map validation (separate samples and ranges in
two maps) was retired with the second oscillator in Stage 1; single-map Key Map
coverage remains in the protocol, UI-model and loader tests.

## Three runtime envelopes and matrix editor

Env 1 remains the per-sample amp envelope. Env 2 and Env 3 are independently
configured from the Voice and advance once per block over the voice instance's
active frames, including its sequencer trigger offset. All three are matrix
sources: the original Env 2 id is unchanged, with Env 1/3 appended. Env 1
is sampled without a second advance. Note-off and choke release the auxiliary
envelopes; they cannot keep a finished sample voice instance alive.

The revisioned modulator messages edit one envelope or matrix slot and return
all three envelopes/eight slots. The existing WXV mapper preserves them.
Env 1 edits also use the existing live Track handoff, respecting pad overrides
and parameter locks; Env 2/3 settings use the bounded held-note handoff while
preserving envelope phase and note age.
Legacy amp and matrix edits invalidate stale touch drafts. Env 2/3 routing
uses the matrix, so no second implicit modulation path is added.

The Env and Mod touch editors now use those same revisioned snapshots.
Env selects one of three envelopes and edits attack/decay/release in milliseconds
and sustain in percent. Mod selects one of eight slots and edits source,
destination, signed depth, curve and the optional unipolar-to-bipolar remap.
Edits preview automatically in the backend working Voice. Apply accepts
the common undo baseline, Revert restores the common snapshot, and a changed
backend revision discards only a stale delivery. Tab changes and Track changes
wait only for an outstanding delivery; they do not require Apply/Revert. A lost
acknowledgement causes readback without a blind mutation retry. Unknown saved
matrix fields
remain readable and can be explicitly cleared; unavailable sources are not
presented as working choices. Envelope and matrix edits save with WXV copies
from Pad Map. Additional modulation destinations remain open.
The historical clean db6f180 envelope gate measured 66.9571% peak over 605.2
seconds, with eight voice instances, both maps, 64 live routes, four locks per hit,
full filter and drive, SD streaming, grid traffic and six file cycles, with
zero underruns. Capture/image attribution is in
[the performance log](../callback-performance-log.md).

The runtime-envelope milestone passes the Daisy host suite plus the prepared
envelope handoff regression, normal and SRAM debug builds. A device test
checks revision rejection, duplicate delivery, Env 3/matrix edits and WXV
save/reload (1.17 seconds). That verifies control/persistence behavior, not
the pending capacity gate or an audio listening test.


The touch milestone passes all 264 ESP32 host tests and the ESP32 device
build. A two-board test (12.07 seconds) verifies Env 3 and slot 8 draft
isolation, Apply/Revert, guarded tab navigation, clear/revert, WXV save/reload
and independent navigation/modulation-depth console fields. Device captures
are `logs/envelope-editor-20260912.png` and
`logs/modulation-editor-20260912.png`. These checks do not establish audible
modulation quality, physical controls or the one-hour phase soak.

## Two per-voice-instance LFOs (backend)

Each Voice now retains two per-voice-instance LFO settings. The backend evaluates
the LFOs with a Q32 free-running frame/beat epoch and supports waveform, Hz or
tempo-division rate, sync, retrigger, pitch-follow, delay and fade. Hz rates
are clamped to 0.01–100 Hz; tempo divisions cover 1/16 through 4 bars,
including 3/16, and
pitch-follow applies only in Hz mode. The first per-voice-instance source remains the
existing source id; the second is appended, while the retired global source id
continues to read zero for wire compatibility.

Typed revisioned GET/SET snapshots carry these settings and WXV retention
stores 16-byte LFO records only (the 15-byte form was removed with the WXV 2.0
reset). The ESP32 LFO page presents eight tiles in
two rows of four for the selector and seven settings, and shares the common
sound Apply/Revert transport. Edits preview automatically, and a successful
WXV save persists the audible working copy. Held LFO, oscillator, gain and Env
2/3 voice instances retain their phase and continue through held-note edits; map/sample
assignment and Voice replacement remain the explicit stop/next-note
boundaries.
The frontend suite passes 274 tests, and the two-board LFO HIL verifies the
transport, automatic preview and WXV readback (11.70 seconds). The inspected
pre-migration capture is `logs/voice-lfo-20260912.png`; all eight tiles fit
without clipping.

### Render-channel reservation and Mono persistence

`WAVEX_AUDIO_CHANNEL_BUDGET` in `hardware_config.h` bounds active render lanes.
A resolved voice instance reserves one mono or two stereo channels, regardless of its
source. Release tails
count until finished or stolen. Stealing remains release-first then oldest,
and may retire two mono notes for one stereo note. No allocation occurs in the
callback. Raising capacity requires target DWT and linker-memory validation.

EII and DSS-1 notes also hold units of a separate variable-clock budget,
`WAVEX_CLOCKED_VOICE_BUDGET` in `hardware_config.h`, at
`Audio::Playback::ClockedCost` per render lane (EII 7 units, DSS-1 4, of 14).
While a new note would exceed it, admission retires groups that hold some of
the budget, release-first then oldest, within the note's steal scope; groups
in other modes are never chosen for it, and a note with no such group in
scope is refused. The budget and costs come from the 2026-12-19 DWT screen
(see callback-performance-log.md, "EII and DSS-1 voice-cap screen"); raise it
only after a new screen.

Mono belongs to the oscillator, defaults Off and downmixes `(L+R)/2` when On.
It changes the next prepared trigger, never a held voice instance's channel cost.
Apply/Revert and WXV retain the setting. The OSC header appends one byte;
the WXV 2.0 oscillator header is 18 bytes (the former 17-byte form is no longer read).
Sample metadata channel modes and streaming audition are separate Sample Edit
concerns, not an additional saved owner of oscillator Mono.

### Oscillator reconstruction (2026-09-29, bench acceptance open)

Voice → Osc → Shift cycles Interpolated → Held → Mirage DOC32 → EII → DSS-1 →
Interpolated for new notes in that oscillator. In DSS-1, Shift's first softkey
steps the DAC resolution 12 → 10 → 8 → 7 → 6 bits. Preparation tags do not change this setting.
It travels through immutable prepared triggers, sound Revert, WXV and embedded
Voice snapshots. Existing voice instances keep their captured mode. The OSC header
has 19 bytes: byte 18 is `playback` (0 Interpolated, 1 Held, 2 Mirage DOC32, 3 EII,
4–8 DSS-1 at 12, 10, 8, 7 and 6 bits),
with absent bytes defaulting to 0 in 17/18-byte files. Invalid choices are
rejected on read/write. Firmware supporting only 0/1 rejects a DOC32 file;
earlier 17/18-byte readers skip the extension. Use matching firmware for DOC32.

Held uses the same Q24 source-rate/pitch accumulator and loop/tail handling as
linear interpolation, reading only `floor(phase)`. Stereo,
channel selection/downmix, region fades and explicit loop crossfade work with
it. A configured loop crossfade still mixes loop head/tail; turn it off for an
unblended seam. Sample Edit's file-stream audition remains interpolated; use the
Voice keyboard for mode comparison. No per-frame companding, random jitter,
DAC-edge oversampling or reconstruction filter is added. This is a host-grid
approximation, not exact EII variable-clock hardware.

Ordinary mono reads drop from two PCM words to one in Held; stereo from four to
two. Held avoids fractional-phase conversion and adjacent-frame lerp arithmetic.
The shared phase, envelope, modulation, filter and mixing costs remain. A mode
branch is paid per source read, and extra code changes instruction placement;
these facts alone cannot predict whole-callback peak savings. See HV-043g for
matched DWT and output-continuity acceptance at the user's 85% task limit.

Mirage DOC32 is opt-in and captures its mode on each new note. It uses the
[selected digital profile](vintage-sampler-math.md#mirage-doc32-as-built-2026-09-30),
not the Held mode's host-grid cursor. EII (2026-12-12) runs each note on its
own 10 MHz / N clock with the S3528 reconstruction filter; see
[EII playback](vintage-sampler-math.md#eii-playback-as-built-2026-12-12).
DSS-1 (2026-12-12) runs each note on a 32 MHz / N clock, 64 Hz to 64 kHz,
truncates every level to the chosen resolution and has no reconstruction
filter; see
[DSS-1 playback](vintage-sampler-math.md#dss-1-playback-as-built-2026-12-12).
The resolution is part of the playback value, so like every mode it applies
at the next note.
WXV, embedded Project/Bank sounds and Revert retain every value; firmware
without EII or DSS-1 rejects a sound that selects it. Streamed Sample Edit audition
stays interpolated.

## ROM waveforms and the Init sounds (Stage 8b, 2026-10-10)

Sine, triangle, saw and square are baked into the Daisy image as `const int16_t`
tables and reach the engine as ordinary resident Samples
([Voice/Preset roadmap](../voice-preset-roadmap.md) decision 22). Nothing about the
Voice or Preset model changed; the tables are Samples and the Init sounds are Voices
and Presets built from them.

- **Tables.** `scripts/gen_rom_waveforms.py` writes them at build time (CMake
  `add_custom_command`, `firmware/shared/cmake/rom_waveforms.cmake`; nothing generated
  is committed). One cycle, 2048 frames, peak -1 dBFS. Sine is one table; triangle, saw
  and square have 11 octave tables each (34 in all, 139,264 bytes of `.rodata`, so QSPI
  flash and no RAM). Zone `z` serves MIDI keys `12z` to `min(12z + 11, 127)` and keeps
  only the harmonics below 0.45 of the 48 kHz rate at its highest key, capped at 1023:
  1023, 699, 349, 174, 87, 43, 21, 10, 5, 2 and 1 harmonics for zones 0 to 10. They are
  built additively (saw all harmonics at 1/n, square odd at 1/n, triangle odd at 1/n^2
  with alternating sign) through a pure-Python FFT, so the output is deterministic. A
  mild Lanczos sigma tapers the upper half of the kept harmonics (the top one to
  sinc(0.5), about 0.64) against Gibbs ringing.
- **Paths.** `rom:/<wave>/<zone>`: `rom:/sine/all`, `rom:/triangle/o0` to `o10`,
  `rom:/saw/o4`, `rom:/square/o10`. The `rom:` prefix is reserved
  (`firmware/shared/audio/rom_waveforms.hpp`): no resolver opens it on the card, and
  only the canonical spellings name a table.
- **Registration.** At boot, after the Sample Pool exists and before any Voice is built,
  `RomSamples::RegisterAll` (`firmware/daisy/src/audio/rom_samples.hpp`) copies each
  table into the SDRAM sample arena and admits it as a resident mono PCM16 Sample with
  the whole cycle as a forward loop and the region fades off (the Voice's amp envelope
  owns the attack). They are not pinned, so Unload of an unowned one is allowed, and a
  later reference registers it again: the SFZ/WXV probe, the Bank and Project loaders and
  the direct WAV loader all take a `rom:` path from the table, never from the card.
- **Pitch.** A cycle is `2048` frames, so its natural pitch is the engine rate over 2048
  (23.4375 Hz). The Sample's metadata carries root note 21 (A0) and rate 56,320 Hz,
  which is `27.5 * 2048`: the ordinary ratio `(rate / engine rate) * 2^((note - root) /
  12)` then plays every key at 12-TET with no rounding, A4 on 440 Hz. A host test
  checks all 128 keys within 0.1 cent through the real trigger parameters. (The
  per-zone fine tune is whole cents, which cannot do that, so the exactness lives in
  the rate metadata. The Sample Manager therefore shows 56.3 kHz for these samples.)
- **Init sounds.** In an empty session at boot, and only then,
  `SfzLoader::InstallInitSounds` builds Voices 1 to 4: **Init Saw**, **Init Square**,
  **Init Triangle**, **Init Sine**. Keyboard mode, one zone per octave table (sine: one
  zone over the whole keyboard), filter low-pass at 20 kHz with no resonance, amp
  envelope 2 ms attack, 100 ms decay, sustain 1.0, 150 ms release, Poly with the default
  allocation. Presets 1 to 4 each wrap the same-numbered Voice (one ref, full range,
  unity, melodic) and **Track 1 is bound to Preset 1**. This is the clean baseline of
  the Project's unsaved-changes digests, and the ESP32 cursor follows Track 1, so the
  header reads `T1 | P1 Init Saw | V1 Init Saw`.
- **After Clear all sounds** the tables stay resident but unowned, and Project New keeps
  the (empty) sounds as before: the defaults appear only at a fresh boot. Load a Bank or
  a Project to get sounds back; their `rom:` references need no card file.
- **Read-only.** A `rom:` Sample cannot be saved over (Sample Edit disables Save with
  "ROM waveform is read-only. Use Save As."; the Daisy refuses `SAMPLE_FILE_SAVE` and
  every render op for it). **Save As** copies the table to
  `0:/wavex/samples/<name>.wav` plus its sidecar as a 56.32 kHz mono WAV.
- **Persistence.** WXV, Bank and Project saves keep the `rom:` paths verbatim. "Save with
  samples" (WXV and Bank copy) skips `rom:` zones instead of copying them: the table is
  already part of every image.
- **Memory.** QSPI +142 KB; no change to ITCM, DTCM or AXI SRAM. The SDRAM arena holds 34
  tables of 4 KiB each, but the sample allocator hands out 16 KiB extents above 1 KiB, so
  they take 544 KiB of the arena. Boot adds about 5 ms.

## Playable resident Voice preview (2026-10-18)

Preset → Edit → Add Voice / Shift → Change Voice opens the resident Voice
picker with a reversible preview. Focus a Voice, then play its working sound
with the on-screen keys, panel pads or MIDI routed to the selected input Track.
Octave + moves the displayed key range. Audition (softkey 4, also the panel's
mapped SOFT4) plays a 300 ms gate at a note and velocity inside the first prepared zone.
This is a candidate Voice audition, before the Preset ref's range, gain, pan
and tuning are applied. Other Tracks keep their routing and notes; the selected
Track's sequencer and arpeggiator continue using its original Preset.

Use is the only Preset mutation: it replaces the selected ref's Voice slot,
retaining all other ref fields, or appends a default ref for Add Voice. The
Daisy rechecks both objects' identities and working revisions. Refusal leaves
the Preset intact. Cancel, Back, mode navigation, Track change and lease expiry
end the audition without editing definitions or saved files. A lost Use reply
is reported as unconfirmed and must be checked in the Preset; it is not replayed.

The backend owns one immutable prepared candidate and leases its resident
Samples. An internal audition owner shares the existing render-channel budget
and can steal only its own groups. It bypasses Track mix/live edits, retains
normal Voice envelopes, LFOs, filters, modulation and Mono held-key fallback,
and uses the selected input Track's MIDI modulation sources. The ordinary live
press ledger owns releases through candidate changes. The preview destination does not
feed recording or the selected Track's arpeggiator; other MIDI destinations
retain their normal behavior. A callback-counted 1.5-second lease stops
sound even if foreground servicing stalls; foreground releases PCM only after
the callback acknowledges detachment. Pool/Bank/Project/storage operations that
could replace the sound set are refused while this session owns its leases.

The Voice file browser still imports WXV/SFZ files. Card-file preview needs a
separate cancellable staging/admission path and is not provided by resident
preview. Physical panel, listening, link-loss and loaded timing acceptance are
tracked in [HV-052](../hardware-validation.md#hv-052--playable-resident-voice-preview).
