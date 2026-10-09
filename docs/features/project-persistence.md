# Project persistence

**Status:** Project Save copy, Load and New are connected to the Project files
screen and foreground session owner. Both firmware images compile; host tests
exercise the real codec, file job, loader, session boundary and UI lifecycle.
Reboot, card interruption, memory-pressure recovery and callback timing remain
open in [HV-007](../hardware-validation.md#hv-007--project-save-load-and-recovery).
[Pattern management and queued launch](pattern-management.md) are connected;
[Song management and execution](song-sequencing.md) use the same persisted records.

## Contents

- [Ownership and contents](#ownership-and-contents)
- [File transaction](#file-transaction)
- [Isolated load staging](#isolated-load-staging)
- [Session workflow](#session-workflow)
- [Remaining work](#remaining-work)
- [Validation](#validation)
- [Related](#related)

## Ownership and contents

A Project owns up to 128 named Patterns, 16 Songs, one Performance (16 Track
settings and mixer strips), the default tempo and transport input settings,
a pool of up to 128 working Voices (`WAVEX_INSTRUMENT_POOL_CAPACITY`) and the current Bank reference. A Song contains up
to 128 ordered Pattern references with nonzero repeat counts and its own
tempo. Pattern steps retain all 64 positions, including positions hidden by a
shorter pattern length, and all four parameter locks.

The data types live in
[project_data.hpp](../../firmware/shared/sequencer/project_data.hpp). Pattern
references are stable slot numbers, not compacted array positions. An unused
slot stays unused across save/load. An independent Voice table records
WXV snapshot paths for every working sound, including unassigned, unsaved and
empty Voices. Each Track stores a table reference or the unassigned
sentinel, plus MIDI input, allocation override, Arp, priority, Program Change,
gain, pan offset and mute. Several Tracks can name one table entry; identical
asset paths in different entries do not imply shared identity. Runtime Voice
and Sample IDs and pointers are never persisted. Load allocates fresh Voice
IDs and resolves Track references only after the complete table succeeds. Each
table index is the sound's Voice Pool slot number, and Load restores every
sound into that same slot, so sparse numbering survives a save/load cycle.

Sample edits are Project-owned snapshots keyed by the full, case-sensitive WAV
path, matching Pool identity. Up to 1024 unique paths retain trim/loop markers,
gain, fades and channel mode. Saved rate/frame/channel/bit-depth dimensions
must match the loaded dependency before the candidate receives those edits;
its runtime ID, generation and residency remain intact. These dimension checks
do not detect replacement PCM with identical dimensions. Ordered records and
an explicit count detect missing/duplicate entries without a large decoder
bitmap. This is Project-scoped metadata, not a global sidecar that changes the
same WAV in every Project. The coordinator captures every Voice-referenced
sample and restores edits before preparing voice maps. Standalone Sample sidecar saving remains separate.

Pattern swing remains explicit (50–75), matching the current scheduler.
The future Song-default swing inheritance described in the target model has
not been added to this codec or the scheduler. Melodic gate lanes and Scenes
are persisted; later effects/settings require explicit schema changes.

## File transaction

[project_file.hpp](../../firmware/shared/wxcf/project_file.hpp) defines the
schema: WXCF Project file type 6, version **3.2**, with HEAD, Bank-reference,
compact per-Track records, a Voice table, a Preset table, per-Pattern, per-Song,
per-sample edit, global LFO and Track Arp chunks. The file header and every
known chunk must carry exactly that version. The Voice and Preset occupancy
masks are sized from the Pool capacities (16 bytes each for 128 slots).

| WXCF file type | Version written | Readers accept |
|---|---|---|
| 6 (Project) | 3.2 | 3.2 only |

**Preset Pool (Stage 6a of the Voice/Preset roadmap).** A Track record holds the
Preset slot it plays (0xFF for none) in place of a Voice slot. The Preset table
is a mask chunk (id 7) naming the used slots plus one chunk per used Preset
(ids 0x700 + slot, 168 bytes): name, tags, flags, type, transpose, master
volume, effect send and the reference count, then eight 16-byte reference rows
of Voice Pool slot, key range, velocity range, tune and the float volume and
pan. Unused rows are zero. References name Voice table slots, never runtime
ids, so each saved Preset must name only slots that hold a saved Voice. The
decoder refuses a mask that disagrees with the chunks, a duplicate chunk, a
reference to a slot with no Voice, a Track naming an unused Preset slot, an
out-of-range volume, pan or tune, and any nonzero reserved byte. Voices stay
one `.wxv` snapshot per slot, unchanged. When saving, a reference to an empty
Voice slot (a Voice removed under a Preset) is dropped from the written copy.

**Stored-format resets (Stages 3, 4 and 6a of the Voice/Preset roadmap).**
Projects written before 3.2 (2.0, 2.1, 3.0 and 3.1) are refused. Version 3.2
embeds Patterns in the Pattern 2.0 step record (51 bytes: a 16-bit pad mask
plus 16 per-pad velocities packed 7 bits each, no per-row melodic flag; see
[Pattern management](pattern-management.md#pattern-file-format)). The decoder reports
Invalid, the Daisy answers `PROJECT_BAD_FILE`, and the Project Files page says
the file is invalid or from an older WaveX version and must be recreated. The
2.0 four-byte occupancy-mask read path and the skipping of the retired Bank
Select map chunks (0x400–0x47F) are gone; those ids, if present, are just
unknown chunks. There is no compatibility translation. Each MIDI mapping record contains a 14-bit number and saved Bank name;
duplicate addresses or records are invalid. Float bit patterns and integer
records use explicit little-endian encoders. No native C++ structure layout
is an on-disk contract.

Encoder and decoder expose Advance(), returning More, Done, Invalid or
IoError. Each advance transfers at most 280 bytes; a pattern step or song
entry is processed independently so the foreground storage job can yield.
Unknown chunks are skipped in bounded slices. Files are capped at 8 MiB.
Required metadata, Voice occupancy/records and all 16 Track records must
be present; every Track reference must resolve. Chunks cannot repeat, booleans and finite numeric ranges are checked, and Song references
must name populated Pattern slots before the decoder returns Done.

The caller must own a private transaction workspace. The complete Project
is a multi-megabyte foreground document: never construct it on either MCU's stack or make it
callback-visible. The device reserves retained and candidate documents through the sample
allocator; they count against available sample memory. The retained document
keeps inactive Pattern and Song slots between transactions. Candidate storage
is released after failure or promoted only on success. Playback retains its
current prepared Pattern while decoding takes place.

A failed decode may have changed the private workspace. Publish nothing until
Done. File adapters must check every read, write, close and rename, and use a
new temporary file plus checked rename to publish a save, following the
existing Pattern store. The codec itself does not create or rename files.

`storage/project_file_job.hpp` provides that foreground file adapter. It first
runs the real encoder against a counting sink in bounded batches, validating
the complete Project and measuring its exact serialized size before any file
is created. Free-space admission includes the standard cluster/directory
headroom. Saves use a new request-specific temporary and checked close/rename;
neither an existing destination nor an abandoned temporary is overwritten.
Cancellation removes only a temporary created by that job. Loads decode into
caller-owned private scratch and report success only after a checked close;
they never install runtime state. Each pump advances at most eight codec
records, and FatFs adapters use sub-sector transfers through an AXI SRAM FIL.
The session owner must keep save input immutable for both encoding passes and
must retain its scratch until completion. The session owner composes this adapter with quiet Voice snapshots and
private restore staging.

## Isolated load staging

The loader stages the complete Voice table into a private, initially empty
Voice Pool. Its private Track table references that pool; bindings are
installed only after every Voice succeeds. The private Sample Pool copies metadata and stable IDs into its
own record storage, borrows existing PCM without changing live ownership, and
admits new samples only into the candidate. Each occupied Voice table entry loads once, regardless of its Track use.
Live names, editor revisions, Revert points and callback modulation tables
remain unchanged during staging. Close failures, missing dependencies and
cancellation latch failure and prevent commit.

Abort first cancels/drains the loader, then releases only newly admitted PCM.
Commit requires every dependency to succeed and the engine's audio stop
acknowledgement. The transaction owner keeps notes and transport gated while
it retires unreferenced/unpinned old PCM, installs the candidate Sample Pool, Voice Pool and Track
table, and publishes all prepared voice maps. Existing explicit user pins are
retained. Ordinary loader pumping defers throughout the staging lease.

The session coordinator must reserve candidate storage and freeze live edits
for the lease. Staging does not reclaim the current session's memory for new
samples: insufficient headroom must fail while retaining the old session.
The session owner now orchestrates these primitives under the Project transaction lease.

## Session workflow

Open **Project > Project files**. Enter a name without an extension and choose
Save copy or Load. Names follow the same bounded character rules as Pattern
files. Load and New ask for confirmation before replacing unsaved state.
Status reads correlate to requests and retain completion; reconnects and long
jobs never automatically resend a mutation. Stale readback disables actions.

`storage/project_session.cpp` is the single foreground owner. During a job,
new notes, edits and competing SD operations are gated. Existing resident
playback continues during Save; transport Stop, MIDI clock ticks/stops and note releases remain
available. Streaming audition stops to give the file job the card. A failed
Load leaves the previous session intact with playback stopped.

Save captures the callback-owned Pattern and transport settings, accepted
mixer targets, all foreground Track settings and the selected Bank file path.
It exports one current-version (2.0) WXV snapshot per working Voice, named
`instrumentNN.wxv`, into a newly owned `wavex/projects/<name>/` directory and
snapshots edits for every Voice-referenced sample, including unassigned
sounds. WAV audio stays at its existing card path;
this is not a self-contained audio collection or a PCM render. Free-space
admission applies to directory creation, every WXV and the final Project file.
The `.wxp` publishes last, after checked writes/closes. Existing files,
directories and abandoned temporaries are never overwritten. A failed save
removes only its owned assets; a failed cleanup reports I/O failure and may
leave an orphan directory, which a later save must not overwrite.

Load decodes a private document, validates a referenced Bank's index, then
stages Voices and PCM while retaining the live Pool and Revert points.
File dimensions must match borrowed PCM as well as saved sample edits.
Missing dependencies, malformed metadata, insufficient memory or a failed
voice-stop acknowledgement abort before live replacement. The callback first
acknowledges transport pause without changing its settings. After all staging
succeeds, the owner commits the Pool/Tracks and selected Bank index, publishes
voice maps and mixer
settings, and awaits callback installation of the active Pattern and transport
settings before reporting completion. New uses the same stopped boundary with
empty Voice Pool/Tracks/Patterns/Songs and default settings. Explicitly pinned Pool
samples remain resident; unreferenced, unpinned old PCM is retired.

Bank restoration follows the [Bank policy](bank-persistence.md#project-restoration-and-editing-policy):
the saved filename identifies the Bank, only its index is restored, and Bank-only
samples are not preloaded. Missing/invalid Bank dependencies preserve the entire
old session. New and empty Bank references clear the selection on commit.

Solo is transient and cleared on successful Load/New; manual mutes are saved.
The frontend invalidates sample metadata caches at completion, since a retained
PCM ID can have different saved markers. Page entry reads retained Project
status and does not replay a stale Solo mask. Save leaves editor names, Revert
points and Solo unchanged. Inactive Pattern/Song slots remain in the retained
Project and survive a subsequent save; the active Pattern is editable/playable through the sequencer. Stopped slot
selection captures outgoing edits before installing another Pattern.

## Remaining work

- Run HV-007: real-card durability/reboot, interrupted saves, memory-pressure
  rollback, panel interaction and DWT measurements. Host/compile results do
  not establish a power-loss guarantee or a callback performance improvement.
- Validate Song editing/playback on hardware ([HV-009](../hardware-validation.md#hv-009--song-arrangement-and-playback))
  after defining the roadmap's Daisy-clock transition and edit rules.
- Complete selected-Bank restoration hardware checks in
  [HV-016](../hardware-validation.md#hv-016--bank-sd-transactions). Portable audio
  collection and missing asset repair follow their own roadmap designs.

## Validation

Host tests cover sparse and full-capacity round trips, hidden steps and locks,
Track mix/routing, Song references, bounded I/O, malformed/truncated files,
unknown chunks, duplicate chunks, future major versions, refusal of every
older (2.0, 2.1 and 3.0) version, non-canonical pad data and write failures.
They do not establish physical SD durability, audible continuity or power-loss
recovery. Host session tests cover commit/rollback ordering, mixer/settings and
hidden-step recall, missing later Voices, full cards, write failure and
missing voice-stop acknowledgement. Real LVGL tests cover confirmation,
long-running jobs, reconnects, stale state and timer retirement.

Loader host tests also verify Project snapshots retain the live name, undo,
revision and Sample Pool ownership, restore the edited sound into another
Track, and reject full cards and samples outside recall admission.

Staging tests cover a later missing Voice after an earlier one loaded,
close failure, cancellation during sample admission, retained live PCM/undo/
modulation state, and commit of shared/pinned samples. The registry snapshot
has independent records with preserved IDs/generations. No hardware session
replacement or recovery result is implied.

## Related

See [roadmap.md](../roadmap.md), [sequencer.md](sequencer.md) and
[track-and-patch-model.md](track-and-patch-model.md) for implementation order
and the full target ownership model.

### Current Pattern and Sample records

Project 2.x retains four note/velocity/gate lanes per Pattern step, Track
allocation overrides and Arp settings, Scenes, global LFO settings, sample
playback crossfade and EII preparation tags. Sample snapshots override external
sidecars before prepared voice maps are published. They retain no runtime Pool
ownership flags and do not enable held-DAC playback. See
[stereo sample editing](offline-sample-editing.md#stereo-markers-seam-checks-and-playback-crossfade)
and [EII preparation](offline-sample-editing.md#eii-preparation-as-built-groundwork-2026-09-28).

Two live transaction documents can consume about 14.7 MiB (7.33 MiB each since
Stage 4) of the shared SDRAM
arena, plus candidate Sample/Voice storage. Allocation failure must preserve
the current session rather than evicting its dependencies. Host tests cover
every unassigned Pool slot, shared Track references, missing unassigned assets
and strict format rejection; physical validation remains open in
[HV-048](../hardware-validation.md#hv-048--instrument-pool-and-project-20).
