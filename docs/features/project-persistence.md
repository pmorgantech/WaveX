# Project persistence

**Status:** Project Save, Save as, Load and New are connected to the Project files
screen and the foreground session owner. Both firmware images compile; host tests
exercise the real codec, file job, session, Bank owner and UI lifecycle. Reboot, card
interruption, memory-pressure recovery and callback timing remain open in
[HV-007](../hardware-validation.md#hv-007--project-save-load-and-recovery) and the
Project 4.0 checks in [HV-050](../hardware-validation.md#hv-050--presets-flattened-keys-layers-program-change-bank-40-project-40-the-global-cursor-and-mode-and-tab-navigation)
(050k). [Pattern management and queued launch](pattern-management.md) are connected;
[Song management and execution](song-sequencing.md) use the same persisted records.

**History.** Projects 2.x and 3.0 to 3.1 embedded a table of per-Voice `.wxv`
snapshots; 3.2 (Stage 6a) added the Preset Pool and Tracks bound to Preset slots. Project
4.0 (Stage 7c, decision 16) holds the **sequence only**: it no longer embeds Voice
snapshots or Preset records. Its sounds are an ordinary Bank 4.0 file,
`<project folder>/sounds.wxb`, and Tracks name Preset slots of that Bank. Projects
below 4.0 are refused, never converted (roadmap decision 5); recreate them from current
firmware. Project Save also gained an in-place Save, and the Daisy now owns an
unsaved-changes state that Load and New honour.

## Contents

- [Ownership and contents](#ownership-and-contents)
- [Folder layout](#folder-layout)
- [File transaction](#file-transaction)
- [Session workflow](#session-workflow)
- [Unsaved changes](#unsaved-changes)
- [Remaining work](#remaining-work)
- [Validation](#validation)
- [Related](#related)

## Ownership and contents

A Project owns up to 128 named Patterns, 16 Songs, 8 Scenes, one Performance (16 Track
settings and mixer strips), the default tempo and transport input settings, the global
LFO, the master gain, the per-path sample edits and the name of its sounds Bank. A Song
contains up to 128 ordered Pattern references with nonzero repeat counts and its own
tempo. Pattern steps retain all 64 positions, including positions hidden by a shorter
pattern length, and all four parameter locks.

The data types live in
[project_data.hpp](../../firmware/shared/sequencer/project_data.hpp). Pattern
references are stable slot numbers, not compacted array positions. An unused slot
stays unused across save/load. Each Track stores a **Preset slot number** (or the
unassigned sentinel), plus MIDI input, allocation override, Arp, priority, Program
Change, gain, pan offset and mute. Several Tracks can name one Preset slot. Runtime
Voice, Preset and Sample IDs and pointers are never persisted.

The **sounds** are not in this document. The Voice Pool and Preset Pool of the moment
are the Bank [`sounds.wxb`](bank-persistence.md#project-sounds-and-editing-policy) in the
Project's own folder, written by the Bank writer, so a Project is self-contained: it
does not depend on a Bank in the Banks folder, and a Voice that no Preset names is kept.
The Preset slots Tracks name are slots of that Bank, and Load replaces the Pools with
it by Replace complete set, so a Track plays the same Preset slot number it did when
saved.

Sample edits are Project-owned snapshots keyed by the full, case-sensitive WAV path,
matching Pool identity. Up to 1024 unique paths retain trim/loop markers, gain, fades
and channel mode. Saved rate/frame/channel/bit-depth dimensions must match the loaded
dependency before the edits are applied; its runtime ID, generation and residency
remain intact. These dimension checks do not detect replacement PCM with identical
dimensions. Ordered records and an explicit count detect missing/duplicate entries
without a large decoder bitmap. This is Project-scoped metadata, not a global sidecar
that changes the same WAV in every Project. Save captures an edit record for every
sample some Voice uses; Load applies them after the Voices land and takes no markers
from sidecars, so an external sidecar, even a corrupt one, cannot change or fail a
Project. A record that no longer matches its file is reported (see
[Session workflow](#session-workflow)) rather than rolled back. Standalone Sample
sidecar saving remains separate.

Pattern swing remains explicit (50–75), matching the current scheduler. The future
Song-default swing inheritance described in the target model has not been added to this
codec or the scheduler. Melodic gate lanes and Scenes are persisted; later
effects/settings require explicit schema changes.

## Folder layout

```text
0:/wavex/projects/<name>.wxp          the Project file (sequence)
0:/wavex/projects/<name>/sounds.wxb   its sounds (Bank 4.0)
```

The Project file records the Bank's file name relative to the folder (`sounds.wxb`,
validated as a plain `<name>.wxb`: no directories, no `..`, no drive), so the folder can
be copied or renamed as a unit. WAV audio stays at its existing card path; this is not a
self-contained audio collection or a PCM render (use Bank Save copy with WAVs for that).

## File transaction

[project_file.hpp](../../firmware/shared/wxcf/project_file.hpp) defines the
schema: WXCF Project file type 6, version **4.0**, with HEAD, the sounds-Bank
reference (chunk 2), compact per-Track records, per-Pattern, per-Song, per-Scene,
per-sample edit, global LFO and Track Arp chunks. The file header and every known chunk
must carry exactly that version.

| WXCF file type | Version written | Readers accept |
|---|---|---|
| 6 (Project) | 4.0 | 4.0 only |

The retired Voice mask (chunk 6), Voice paths (0x600+), Preset mask (7) and Preset
records (0x700+) of 3.2 are not written; an unknown chunk is skipped, so a stray one in
a 4.0 file is ignored. The decoder requires the sounds-Bank reference, all 16 Track
records, the HEAD, global LFO and Arp chunks and the sample table, and refuses a Track
that names a Preset slot beyond the Pool. Whether the Bank holds that Preset is checked
at Load against the Bank's index.

**Stored-format resets (Stages 3, 4, 6a and 7c).** Projects written before 4.0 (2.0,
2.1, 3.0, 3.1 and 3.2) are refused. Version 4.0 embeds Patterns in the Pattern 2.0 step
record (51 bytes: a 16-bit pad mask plus 16 per-pad velocities packed 7 bits each, no
per-row melodic flag; see
[Pattern management](pattern-management.md#pattern-file-format)). The decoder reports
Invalid, the Daisy answers `PROJECT_BAD_FILE`, and the Project Files page says the file
is invalid or from an older WaveX version and must be recreated. There is no
compatibility translation. Float bit patterns and integer records use explicit
little-endian encoders. No native C++ structure layout is an on-disk contract.

Encoder and decoder expose Advance(), returning More, Done, Invalid or IoError. Each
advance transfers at most 280 bytes; a pattern step or song entry is processed
independently so the foreground storage job can yield. Unknown chunks are skipped in
bounded slices. Files are capped at 8 MiB. Chunks cannot repeat, booleans and finite
numeric ranges are checked, and Song references must name populated Pattern slots before
the decoder returns Done.

The caller must own a private transaction workspace. The complete Project is a
multi-megabyte foreground document (7.30 MiB, 59,616 bytes less than the 3.2 document
that held the Voice paths and Preset records): never construct it on either MCU's stack
or make it callback-visible. The device reserves retained and candidate documents
through the sample allocator; they count against available sample memory. The retained
document keeps inactive Pattern and Song slots between transactions. Candidate storage
is released after failure or promoted only on success. Playback retains its current
prepared Pattern while decoding takes place.

A failed decode may have changed the private workspace. Publish nothing until Done. File
adapters must check every read, write, close and rename, and use a new temporary file
plus checked rename to publish a save, following the existing Pattern store.

`storage/project_file_job.hpp` provides that foreground file adapter. It first runs the
real encoder against a counting sink in bounded batches, validating the complete Project
and measuring its exact serialized size before any file is created. Free-space admission
includes the standard cluster/directory headroom. Saves use a new request-specific
temporary and checked close/rename. A **new name** never overwrites an existing file or
abandoned temporary. A **replace** save (Project Save over the current Project) writes the
new file beside the old one, moves the old one aside to `<name>.wxp.old`, renames the
new one into place and removes the backup, or moves the backup back if the rename fails.
Cancellation removes only a temporary created by that job. Loads decode into
caller-owned private scratch and report success only after a checked close; they never
install runtime state. Each pump advances at most eight codec records, and FatFs
adapters use sub-sector transfers through an AXI SRAM FIL. The session owner must keep
save input immutable for both encoding passes and must retain its scratch until
completion.

## Session workflow

Open **Project > Project files**. Enter a name without an extension and choose **Save**
(the Project's own name, in place), **Save as...** (the typed name), **Load** or
**New**. Names follow the same bounded character rules as Pattern files. Status reads
correlate to requests and retain completion; reconnects and long jobs never
automatically resend a mutation. Stale readback disables actions.

`storage/project_session.cpp` is the single foreground owner. During a job, new notes,
edits and competing SD operations are gated. Existing resident playback continues
during Save; transport Stop, MIDI clock ticks/stops and note releases remain available.
Streaming audition stops to give the file job the card. The Bank owner
(`BankSession`) runs the sounds file; the Project session pumps it and never lets the
main loop pump it at the same time, so one pump per loop turn drives it.

**Save as (new name) and Save (in place)** share one path:

1. Capture the callback-owned Pattern, transport settings, accepted mixer targets and
   all foreground Track settings.
2. Check free space; create the Project folder (a new name must not already have a
   `.wxp` or folder; an in-place Save reuses its folder).
3. The Bank owner writes the whole Pools as a Bank to a temporary name in the folder
   (`.sounds-<id>.tmp`). Unsaved resident audio gets a durable path as part of the
   Voice snapshots. A failed write removes its own temporary file and fails the Save
   with the Bank's error; nothing else has changed yet.
4. Capture the sample-edit records of every sample a Voice uses.
5. Swap the Bank into place: an existing `sounds.wxb` is moved aside to
   `.sounds-<id>.old` and the temporary file renamed to `sounds.wxb`.
6. The Project file is written to its own temporary file and renamed into place (a
   replace save moves the old `.wxp` aside first, as above). The `.wxp` publishes last.
7. On success the moved-aside copies are removed. On any failure after step 3 the
   session puts everything back: the new Bank is removed and the previous Bank renamed
   back, the temporary and any folder the request created are removed, and the error is
   reported. The previous Project, if any, is intact.

Free-space admission applies to the folder, the Bank estimate and the final Project
file. Existing files, folders and abandoned temporaries are never overwritten except by
the in-place Save's own swap.

**Load** replaces the sounds first, then the sequence:

1. Pause the callback's transport and stop all voices (a refused stop fails with
   `PROJECT_AUDIO_BUSY`).
2. Decode the Project file into private scratch (`PROJECT_NOT_FOUND`, `PROJECT_BAD_FILE`).
3. Open and index the folder's sounds Bank (decode only the index). A missing file is
   `PROJECT_SOUNDS_MISSING`; a damaged, truncated or pre-4.0 Bank is
   `PROJECT_SOUNDS_REFUSED`; a Track naming a Preset slot the Bank lacks is
   `PROJECT_DEPENDENCY`. Nothing has changed yet.
4. Run the Bank owner's **Replace complete set** on that file with its preflight: every
   Voice's WAV header is probed against the memory that releasing the outgoing set would
   free. A missing WAV, a memory shortfall or a refused stop fails with
   `PROJECT_DEPENDENCY`, `PROJECT_NO_MEMORY` or `PROJECT_AUDIO_BUSY` and changes nothing.
   Then the point of no return: the outgoing Voices are released and the Bank's Voices
   (named by a Preset or not) and Presets are loaded at their slot numbers. A late
   failure leaves those Voices or Presets missing and is reported as `PROJECT_PARTIAL`.
5. Bind each Track to its saved Preset slot with its saved MIDI, allocation, Arp and
   mixer settings; apply the sample edits (an edit whose file changed is reported as
   `PROJECT_PARTIAL`, not rolled back); restore the mixer, global LFO and the active
   Pattern; republish the prepared voice maps; await the callback's installation of the
   Pattern and transport settings.
6. Report completion.

Unlike the 3.2 Load, which staged the whole new session beside the old one and swapped
atomically, 4.0 Load follows the Bank's Replace complete set: the old and new sets cannot
both be resident, which is what lets a Project use most of the sample memory. A failure
before step 4's point of no return keeps the old session (with playback stopped, as
before); after it the sounds are the Bank's and any shortfall is listed. The previous
sequence stays in place until step 5.

**New** clears the sequence and **keeps the sounds**: Tracks are unbound and reset
(MIDI input per Track, default mix and Arp), Patterns, Songs, Scenes, tempo and global
LFO return to defaults, and the Voice and Preset Pools are left as they are. This is a
judgement call (decision 16 does not say): New is a "new sequence", the sounds are the
musician's working set and may be unsaved, and starting a new sequence over the same
sounds is the common case. A Load replaces sounds when a different set is wanted. The
Project is nameless afterwards, so the next Save asks for a name; unsaved sound changes
survive New and are still reported as unsaved.

Solo is transient and cleared on successful Load/New; manual mutes are saved. The
frontend invalidates sample metadata caches at completion, since a retained PCM ID can
have different saved markers. Page entry reads retained Project status and does not
replay a stale Solo mask. Save leaves editor names, Revert points and Solo unchanged.
Inactive Pattern/Song slots remain in the retained Project and survive a subsequent
save; the active Pattern is editable/playable through the sequencer. Stopped slot
selection captures outgoing edits before installing another Pattern.

## Unsaved changes

The Daisy owns the unsaved-changes state and reports it in the Project status
(`dirty`: bit 0 sounds, bit 1 sequence). `ProjectSession` keeps one digest of each taken
at the last Save, Load or New (the first read after boot is the baseline) and compares
them with the current ones when a request arrives and every few hundred main-loop turns
while idle; it pushes the status when the bits change. The digests are FNV-1a over the
state that can differ from the saved copy:

- **Sounds:** every Voice and Preset slot's identity and revision (so Voice, Preset, Pool
  and Track-binding edits move it) and the saved edit fields of every sample some Voice
  uses (markers, gain, fades, channel mode, loop).
- **Sequence:** the Tracks' records (Preset slot, MIDI in, polyphony, priority, Program
  Change, allocation override, Arp), the mixer revision (levels, pans, mutes and
  Scene recall), master gain (Solo is transient), the global LFO, the transport's session
  settings (tempo, clock source, input mode, quantize) and a counter of user edits to the
  working Pattern (step edits, recorded notes and locks, live erase; swapping a Pattern
  in or a Song advancing does not count), plus counters of Pattern-slot
  creations/copies/renames, Song edits and Scene stores/clears in the retained Project.

A Load or New whose request does not carry `PROJECT_DISCARD_CHANGES` is refused with
`PROJECT_UNSAVED` when either bit is set, so a stale view in the frontend can never lose
work. The frontend asks **Save / Discard / Cancel** (the rule is
[`project_flow.hpp`](../../firmware/shared/spi_protocol/project_flow.hpp), host-tested):
Cancel sends nothing; Discard sends the request with the flag; Save sends `PROJECT_SAVE`
(the Project's own name) or, for a Project never saved, asks for a name and sends
`PROJECT_SAVE_COPY`, and sends the Load or New only if that Save succeeded. Save uses the edit revision and transport settings
published with the captured Pattern. A recorded gate that changes during the write
therefore keeps the sequence dirty. Load clears both bits and New resets only the
sequence baseline. Failed operations retain the previous baselines.

Only mount recovery removes Project transaction markers after an interrupted Save.
A failed folder pass or Bank rollback preserves the markers. Project file operations
report an I/O error until a successful Project recovery pass on remount, preventing
a second Save from superseding a Bank that still needs recovery.

## ROM waveforms and the boot baseline (Stage 8b)

`<Project>/sounds.wxb` stores `rom:` sample paths verbatim, so a Project built from the
Init sounds loads with no sample file on the card ([Bank persistence](bank-persistence.md#rom-waveform-references-stage-8b)).
Loading a Project that unloaded the tables registers them again from flash. At boot the
Daisy builds the Init Voices and Presets and binds Track 1 before the first digest is
read, so a fresh device reports no unsaved changes; Clear all sounds then Project New
leaves the sounds empty (New keeps the sounds) and the defaults return only at the next
boot.

## Remaining work

- Run HV-007 and HV-050 (050k): real-card durability/reboot, interrupted saves,
  memory-pressure rollback, a Load of a large Project, panel interaction and DWT
  measurements. Host/compile results do not establish a power-loss guarantee or a
  callback performance improvement. The in-place Save swaps files with renames, not a
  journaled transaction: a power loss between the two renames can leave a new
  `sounds.wxb` beside the previous `.wxp` (still loadable) or a `.old` file behind.
- Validate Song editing/playback on hardware ([HV-009](../hardware-validation.md#hv-009--song-arrangement-and-playback))
  after defining the roadmap's Daisy-clock transition and edit rules.
- Complete Bank restoration hardware checks in
  [HV-016](../hardware-validation.md#hv-016--bank-sd-transactions). Portable audio
  collection and missing asset repair follow their own roadmap designs.

## Validation

Host tests cover sparse and full-capacity round trips, hidden steps and locks, Track
mix/routing, Song references, bounded I/O, malformed/truncated files, unknown chunks,
duplicate chunks, future major versions, refusal of every older (2.0 to 3.2) version,
the sounds-name rules (plain `.wxb` only), mandatory Bank reference, Track Preset-slot
range, non-canonical pad data and write failures. File-job tests cover the replace save
(atomic swap, failed write, failed rename).

Session tests cover: Save writing `sounds.wxb` and the Project; a Load round trip that
restores both the sounds and the sequence; New keeping the sounds; a missing,
garbage or pre-4.0 `sounds.wxb`, a missing WAV, a refused stop and a Load with unsaved
changes (`PROJECT_UNSAVED`) all changing nothing (filter value, sample identity, memory
in use, Voice and Preset counts and name checked); full cards and failed writes leaving
no files; an in-place Save that fails or has a rename fail leaving the previous Project
byte for byte; Save with no name or another name refused; Load of a full 128-Voice pool;
and the dirty state through Voice, Preset, sample, Pattern, mixer, Track, tempo and Scene
edits, Save, Load and New. Real LVGL tests cover the Save / Discard / Cancel flow
(Cancel, Discard with the flag, Save then Load only on success, a never-saved Project
asking for a name, a Daisy `PROJECT_UNSAVED` refusal asking again) and the new error
texts. They do not establish physical SD durability, audible continuity or power-loss
recovery.

## Related

See [roadmap.md](../roadmap.md), [sequencer.md](sequencer.md) and
[track-and-patch-model.md](track-and-patch-model.md) for implementation order and the
full target ownership model, [Bank persistence](bank-persistence.md) for the sounds file,
and the [Voice/Preset roadmap](../voice-preset-roadmap.md) for decision 16.

Two live transaction documents (current and scratch) consume about 14.6 MiB of the
shared SDRAM arena (7.30 MiB each), plus the Bank owner's candidate while a Load
runs. Allocation failure must preserve the current session rather than evicting its
dependencies. Physical validation of the Pool-based Project remains open in
[HV-048](../hardware-validation.md#hv-048--voice-pool-and-project-20) and
[HV-050](../hardware-validation.md#hv-050--presets-flattened-keys-layers-program-change-bank-40-project-40-the-global-cursor-and-mode-and-tab-navigation).
