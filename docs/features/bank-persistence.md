# Bank persistence

Bank files, the Banks import page, Bank Manager file and slot tools and their
foreground session owner are implemented for Phase 2.5. The codec, SD
transactions, staged import and UI are host-tested and both firmware images
compile. Physical SD/audio acceptance is still open in HV-016. A sparse
two-board HIL regression passed on 2026-09-18, before the import rework. MIDI
Program Change selects resident Preset slots (Voice/Preset Stage 6a); MIDI Bank Select,
selected-Track recall and Bank Preload are retired (2026-10-07). Electrical
MIDI and full-load timing remain hardware gates.

**Target change (decided 2026-10-06):** the 128-slot Voice Pool is the only
live sound set and a Bank is a saved collection of it. [Bank import](#voice-pool-import-2026-10-07),
[Save as Bank](#save-as-bank-and-export-selected-2026-10-07) and
[resident Program Change](#midi-program-change-resident-pool-slots-2026-10-07)
are implemented; [selected-Track recall and Preload are retired](#retired-track-recall-and-preload-2026-10-07). See
[architecture §5.3](../architecture.md#numbered-pool-slots-bank-load-and-program-change-decided-2026-10-06).

## Contents

- [Model and format](#model-and-format)
- [Foreground transactions](#foreground-transactions)
- [SD transaction adapter](#sd-transaction-adapter)
- [Bank Manager](#bank-manager)
- [Project restoration and editing policy](#project-restoration-and-editing-policy)
- [Slot copy and move](#slot-copy-and-move)
- [MIDI Program Change: resident Pool slots](#midi-program-change-resident-pool-slots-2026-10-07)
- [Validation and remaining work](#validation-and-remaining-work)
- [MIDI Bank Select (retired)](#midi-bank-select-retired-2026-10-07)
- [Voice Pool import (2026-10-07)](#voice-pool-import-2026-10-07)
- [Retired: Track recall and Preload](#retired-track-recall-and-preload-2026-10-07)
- [Related](#related)

## Model and format

A Bank owns 128 stable numbered slots. A slot is empty or contains one embedded
WXV Voice, including both oscillator maps, envelopes, LFO settings and
modulation records. Voices reference samples by card path. An imported
sound is a working copy in the Voice Pool; editing it does not change the
Bank.

[bank_file.hpp](../../firmware/shared/wxcf/bank_file.hpp) defines WXCF file
type 7, version **2.0**. HEAD holds the Bank name. Each populated slot has a
versioned chunk containing name/tags metadata followed by the complete WXV
stream. The codec reuses the WXV writer and reader rather than defining
another Voice encoding.

| WXCF file type | Version written | Readers accept |
|---|---|---|
| 7 (Bank) | 2.0 | 2.0 and later 2.x; embedded WXV 2.0 and later 2.x |

**Stored-format reset (Stage 3 of the Voice/Preset roadmap).** A Bank below
2.0, or one whose embedded Voice is below WXV 2.0, is refused: the index scan
reports Invalid, the Daisy answers `BANK_BAD_FILE` and the Bank pages say the
Bank is invalid or from an older WaveX version and must be recreated. There is
no read compatibility; recreate Banks from current firmware.

The resident index contains names, tags, offsets and lengths and occupies
4,632 bytes. Empty slots remain empty; slot numbers never compact on save.
A full Bank of 128 Voices with 32 zones on each of two oscillators and
the current 16-byte LFO records encoded to 2,602,028 bytes (measured before
Stage 1 of the Voice/Preset roadmap removed the second oscillator; the
single-oscillator figure is smaller and not yet re-measured). Files are capped
at 4 MiB and each embedded Voice at 64 KiB. WXV readers retain backward
compatibility: the 16-byte LFO record is the only layout.

## Foreground transactions

IndexDecoder scans at most 128 bytes per Advance call and rejects duplicate
slots, invalid framing, truncated payloads, metadata errors and unsupported
or older versions. Unknown chunks are skipped in bounded slices. Only publish
the private index after Done.

Index loading validates framing and embedded WXV headers, not every
Voice body. ReadSlot validates the selected WXV through a bounded stream
that ends at that slot's boundary; it cannot read into another Voice.
Names and tags must match the index metadata. Decode into private scratch
and validate sample admission before changing a Track.

Encoder writes one complete Voice per Append and reports success only
after Finish. Unlike the cooperative index scan, Append is not a per-record
yielding operation. BeginCopy/CopyNext preserve the serialized WXV bytes of
unchanged slots, including embedded extensions, in at most 128-byte slices.
Incomplete copies cannot finish successfully. The SD adapter owns temporary
files, checked close/rename, serialized slot copies and failure cleanup. All of this runs in the foreground; no Bank I/O
belongs in the callback.

## SD transaction adapter

[`BankFileJob`](../../firmware/daisy/src/storage/bank_file_job.hpp) supports
creating an empty named `.wxb`, copying an existing Bank to a new name with
an optional stored/cleared or copied/moved slot, scanning its index, and decoding a selected
Voice into private scratch. Slot numbers remain stable. It holds one
index and two FatFs handles; it never allocates 128 Voice documents.

The caller owns card-job serialization and keeps the source file and borrowed,
validated WXV document immutable until completion. Put the job in AXI SRAM
because its FatFs sector windows must be DMA accessible. Read/write adapters
transfer less than a sector; unchanged slot copies and index scans advance in
128-byte slices. New Voice encoding and selected-slot decoding process
one bounded WXV document per foreground pump, so their worst-case service
latency still needs physical measurement before this integration is accepted
for performance use. Sparse UI timings are recorded in HV-016; they do not
bound a full Bank or the largest Voice.

Saves calculate the resulting sparse-file size and call the existing free-space
admission helper before creating directories or files. They use a unique
exclusive temporary file, check both file closes, then publish under the new
name. Existing destinations and unowned temporaries are preserved. Cancellation
and failure remove only the temporary owned by that job. FatFs requires files
to be closed before [rename](https://elm-chan.org/fsw/ff/doc/rename.html), and
[read-only seeks](https://elm-chan.org/fsw/ff/doc/lseek.html) can clip at EOF;
the adapter verifies the actual position before reading a slot.

Index/read success alone never changes the Pool or replaces a live Bank.
The foreground session publishes completed operations and serializes this job
with Project, Voice, Pattern and card operations.

### Save copy with samples

Bank Manager → Shift → Save copy now asks for confirmation and offers
**WAVs: Off/On**, reset to Off on each entry. On sends `BANK_WITH_SAMPLES` on
`BANK_SAVE_COPY`. A separate new Bank name is required; the active Bank and
Tracks stay unchanged until the new file is published and its index reloads.

The foreground adapter scans every occupied WXV document and stats every Zone
source before creating the destination folder. It reserves space for the new
Bank and all WAV copies. It then copies each Zone's WAV in 4 KiB main-loop
chunks to `banks/<name>/samples/<slot>-<zone>.wav`, rewrites that Zone's path
in a private document and appends it to the new Bank. A WAV used by several
Zones currently gets one copy per Zone; a full Bank needs capacity and timing
measurement before physical acceptance. A failed copy deletes its partial WAV
and temporary Bank file; completed WAVs from an earlier stage of that attempt
may remain for a retry. No Track, Pool record or source Bank is edited. The
serialized WXV is decoded and re-encoded for this option, so unknown future
WXV chunks are not retained in the portable copy. Plain Save copy still
streams the original bytes and preserves those chunks. Host SD tests cover
successful path rewrite, missing sources, preflight space refusal and partial
copy cleanup; physical card and loaded-audio acceptance remains HV-038.

## Bank Manager

The [Banks](../ui-architecture.md#banks-ui-v3-2026-10-07) import grid opens first;
its Shift → Slot tools opens this Manager, which keeps the file and slot tools
that predate the grid. Previous/Next or encoder rotation selects one of 128
stable slots. Store copy snapshots the globally selected Track's sound.
Shift exposes Open, New, Save copy, Clear copy and Slot tools. Open presents
saved `.wxb` files in `/wavex/banks`, with page controls
and an Open name fallback using the Manager name field. Selection obtains fresh
Bank status before opening; disconnect or expired readback cancels the choice.
The Bank listing excludes same-named portable sample folders and the parent row,
so all 500 Bank file slots remain available. Re-entry restores its selected
index; Back returns to the Manager.
Enter a new destination name to create/store/clear/save a copy. Sounds are
loaded from the Banks page; the Manager no longer changes the Pool or a Track.

[`BankSession`](../../firmware/daisy/src/storage/bank_session.hpp) owns one active
index and saved Bank name. This first version uses immutable named files:
Store copy snapshots the selected Track into a slot of a new Bank, Clear copy
empties that slot in a new Bank, and Save copy duplicates the active file.
Successful writes select the new Bank only after an index reload.
There is no unsaved Bank working copy. Editing an imported sound never updates
the Bank; explicitly Store copy or Save as Bank to keep those edits. Embedded
Voice labels may contain punctuation such as an imported `.sfz` name; the
stricter safe-name rule applies to Bank filenames.

Store copy and Clear copy require UI confirmation. Cancellation before
submission changes nothing. Changing Track or Bank revision cancels the draft;
stale/disconnected status disables submission. Requests carry an identity and
expected Bank revision, and reconnect never replays a mutation. There is no UI
cancellation after a card operation starts.

Resident sequencing and MIDI clock continue while the foreground job runs.
Sample audition closes and competing edits/new note requests are held off;
note-off and clock/transport handling remain available. Worst-case foreground
service latency and audible continuity require the physical checks below.

## Project restoration and editing policy

Project Save copy captures the current Bank's file identity as
`0:/wavex/banks/<name>.wxb`, using the same bounded filename rules as Bank
operations. The filename is authoritative even when an externally renamed file
has a different embedded label. Unsupported paths fail Project Load as a missing
dependency rather than installing a Bank that later operations cannot address.
No new file format or wire message is required: Projects already carry this path.

Load stages and validates the index privately. Only after every Track/sample
dependency succeeds does the Project commit install the Bank with the Pool,
Tracks and mixer. A missing/corrupt Bank, failed close or later Track failure
preserves the previous selection and revision. Successful New or Load with an
empty Bank path clears the selection. Every successful replacement advances the Bank revision and
publishes readback, invalidating stale Bank confirmations.

Restoration admits the Project's complete Voice table dependencies,
including unassigned sounds. It does not import Bank slots or load Bank-only
WAVs; missing Bank-only samples therefore do not prevent Project Load. User
pins remain session-owned and are not reconstructed from the Bank reference. Reboot still requires explicit
Project Load; there is no automatic startup Project recall.

**V1 decision, 2026-09-18:** retain explicit immutable named-copy editing.
The Voice Pool owns editable working sounds, and Store/Clear/Copy/Move publish
reviewable destinations. An unsaved Bank copy would introduce another mutable
owner, dirty state and discard/recovery lifecycle without an established workflow
requirement. Revisit it when repeated editing demonstrates that cost is justified;
it is not a prerequisite for the next roadmap item.

## Slot copy and move

Shift → Slot tools marks the selected occupied slot as the source. Previous/Next
or the encoder then selects a destination without changing that source. Source
marks another occupied slot; Back returns to the normal Bank actions. Enter a
new Bank name, then Copy here or Move here. Both ask for confirmation, identify
source/destination slots and warn when the destination will be replaced. Move
also states that its source slot will be empty in the new Bank. Identical slots
are disabled. A Bank revision change or link disconnect invalidates the marked
source and any confirmation.

Copy retains the source slot; Move clears it, only in the new named Bank. Both
preserve the original file. The foreground writer maps each output slot to its
source metadata, calculates the resulting size, checks free space and streams
the embedded WXV bytes in 128-byte slices. Unknown embedded extensions survive;
no Voice decoding, sample admission, Track mutation or audio fence occurs.
Only successful publication and index reload select the new Bank. Busy/stale
requests, empty sources and identical slots are rejected. At the protocol layer,
Move always requires confirmation; Copy requires it for an occupied destination.

Bank import selects asset-sidecar metadata independently of its private Pool
destination. Newly admitted dependencies restore saved channel, gain
and region/loop edits. Already resident metadata stays authoritative. Project
recall separately selects captured Project edits and ignores external sidecars;
failed staging publishes neither PCM nor metadata.

## MIDI Program Change: resident Pool slots (2026-10-07)

DIN and USB share the MIDI parser/forwarder. Since Stage 6a of the
Voice/Preset roadmap raw program 0–127 selects **Preset** Pool slot 1–128 on
screen (it selected Voice Pool slots before), for every Track whose MIDI input matches
the message channel (including Omni) and whose Program Change setting is
enabled. Project → Shift → **Program: On/Off** changes that setting for the
selected Track. New Tracks enable it; saved Projects retain their explicit
value. MIDI Input Off never matches. No Bank needs to be open.

`BankSession::ProgramChange` applies the change synchronously in the main loop,
with no card access and no Bank job. If the slot is empty it reports
`BANK_EMPTY_SLOT` and every Track keeps its sound. Otherwise only the Tracks not
already on that Preset are stopped through the Bank stop fence, bound to the
slot's Preset with `SfzLoader::AssignPreset` and republished; a refused stop
reports `BANK_AUDIO_BUSY` and changes nothing, and a Preset that no longer
flattens into 128 keys is refused (`BANK_DEPENDENCY`). The replaced Presets stay
in the pool, so no sample is freed or loaded and Tracks sharing a slot share its
Preset and the Voice edits. An invalid or unmatched event, or one arriving while a Bank,
Project, Voice, Pattern or card operation is busy, is ignored with no
queue or retry.

Outcomes use retained Bank status with the `BANK_PROGRAM_RECALL` operation and
a fresh foreground request ID per event, so a repeated program is a new event
that changes nothing when the Tracks already play that slot. The earlier Bank
Manager page shows the last observed MIDI outcome. Host tests cover matching,
Omni and opt-out Tracks, shared editing after selection, empty slots, a refused
stop, busy and invalid events and all sixteen Tracks. HIL coverage needs a
Preset-slot console readback and is in the roadmap backlog (HV-050 step d).

## Validation and remaining work

Eight codec tests cover sparse and full-capacity Banks, both oscillator maps,
modulator persistence, slot boundaries, unknown chunks, malformed files,
duplicate slots, terminal write errors, bounded serialized copies and empty-Bank
index replacement. SD-adapter tests cover sparse store/copy/clear and
selected-slot reads, source preservation, free-space/query failure, exclusive
publication, short writes, close/rename failures, cancellation, malformed input
and failed reads using the byte-backed FatFs mock. Transfer cases cover both
directions, occupied destinations, empty/identical sources, serialized future
extensions, failure cleanup and source preservation.
Host tests establish no SD durability, import latency or MIDI behavior.
The two-board Bank HIL case and its timing readback are described below.

Session tests cover private staging of imported sounds, preserved routing and
shared sample ownership, newly admitted PCM rollback, missing dependencies,
sidecar metadata authority for cold and already resident samples, full media,
stale/busy requests and explicit replacement confirmation; Replace complete set
traverses all 128 slots with both full oscillator maps. MIDI cases cover
matched/Omni/Off routing, opt-out, all 16 targets, busy rejection, repeat
events, shared sound bindings and an unacknowledged target stop. Wire/dispatch
tests reject malformed messages and the retired operation values;
real-LVGL tests cover confirmation, Track changes, stale/offline status, stable
slot selection, no mutation replay and idle rendering.

`tests/hil/test_bank_files.py` exercises the Banks page and Manager through the
real UI/UART/SD path: sparse Store/Save/Clear copies, Open, preserved Track
routing/mix, Add selected as an additive import that keeps the edited working
sound, both Tracks and a held voice, deduplicated PCM on a repeat import,
duplicate destinations and missing sources. Slot tools copies slot 128 to
empty slot 2 and moves it over occupied slot 1; cancel, preserved
originals/Tracks/Pool, source clearing and an import of the moved sound are
checked with another Track holding a note. The import steps replaced Recall
and Preload on 2026-10-07 and are unrun on hardware (HV-016). A cold-PCM
import cannot be staged on the bench until the Pool can delete sounds, because
imported sounds own their samples; host tests cover it. This injection does not
validate DIN/USB electrical behavior. It retains per-operation `BANKSTATS` and
UI wall times in JUnit.
See [the bench command](../testing_guide.md#bank-files-and-import).

`BANKSTATS` is debug-only foreground telemetry. Each accepted job resets its
request/op, pump count, maximum pump wall time and summed pump wall time in
microseconds. It retains `max_step`, the step responsible for `max_us`. Free-space
admission, each directory creation and destination lookup yield separately,
so the first-save FAT scan can be distinguished from file creation and writes.
An individual FatFs call can still block; this is attribution, not a latency bound.
It reads the raw TIM2 counter with wrap-safe subtraction around
each pump; interrupt preemption and blocking SD time are included. Summed work
saturates at UINT32_MAX. UI/poll/confirmation time is separate. These are not
callback DWT, CPU utilization, analog continuity or MIDI wire-jitter results.
Timing instrumentation compiles out when the debug harness is disabled.

The [physical gate](../hardware-validation.md#hv-016--bank-sd-transactions)
remains open, including Project restoration/reboot and failure cases in HV-016j.
Project Bank selection and the v1 named-copy decision are implemented as above;
see the [roadmap](../roadmap.md) for the next software work.

## MIDI Bank Select (retired 2026-10-07)

The Project-wide map from MIDI Bank numbers (CC0/CC32) to Bank files, its
**MIDI banks** tab and `MSG_BANK_MAP_OP`/`MSG_BANK_MAP_STATUS` were removed when
Program Change moved to resident Pool slots (architecture §5.3): loading a Bank
file from a MIDI message would stall performance for card time. CC0 and CC32
are now ignored. Project files no longer write map chunks (0x400–0x47F) and
readers skip them in older files. The message IDs 0x97/0x98 and the chunk range
stay reserved for a future resident-bank address.

## Related

- [Track, Voice and Bank ownership](track-and-patch-model.md)
- [Project persistence](project-persistence.md)
- [Voice model](voice-model.md)

## Voice Pool import (2026-10-07)

**As-built backend, transport and Banks page** ([UI](../ui-architecture.md#banks-ui-v3-2026-10-07)).
`BankSession::RequestImport` copies selected occupied slots of the open Bank
into the Project's Voice Pool, as decided in
[architecture §5.3](../architecture.md#numbered-pool-slots-bank-load-and-program-change-decided-2026-10-06).
The request is `BankImportMessage` (`MSG_BANK_IMPORT`, protocol 14): a request
id, the Bank revision the selection was made against, the operation, flags and
a 128-bit selection of Bank slots, sent by the Banks page. The Daisy dispatches it to the Bank owner;
the ESP32 sends it with `inter_mcu_send_bank_import()`. A completed Add or
Replace invalidates the ESP32's cached Pool view.

| Operation | Destination | Tracks | Live PCM |
|---|---|---|---|
| `BANK_IMPORT_ADD` | Each sound's own slot number when free, otherwise the first free slot. Own numbers are reserved before any sound moves, so a moved sound never takes a later selection's number. Protocol 15: with `destination` set and one Bank slot selected, that chosen empty Pool slot (`BANK_STALE` if it has filled) | Unchanged; no voice stop | Never retired |
| `BANK_IMPORT_REPLACE` | The same slot numbers; requires `BANK_CONFIRM_REPLACE` | Every Track that used a replaced sound now references the imported sound in that slot; only those Tracks are stopped | Retired at commit when no other sound, pin or voice holds it |

`BANK_IMPORT_ALL` (**Replace complete set**, also confirmed) makes the Pool the
whole Bank: every occupied Bank slot at its own number and every other Pool
slot empty. It sends an empty selection; an empty Bank is refused.

Refusals happen before any card work: a stale revision, no open Bank, an empty
selected slot, missing confirmation, a chosen destination slot that is no longer
empty (`BANK_STALE`), or too few free Pool slots
(`BANK_POOL_FULL`); they produce a status only. The destinations are planned up
front. After an accepted import completes, its `MSG_BANK_STATUS` is followed by
one `MSG_BANK_IMPORT_RESULT` giving each Bank slot's destination and the number
of sounds that moved; a failed import reports no destinations.

The job allocates the usual private candidate (a complete Pool copy) from the
sample allocator. A preflight pass then reads each selected Voice and one
WAV header per main-loop pump, counting every file not already resident once
across the whole selection, keyed by path like the Pool. It compares those
bytes and distinct files with the free sample memory (after the shared load
reserve) and free Sample Pool records. A missing or unsupported file refuses
with `BANK_DEPENDENCY`; a shortfall refuses with `BANK_NO_MEMORY` before any
PCM is staged. Otherwise the job reads and stages one selected Voice at a
time into its planned candidate slot without binding a Track. Missing or unsupported
dependencies, card errors and memory refusals discard all newly staged PCM and
leave the live Pool, Tracks and samples unchanged. Only after every selected
sound has been admitted does the commit stop the retargeted Tracks (Replace
only), publish the candidate Voice table and the retargeted bindings, and
copy the staged Sample Pool metadata. The callback performs no Bank I/O. The
result message carries the preflight's needed and available bytes and new and
free sample records, so a refusal names the shortfall. The preflight is an
estimate: allocator granularity can still refuse during staging, which remains
the authority. Replace keeps the old and new samples of the replaced slots
resident until commit, and the preflight does not credit the outgoing
samples. Each selected document is read twice, once per pass. Host tests cover placement, atomic visibility, rollback, confirmation,
a refused stop, Track retargeting with shared samples, a full Pool, exact
preflight byte/sample counts with a shared and a resident file, and a
shortfall refused before any audio is staged.

### Replace complete set

Old and new sets cannot both be resident, so this path is not all-or-nothing:

1. **Preflight, no change.** The probe pass counts the incoming set's new
   files and records resident files it uses. Available memory and records
   are credited with what releasing the outgoing set would free, excluding
   samples the incoming set uses, pins, render leases and retired voices. A
   shortfall or a missing file refuses before anything changes.
2. **Release.** Every Track is stopped through the Bank stop fence; a refused
   stop changes nothing (`BANK_AUDIO_BUSY`). The Pool slot each Track used is
   recorded, every working Voice is removed, every Track is unassigned
   and samples nothing else retains are freed. Samples the incoming set uses
   stay resident.
3. **Load sound by sound.** Each occupied slot is read and staged as its own
   additive transaction into the emptied Pool. A failure discards only that
   sound's newly staged PCM. Tracks that used a slot reference its new sound
   as soon as it lands; they are silent until then.
4. **Finish.** Kept samples no loaded sound adopted are freed. The outcome
   is `BANK_OK`, or `BANK_PARTIAL` when some slots failed; the result lists
   the slots that landed. There is no rollback to the released set, and
   unsaved edits to the outgoing sounds are lost, as confirmed by the user.

Host tests cover replacement with Tracks keeping their numbers, shared
samples kept resident and old-only samples freed, a late failure reported as
partial with the other sounds kept, and refusals for missing confirmation,
an empty Bank and a refused stop.

## Save as Bank and Export selected (2026-10-07)

**As-built; the Banks page's Save as Bank sends it, and the Sounds page's
Export selected sends a Pool selection.**
`MSG_BANK_EXPORT` (protocol 14, `BankExportMessage`) names a new Bank and
selects Voice Pool slots; an empty selection means every occupied slot
(Save as Bank). Each selected sound is written to the same slot number of the
new Bank, so exporting and later replacing the complete set restores the same
numbers. A selected empty slot, an invalid name or a stale revision is refused
before any card work; an existing file is never replaced (`BANK_EXISTS`).

`BankSession::RequestExport` composes the file through
`BankFileJob::Compose`: free space is admitted for the 4 MiB Bank cap before
the temporary file is created, since each document's size is known only once
it is snapshotted. Each selected sound is then snapshotted by identity
(`SfzLoader::BeginBankSnapshotId`, with the usual card dependency checks) and
appended in ascending slot order, checked against the cap. A dependency or
card failure discards the temporary file. On success the file is published
through the same checked close and rename as Save copy, and its index opens
as the current Bank. Host tests cover Save as Bank, Export selected, refusals
and an export/Replace-complete-set round trip that restores names, edited
filter settings and Track slots.

## Retired: Track recall and Preload (2026-10-07)

Bank Manager **Recall** (decode one slot into the selected Track) and
**Preload** (pin every Bank dependency without changing a sound) were removed
once Bank import covered loading sounds (architecture §5.3).
`BANK_RETIRED_RECALL` (6)
and `BANK_RETIRED_PRELOAD` (7) stay reserved in `BankOpCode`; `MSG_BANK_OP`
rejects them. To put a Bank sound on a Track, import it from the Banks page and
assign its Pool slot.
