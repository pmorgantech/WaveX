# Bank persistence

A Bank (`.wxb`) is a saved copy of the **sounds**: up to 128 numbered Presets and up to
128 numbered Voices (Voice/Preset roadmap Stage 7c, decision 16). A whole-set Bank
holds the entire Voice Pool, including Voices no Preset references, and the entire
Preset Pool; an exported subset holds chosen Presets and the Voices they name. A
Project keeps its sounds as an ordinary Bank in its own folder
([Project persistence](project-persistence.md)). The codec, SD transactions,
foreground session, Banks grid and Presets page are host-tested and both firmware
images compile; physical SD/audio acceptance is open in HV-016 and HV-050 (050h, 050k).
MIDI Program Change selects resident Preset slots; MIDI Bank Select, selected-Track
recall and Bank Preload are retired. Electrical MIDI and full-load timing remain
hardware gates.

**History.** Bank 1.x and 2.0 held 128 numbered *Voice* slots (Instruments, then
Voices) and a Track-to-slot Store copy, Clear copy, slot copy/move tools and an
older Bank Manager page. Bank 3.0 (Stage 6c) replaced the slots with Presets and a
deduplicated table of only the Voices they referenced, and retired those tools.
Bank 4.0 (Stage 7c) stores the whole Voice Pool at its slot numbers, so Voices no
Preset names are kept, and gives Presets' references the Voice slot numbers directly
instead of table indices; Save as Bank writes the whole set and a new Export selected
writes a subset. Under roadmap decision 5 nothing older than 4.0 is read: recreate
Banks from current firmware. The live sets are the 128-slot Preset Pool and the
128-slot Voice Pool; a Bank is a saved copy of both, imported by copy (see
[architecture §5.3](../architecture.md#numbered-pool-slots-bank-load-and-program-change-decided-2026-10-06)).

## Contents

- [Model and format](#model-and-format)
- [Foreground transactions](#foreground-transactions)
- [SD transaction adapter](#sd-transaction-adapter)
- [Banks grid and Presets page](#banks-grid-and-presets-page)
- [Import](#import)
- [Save as Bank and Export selected](#save-as-bank-and-export-selected)
- [Save copy and New](#save-copy-and-new)
- [Project sounds and editing policy](#project-sounds-and-editing-policy)
- [Clear all sounds](#clear-all-sounds)
- [MIDI Program Change: resident Preset slots](#midi-program-change-resident-preset-slots-2026-10-07)
- [Retired features](#retired-features)
- [Validation and remaining work](#validation-and-remaining-work)
- [Related](#related)

## Model and format

A Bank owns up to 128 numbered **Preset** slots and up to 128 numbered **Voice**
slots. A Preset slot is empty or holds one Preset record; a Voice slot is empty or
holds an embedded WXV Voice. Voice slot *n* is the Voice Pool slot the Voice was saved
from, and a Preset's references are those Voice slot numbers, so a Bank is
self-contained without a translation table. A whole-set Bank has every Voice of the
Pool; a Voice no Preset references is still stored. An exported subset has only the
selected Presets and the Voices they name, still at their original slot numbers.
An importer places Voices into whatever Voice Pool slots are free (Add / Replace) and
rewrites the references, or installs slot *n* at slot *n* (Replace complete set).
Preset slot numbers never compact on save. Voices reference samples by card path. An
imported Preset and its Voices are working copies; editing them does not change the
Bank.

[bank_file.hpp](../../firmware/shared/wxcf/bank_file.hpp) defines WXCF file
type 7, version **4.0**. The chunks are:

| Chunk | Content |
|---|---|
| `HEAD` (1) | Bank name, 24 bytes |
| Preset slot *n* (0x100 + *n*) | One fixed-size Preset record, the layout [`preset_record.hpp`](../../firmware/shared/wxcf/preset_record.hpp) defines, with Voice slot numbers in its references. The Bridge flag is never stored |
| Voice slot *m* (0x200 + *m*) | A 28-byte prefix (name, tags) followed by the complete WXV stream. The codec reuses the WXV writer and reader rather than defining another Voice encoding |

| WXCF file type | Version written | Readers accept |
|---|---|---|
| 7 (Bank) | 4.0 | 4.0 and later 4.x; embedded WXV 2.1 and later 2.x |

A Bank below 4.0, or one whose embedded Voice is below the current WXV version, is
refused: the index scan reports Invalid, the Daisy answers `BANK_BAD_FILE` and the
Bank pages say the Bank is invalid or from an older WaveX version and must be
recreated. There is no read compatibility; a Bank 3.0 file must be saved again from
the Pools.

The resident index (`BankFile::Index`) holds the Bank name, each Preset slot's name,
tags, type, reference count and file offset, and the file offset of each Voice slot.
It occupies 4,632 bytes, so the Daisy's AXI SRAM does not grow. Files are capped at
8 MiB plus 64 KiB (a whole Voice Pool of maximum-size Voices and the Presets) and each
embedded Voice at 64 KiB. A Preset record is 168 bytes.

## Foreground transactions

`IndexDecoder` transfers at most 128 bytes per `Advance` call and rejects
duplicate Preset slots or Voice entries, invalid framing, truncated payloads,
Preset headers with an unknown type or more than eight references, malformed
Voice prefixes, and unsupported or older versions. Unknown chunks are skipped in
bounded slices. Only publish the private index after Done.

Index loading validates framing, Preset headers and embedded WXV headers, not every
Preset body or Voice document. `ReadPreset` decodes and validates one Preset record
and requires every Voice reference to name a Voice slot the Bank holds. `ReadVoice` validates one Voice through a bounded stream that ends at that
entry's boundary; it cannot read into another chunk, and its name and tags must
match the chunk prefix. Decode into private scratch and validate sample admission
before changing a Track or the Pools.

`Encoder` writes one Preset or one Voice per append and reports success only after
`Finish`, which refuses a Bank whose Presets name a Voice slot that was never
written. Unlike the cooperative index scan, an append is not a per-record
yielding operation. `BeginCopyVoice`/`CopyNext` preserve the serialized WXV bytes
of an unchanged Voice, including embedded extensions, in at most 128-byte slices.
Incomplete copies cannot finish successfully. The SD adapter owns temporary files,
checked close/rename, and failure cleanup. All of this runs in the foreground; no
Bank I/O belongs in the callback.

## SD transaction adapter

[`BankFileJob`](../../firmware/daisy/src/storage/bank_file_job.hpp) supports
creating an empty named `.wxb`, copying an existing Bank to a new name (optionally
with its WAVs), composing a Bank from supplied Presets and Voices (Save as Bank,
Export selected), scanning an index, and decoding one selected Preset or Voice into
private scratch. Two additions serve Projects: `ComposeAt` writes the Bank to a
caller-chosen temporary path in the Project's folder and leaves the closed file for the
caller to rename into place, and `SourceOverride` makes `LoadIndex`, `ReadPreset` and
`ReadVoice` read a full card path instead of `banks/<name>.wxb`, so a Project's
`sounds.wxb` imports through the ordinary session.
The session passes the index it already holds, so each record read goes straight to
its offset instead of rescanning the whole file. The job holds one index and two
FatFs handles; it never allocates 128 Voice documents.

The caller owns card-job serialization and keeps the source file immutable until
completion. The job lives in AXI SRAM because its FatFs sector windows must be DMA
accessible. Read/write adapters transfer less than a sector; copies and index scans
advance in 128-byte slices. Encoding and decoding process one bounded record per
foreground pump, so their worst-case service latency still needs physical
measurement before this integration is accepted for performance use. Sparse UI
timings are recorded in HV-016; they do not bound a full Bank or the largest Voice.

Saves call the existing free-space admission helper before creating directories or
files: a copy admits its source's size, a composed Bank an estimate from its record
counts (a Preset record each and headroom per Voice, since a Voice's size is known only
once it is snapshotted); a write that outgrows the card fails and removes its temporary
file. They use a unique exclusive temporary
file, check both file closes, then publish under the new name. Existing destinations
and unowned temporaries are preserved. Cancellation and failure remove only the
temporary owned by that job. FatFs requires files to be closed before
[rename](https://elm-chan.org/fsw/ff/doc/rename.html), and
[read-only seeks](https://elm-chan.org/fsw/ff/doc/lseek.html) can clip at EOF; the
adapter verifies the actual position before reading a record.

Index/read success alone never changes a Pool or replaces a live Bank. The
foreground session publishes completed operations and serializes this job with
Project, Voice, Pattern and card operations.

## Banks grid and Presets page

The [Banks grid](../ui-architecture.md#banks-ui-v3-2026-10-07) shows the open
Bank's 128 Preset slots, eight pages of 16, each with the Preset's name and type
(KEYS or DRUM) and its Voice count. The Daisy answers one `BANK_GET` per slot with
that Preset's name, type and reference count, and every status also carries the
Bank's Preset and Voice counts. Open lists saved `.wxb` files in `/wavex/banks`
(portable sample folders and the parent row are excluded, so all 500 file slots
remain available). Selection obtains fresh Bank status before opening; disconnect
or expired readback cancels the choice.

The [Presets page](../ui-architecture.md#presets-voicepreset-stage-6b-2026-10-09)
reaches the Banks grid two ways: **Import…** on an empty Preset slot opens it to
import exactly one Bank Preset into that slot, and Shift → **Import…** opens the
multi-select grid. Shift → **Save as Bank…** opens the export mode, where **Whole
set…** saves every Preset and every Voice and **Export marked…** saves the marked
Presets with the Voices they name. The Banks grid's own **Save as Bank…** saves the whole
set, and its Shift → **Voices: Named / All** decides whether Add and Replace also bring
the Bank's other Voices. The Voices page does not import from or save to a Bank.
Standalone `.wxv` file import into a Voice Pool slot is unchanged.

[`BankSession`](../../firmware/daisy/src/storage/bank_session.hpp) owns one active
index and saved Bank name. Files are immutable named files: New, Save copy and Save
as Bank each write a new file and select it only after an index reload. There is no
unsaved Bank working copy. Requests carry an identity and expected Bank revision;
changing Bank revision cancels a pending choice, stale or disconnected status
disables submission, and reconnect never replays a mutation. There is no UI
cancellation after a card operation starts. Resident sequencing and MIDI clock
continue while the foreground job runs. Sample audition closes and competing
edits/new note requests are held off; note-off and clock/transport handling remain
available.

## Import

`BankSession::RequestImport` copies selected Presets of the open Bank, with the
Voices they name, into the Project's Preset Pool and Voice Pool. The request
is `BankImportMessage` (`MSG_BANK_IMPORT`, protocol 25): a request id, the Bank
revision the selection was made against, the operation, flags, an optional
destination and a 128-bit selection of **Bank Preset slots**. A completed import
invalidates the ESP32's cached Pool views.

| Operation | Preset destination | Voices | Tracks |
|---|---|---|---|
| `BANK_IMPORT_ADD` (default) | Each Preset's own slot number when free, otherwise the first free Preset slot. Own numbers are reserved before any Preset moves. With `destination` set and one Preset selected, that chosen empty slot (`BANK_STALE` if it has filled) | The Voices the selected Presets name, copied into free Voice Pool slots, ascending. A resident Voice is never reused, even an identical one: proving identity would cost a snapshot per Voice, so Add always copies | Unchanged; no voice stop |
| `BANK_IMPORT_REPLACE` | The same slot numbers; requires `BANK_CONFIRM_REPLACE`. An occupied slot keeps its Preset's identity and gets the imported contents and a new revision | As Add: copied into free slots; the replaced Preset's old Voices stay in the Pool | Each Track that played a replaced Preset now plays the imported one in the same slot number; only those Tracks are stopped |
| `BANK_IMPORT_ALL` (**Replace complete set**) | The whole Preset Pool becomes the Bank: every Bank Preset at its own number, every other Preset removed. Presets keep their identity where a slot is reused | The whole Voice Pool becomes the Bank's Voices, slot *n* at Voice slot *n*, **including Voices no Preset names** | Every Track is stopped. A Track keeps its Preset slot number: it plays the new Preset in that slot, or nothing if the Bank has none there |

`BANK_IMPORT_ALL` ignores the selection (send it empty) and is also confirmed. An
empty Bank (no Preset and no Voice) is refused. A Preset whose Voices all failed to
load in a complete-set replace is not placed and is listed as missing; one whose
Voices partly failed keeps the references that loaded.

**Voices no selected Preset names (Stage 7c).** Add and Replace do not import them; the
`MSG_BANK_IMPORT_RESULT` reports how many were left in the Bank (`voices_skipped`) and
the Banks grid says so. `BANK_IMPORT_ALL_VOICES` (flag bit 1, Add and Replace only)
brings them too, into free Voice slots; with it an Add may select no Preset and imports
just the Bank's Voices. Replace complete set always brings every Voice and rejects the
flag.

**Preflight.** Every mode checks its needs before it changes anything and refuses
with a size report: free Voice Pool slots, free Preset Pool slots (Add only; Replace
overwrites a slot and a complete set replaces the pool), sample memory and free
Sample Pool records. Preset destinations are planned at the request; the selected
Presets are then read to find which Voices they name, the Voices to bring are decided
(those, or every Bank Voice for a complete set or the all-Voices flag) and Voice
destinations are planned (`BANK_POOL_FULL` and `BANK_PRESET_FULL` carry the counts). The
probe pass reads each needed Voice and one WAV header per main-loop pump, counting every
file not already resident once across the whole selection, keyed by path like the Pool,
and compares those bytes and distinct files with the free sample memory (after the
shared load reserve) and free Sample Pool records. A full Voice Pool does not stop the
probe, which loads nothing. A missing or unsupported file refuses with
`BANK_DEPENDENCY`; a shortfall refuses with `BANK_NO_MEMORY` before any PCM is staged.
After an accepted import completes, its `MSG_BANK_STATUS` is followed by one
`MSG_BANK_IMPORT_RESULT` giving each Bank Preset's destination slot, the Voices copied
and left behind, and the preflight's needed and available bytes, new and free sample
records, and Voice and Preset slot counts, so a refusal names the shortfall. The
preflight is an estimate: allocator granularity can still refuse during staging,
which remains the authority.

Add and Replace stage everything in a private candidate (SDRAM, the sample
allocator, never AXI SRAM) and commit all or nothing: nothing is visible in the live
pools until every Voice has landed. The candidate holds a copy of both pools and the
selected Presets as read. Missing or unsupported dependencies, card errors and memory
refusals discard all newly staged PCM and leave the live pools, Tracks and samples
unchanged. Replace keeps the old and new samples of the replaced Presets resident
until commit; the preflight does not credit the outgoing samples.

### Replace complete set

Old and new sets cannot both be resident, so this path is not all-or-nothing:

1. **Preflight, no change.** The probe pass counts the incoming Voices' new files
   and records resident files it uses. Available memory and records are credited
   with what releasing the outgoing set would free, excluding samples the incoming
   set uses, pins, render leases and retired voices. A shortfall or a missing file
   refuses before anything changes.
2. **Release.** Every Track is stopped through the Bank stop fence; a refused stop
   changes nothing (`BANK_AUDIO_BUSY`). Every working Voice is removed and samples
   nothing else retains are freed. Samples the incoming set uses stay resident.
   Presets and Track bindings stay until step 4.
3. **Load Voice by Voice.** Each Bank Voice, referenced or not, is read and staged as
   its own additive transaction into the emptied Voice Pool at its own slot number. A
   failure discards only that Voice's newly staged PCM.
4. **Install Presets.** The Bank's Presets are written over the pool at their slot
   numbers, references remapped to the Voice slots that landed; Presets the Bank has
   no slot for are removed and their Tracks unbound. The outcome is `BANK_OK`, or
   `BANK_PARTIAL` when some Voices or Presets failed; the result lists the Presets
   that landed. There is no rollback to the released set, and unsaved edits to the
   outgoing Voices and Presets are lost, as confirmed by the user. User pins remain
   session-owned.

## Save as Bank and Export selected

`MSG_BANK_EXPORT` (`BankExportMessage`) names a new Bank and selects Preset slots.

- **Save as Bank (whole set):** an empty selection. Every occupied Preset is written to
  its own slot number and **every occupied Voice** to its own Voice slot number,
  whether or not a Preset names it. Nothing is left out (`omitted` is 0). A Pool with
  no Preset and no Voice has nothing to save (`BANK_EMPTY_SLOT`).
- **Export selected:** a non-empty selection. The selected Presets are written to the
  same slot numbers, and only the Voices they name, at their Voice slot numbers. The
  status reports how many live Voices were left out (`omitted`). A selected empty
  Preset slot is refused (`BANK_EMPTY_SLOT`).

A reference to an empty Voice Pool slot is dropped from the written copy. An invalid
name or a stale revision is refused before any card work; an existing file is never
replaced (`BANK_EXISTS`).

`BankSession::RequestExport` plans the Preset and Voice slot sets, then composes the
file through `BankFileJob::Compose`: free space is admitted for an estimate from the
counts before the temporary file is created. Presets are appended in ascending slot
order, then each Voice is snapshotted by identity (`SfzLoader::BeginBankSnapshotId`,
with the usual card dependency checks, which also give an unsaved resident sample its
durable path) and appended in ascending slot order. A dependency or card failure
discards the temporary file. On success the file is published through the same checked
close and rename as Save copy, and its index opens as the current Bank.

## Save copy and New

Banks grid → Shift → **New…** creates an empty named Bank. Shift → **Save copy…**
asks for a separate new name, then for confirmation with **WAVs: Off/On** (reset to
Off on each entry); On sends `BANK_WITH_SAMPLES` on `BANK_SAVE_COPY`. The active
Bank and Tracks stay unchanged until the new file is published and its index
reloads. A plain copy re-encodes the Presets and streams each Voice document
byte-for-byte, so unknown embedded WXV extensions survive.

With WAVs On the foreground adapter scans every Voice slot and stats every
Zone source before creating the destination folder. It reserves space for the new
Bank and all WAV copies, copies each Zone's WAV in 4 KiB main-loop chunks to
`banks/<name>/samples/<voice slot>-<zone>.wav`, rewrites that Zone's path in a private
document and appends it to the new Bank. A WAV used by several Zones currently gets
one copy per Zone; a full Bank needs capacity and timing measurement before
physical acceptance. A failed copy deletes its partial WAV and temporary Bank file;
completed WAVs from an earlier stage of that attempt may remain for a retry. The
serialized WXV is decoded and re-encoded for this option, so unknown future WXV
chunks are not retained in the portable copy. Host SD tests cover successful path
rewrite, missing sources, preflight space refusal and partial copy cleanup; physical
card and loaded-audio acceptance remains HV-038.

## Project sounds and editing policy

A Project no longer records a Bank from the Banks folder: it owns one. **Project Save**
writes `<project folder>/sounds.wxb`, a normal Bank 4.0 of the whole current Pools,
through the same writer as Save as Bank
(`BankSession::BeginProjectExport` composes it at a temporary name in the folder). **Project
Load** runs the Bank's Replace complete set against that file
(`BankSession::BeginProjectSounds`): the same preflight, the same point of no return,
the same late-failure reporting, with `BANK_IMPORT_ALL`'s semantics but no confirmation
(the Project session already holds the unsaved-changes question) and an empty Bank
allowed. Neither touches the open Bank, its revision or the Bank messages; the Project
session pumps the Bank owner itself and reads the outcome. A Project Load takes sample
markers from the Project's own edits instead of sidecars. See
[Project persistence](project-persistence.md) for the whole transaction.

**V1 decision, 2026-09-18:** retain explicit immutable named-file editing. The
Pools own editable working Presets and Voices, and Save as Bank and Save copy
publish reviewable destinations. An unsaved Bank copy would introduce another
mutable owner, dirty state and discard/recovery lifecycle without an established
workflow requirement. Revisit it when repeated editing demonstrates that cost is
justified. (The Project's unsaved-changes state is separate: the Daisy compares
digests of the Pools and the sequence with those taken at the last Project save or
load.)

## Clear all sounds

Stage 8a (roadmap decision 23). **Preset → Banks → Shift → Clear all...** empties the
whole sound set: every Preset slot and every Voice slot, with every Track unbound (they
fall silent). The wire op is `PROJECT_CLEAR_SOUNDS` of `MSG_PROJECT_OP`
([protocol 26](inter-mcu-protocol.md)); it belongs to the Project family because the
Daisy's unsaved-changes digests and the `PROJECT_UNSAVED` / `PROJECT_DISCARD_CHANGES`
rule live there, and the clear reuses them instead of keeping a second copy.

- **Foreground only.** `ProjectSession::ClearSounds` stops every Track through the
  Project boundary (`StopProjectVoices`), then `SfzLoader::ClearAllSounds` unbinds the
  Tracks, removes every Preset, removes every Voice and republishes the (empty) voice
  maps. The audio callback sees only the prepared snapshots published afterwards. A stop
  that is not acknowledged returns `PROJECT_AUDIO_BUSY` with nothing changed.
- **Samples stay loaded.** Only the Voice ownership is released, so samples no Voice
  uses become unloadable. Unload stays an explicit command.
- **Refusals.** `PROJECT_BUSY` while a Bank, Project, sample-file, recording or card job
  runs. `PROJECT_UNSAVED` when the sounds digest differs from the last Save, Load or New
  (`PROJECT_DIRTY_SOUNDS`) and the request does not carry `PROJECT_DISCARD_CHANGES`, so a
  stale UI cannot lose work. Unsaved sequence changes alone do not refuse it; the Track
  bindings are cleared as part of the sequence's state.
- **Dirty bit.** The sounds then differ from the last save, so the Project reads as having
  unsaved sound changes (and, with the Tracks unbound, sequence changes). A second clear
  of the empty set therefore asks again; it is a no-op.
- **Dialog.** The page reads the Project status (the unsaved state) and page 0 of each
  Pool (which carries the whole Pool's count) and names what is lost, for example
  "Clear 12 Voices and 9 Presets? Tracks 1-4 go silent." When the sounds are unsaved it
  offers **Save as Bank... / Clear / Cancel**: Save as Bank asks for a name, writes the
  whole set through the ordinary Save as Bank, and clears only after the file is written
  (the clear then carries `PROJECT_DISCARD_CHANGES`, because Save as Bank does not make
  the Project's digests clean); Clear discards. Otherwise **Clear / Cancel**, and Clear
  carries no flag, so a stale view is refused and the dialog asks again. Afterwards the
  cursor's Preset and Voice are dropped and the Pool views re-read.
- **Tests.** Daisy session test `ClearSoundsEmptiesBothPoolsUnbindsTracksAndKeepsSamples`;
  wire and dialog-rule tests in `project_protocol_test.cpp`; widget tests in
  `bank_grid_page_test.cpp`; HIL `tests/hil/test_clear_sounds.py`, whose
  `reset_sounds()` fixture helper now uses this op. Panel checks: HV-050 (050m).

## ROM waveform references (Stage 8b)

A Voice zone may name a ROM waveform (`rom:/saw/o4`, see
[Voice model](voice-model.md#rom-waveforms-and-the-init-sounds-stage-8b-2026-10-10)).
Bank 4.0 stores the path verbatim in the Voice's WXV document like any card path; the
format did not change. Save as Bank, Export selected and Save copy keep it. **Save copy
with samples** skips `rom:` zones: nothing is copied for them and the path is not
rewritten. Open and every import mode (Add, Replace, Replace complete set) resolve a
`rom:` path from the flash tables, so a Bank made of ROM waveforms loads with no sample
file on the card, and the import preflight counts no card bytes for it. A spelling that
names no table is a missing sample, never a card lookup.

## MIDI Program Change: resident Preset slots (2026-10-07)

DIN and USB share the MIDI parser/forwarder. Since Stage 6a of the Voice/Preset
roadmap raw program 0–127 selects **Preset** Pool slot 1–128 on screen, for every
Track whose MIDI input matches the message channel (including Omni) and whose
Program Change setting is enabled. Track setup → **Program: On/Off** changes
that setting for the selected Track. New Tracks enable it; saved Projects retain
their explicit value. MIDI Input Off never matches. No Bank needs to be open.

`BankSession::ProgramChange` applies the change synchronously in the main loop,
with no card access and no Bank job. If the slot is empty it reports
`BANK_EMPTY_SLOT` and every Track keeps its sound. Otherwise only the Tracks not
already on that Preset are stopped through the Bank stop fence, bound to the slot's
Preset with `SfzLoader::AssignPreset` and republished; a refused stop reports
`BANK_AUDIO_BUSY` and changes nothing, and a Preset that no longer flattens into 128
keys is refused (`BANK_DEPENDENCY`). The replaced Presets stay in the pool, so no
sample is freed or loaded and Tracks sharing a slot share its Preset and the Voice
edits. An invalid or unmatched event, or one arriving while a Bank, Project, Voice,
Pattern or card operation is busy, is ignored with no queue or retry.

Outcomes use retained Bank status with the `BANK_PROGRAM_RECALL` operation and a
fresh foreground request ID per event, so a repeated program is a new event that
changes nothing when the Tracks already play that slot. Host tests cover matching,
Omni and opt-out Tracks, shared editing after selection, empty slots, a refused
stop, busy and invalid events and all sixteen Tracks. HIL coverage needs a
Preset-slot console readback and is in the roadmap backlog (HV-050 step d).

## Retired features

- **Bank Manager page, Store copy, Clear copy, Slot tools (2026-10-09, Stage 6c).**
  They addressed Voice slots of a Bank. Store copy wrote a Track's sound into a
  slot, Clear copy emptied a slot, Slot tools copied or moved a slot into a new Bank.
  A Bank no longer has Voice slots, and Save as Bank covers writing the Project's
  Presets. `BANK_RETIRED_STORE_COPY` (4), `BANK_RETIRED_CLEAR_COPY` (5),
  `BANK_RETIRED_COPY_SLOT` (9) and `BANK_RETIRED_MOVE_SLOT` (10) stay reserved in
  `BankOpCode`; `MSG_BANK_OP` rejects them and `MSG_BANK_SLOT_OP` (0x85) is dropped.
  The page's remaining tools moved to the Banks grid: Open, New and Save copy.
- **MIDI Bank Select (2026-10-07).** The Project-wide map from MIDI Bank numbers
  (CC0/CC32) to Bank files, its **MIDI banks** tab and
  `MSG_BANK_MAP_OP`/`MSG_BANK_MAP_STATUS` were removed when Program Change moved to
  resident Pool slots: loading a Bank file from a MIDI message would stall
  performance for card time. CC0 and CC32 are ignored. Message IDs 0x97/0x98 stay
  reserved for a future resident-bank address.
- **Project Bank reference (2026-10-09).** Project 3.2 recorded the open Bank's path
  and restored its index on Load; Project 4.0 carries its own `sounds.wxb` instead.
- **Track recall and Preload (2026-10-07).** Recall (decode one slot into the
  selected Track) and Preload (pin every Bank dependency) were removed once Bank
  import covered loading sounds. `BANK_RETIRED_RECALL` (6) and `BANK_RETIRED_PRELOAD`
  (7) stay reserved. To put a Bank Preset on a Track, import it from the Banks grid
  and assign it from the Presets page.

## Validation and remaining work

Codec tests cover sparse and full-capacity Banks, Voices stored once at their slot
numbers (a whole set holding Voices no Preset names, a subset holding only the named
ones, a Voices-only Bank), Preset fields and Voice slot numbers, the Bridge flag never
stored, slot and chunk boundaries, unknown chunks, malformed files, refusal of every
version below 4.0 (including 3.0 and 3.1) and of a later major, duplicate entries,
dangling Voice references, terminal write errors, bounded serialized Voice copies and
empty-Bank index replacement. SD-adapter tests cover create, compose, `ComposeAt` (the
closed file left at the caller's path, nothing else created, cleanup on failure and
cancel), `SourceOverride`, index and record reads, source preservation,
free-space/query failure, exclusive publication, short writes, close/rename failures,
cancellation, malformed input and the 2.0 refusal using the byte-backed FatFs mock,
plus Save copy with and without WAVs.

Session tests cover Add (own numbers, moves, chosen slot, atomic visibility, no
Voice reuse), Replace (identity kept, Tracks keep slot numbers, stop fence, refused
stop), Replace complete set (both pools replaced, Tracks keep their numbers, late
failures reported as partial, refusals for missing confirmation, an empty Bank and a
refused stop, and all 128 Presets with full zone maps), preflight refusal changing
nothing for a sample shortfall, too few Voice slots and too few Preset slots with the
size report, sidecar metadata authority for cold and already resident samples,
stale/busy requests, the Bank 4.0 round trip (the whole set including a Voice no
Preset names), Export selected contents read back from the written file, a Voices-only
Bank, Add and Replace leaving unnamed Voices behind with the count reported,
`BANK_IMPORT_ALL_VOICES` (with and without Presets, and its size report), Replace
complete set bringing every Voice, and Bank 3.0 refused with the open Bank kept. MIDI cases cover matched/Omni/Off routing, opt-out, all 16 targets, busy
rejection, repeat events and shared bindings. Wire/dispatch tests reject malformed
messages and the retired operation values; real-LVGL tests cover the Banks grid
(names and types, confirmation naming Tracks, size reports, Save copy, Save as Bank
message, stale slots, the Voices: Named / All toggle and its flags, the skipped-Voice
report) and the Presets page's Import, Save as Bank and Export selected (marking,
selection sent, left-out count).

`tests/hil/test_bank_files.py` exercises the Banks grid through the real
UI/UART/SD path: New, Save as Bank (the whole set), Add selected (including the
moved-Preset message), Replace selected naming a Track, Save copy, duplicate
destinations and missing sources, Replace complete set with Tracks keeping their Preset
slot numbers, and Export selected and Whole set from the Presets page. It retains per-operation `BANKSTATS` and UI wall times in JUnit and is
unrun on hardware (HV-016, HV-050 step h). See
[the bench command](../testing_guide.md#bank-files-and-import).

`BANKSTATS` is debug-only foreground telemetry. Each accepted job resets its
request/op, pump count, maximum pump wall time and summed pump wall time in
microseconds. It retains `max_step`, the step responsible for `max_us`. Free-space
admission, each directory creation and destination lookup yield separately, so the
first-save FAT scan can be distinguished from file creation and writes. An
individual FatFs call can still block; this is attribution, not a latency bound. It
reads the raw TIM2 counter with wrap-safe subtraction around each pump; interrupt
preemption and blocking SD time are included. Summed work saturates at UINT32_MAX.
UI/poll/confirmation time is separate. These are not callback DWT, CPU utilization,
analog continuity or MIDI wire-jitter results. Timing instrumentation compiles out
when the debug harness is disabled.

The [physical gates](../hardware-validation.md#hv-016--bank-sd-transactions) remain
open, including Project restoration/reboot and failure cases in HV-016j, the Bank 4.0
save, export and import checks in HV-050 (050h) and the Project sounds checks in
HV-050 (050k). A cold-PCM import cannot be
staged on the bench until the Pool can delete sounds, because imported Voices own
their samples; host tests cover it.

## Related

- [Track, Voice and Bank ownership](track-and-patch-model.md)
- [Project persistence](project-persistence.md)
- [Voice model](voice-model.md)
- [Voice/Preset roadmap](../voice-preset-roadmap.md)
