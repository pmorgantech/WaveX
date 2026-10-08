# Bank persistence

Bank Manager, its foreground session owner and selected-Track recall are
implemented for Phase 2.5. The codec, SD transactions, staged recall and UI are
host-tested and both firmware images compile. Physical SD/audio acceptance is
still open in HV-016. A sparse two-board HIL regression passed on 2026-09-18;
explicit Bank sample preload and channel-routed MIDI Program Change recall are
implemented. Electrical MIDI and full-load timing remain hardware gates.

**Target change (decided 2026-10-06):** the Instrument Pool becomes 128
numbered slots matching a Bank. Load Bank fills the whole Pool after a memory
preflight, Program Change selects a resident Pool slot, and Bank Select,
selected-Track recall and Preload are retired. See
[architecture §5.3](../architecture.md#numbered-pool-slots-bank-load-and-program-change-decided-2026-10-06).
The sections below describe as-built behavior until those migration steps land.

## Contents

- [Model and format](#model-and-format)
- [Foreground transactions](#foreground-transactions)
- [SD transaction adapter](#sd-transaction-adapter)
- [Bank Manager and Track recall](#bank-manager-and-track-recall)
- [Project restoration and editing policy](#project-restoration-and-editing-policy)
- [Slot copy and move](#slot-copy-and-move)
- [Sample preload](#sample-preload)
- [MIDI Program Change recall](#midi-program-change-recall)
- [Validation and remaining work](#validation-and-remaining-work)
- [Project-wide MIDI Bank Select](#project-wide-midi-bank-select)
- [Instrument Pool import (2026-10-07)](#instrument-pool-import-2026-10-07)
- [Related](#related)

## Model and format

A Bank owns 128 stable numbered slots. A slot is empty or contains one embedded
WXI Instrument, including both oscillator maps, envelopes, LFO settings and
modulation records. Instruments reference samples by card path. A Track owns
its own editable copy after recall; editing it does not change the Bank.

[bank_file.hpp](../../firmware/shared/wxcf/bank_file.hpp) defines WXCF file
type 7, version 1.0. HEAD holds the Bank name. Each populated slot has a
versioned chunk containing name/tags metadata followed by the complete WXI
stream. The codec reuses the WXI writer and reader rather than defining
another Instrument encoding.

The resident index contains names, tags, offsets and lengths and occupies
4,632 bytes. Empty slots remain empty; slot numbers never compact on save.
A full Bank of 128 Instruments with 32 zones on each of two oscillators and
the current 16-byte LFO records encodes to 2,602,028 bytes. Files are capped
at 4 MiB and each embedded Instrument at 64 KiB. WXI readers retain backward
compatibility with legacy 15-byte LFO records by defaulting the appended
pitch-follow field to zero.

## Foreground transactions

IndexDecoder scans at most 128 bytes per Advance call and rejects duplicate
slots, invalid framing, truncated payloads, metadata errors and unsupported
major versions. Unknown chunks are skipped in bounded slices. Only publish
the private index after Done.

Index loading validates framing and embedded WXI headers, not every
Instrument body. ReadSlot validates the selected WXI through a bounded stream
that ends at that slot's boundary; it cannot read into another Instrument.
Names and tags must match the index metadata. Decode into private scratch
and validate sample admission before changing a Track.

Encoder writes one complete Instrument per Append and reports success only
after Finish. Unlike the cooperative index scan, Append is not a per-record
yielding operation. BeginCopy/CopyNext preserve the serialized WXI bytes of
unchanged slots, including embedded extensions, in at most 128-byte slices.
Incomplete copies cannot finish successfully. The SD adapter owns temporary
files, checked close/rename, serialized slot copies and failure cleanup. All of this runs in the foreground; no Bank I/O
belongs in the callback.

## SD transaction adapter

[`BankFileJob`](../../firmware/daisy/src/storage/bank_file_job.hpp) supports
creating an empty named `.wxb`, copying an existing Bank to a new name with
an optional stored/cleared or copied/moved slot, scanning its index, and decoding a selected
Instrument into private scratch. Slot numbers remain stable. It holds one
index and two FatFs handles; it never allocates 128 Instrument documents.

The caller owns card-job serialization and keeps the source file and borrowed,
validated WXI document immutable until completion. Put the job in AXI SRAM
because its FatFs sector windows must be DMA accessible. Read/write adapters
transfer less than a sector; unchanged slot copies and index scans advance in
128-byte slices. New Instrument encoding and selected-slot decoding process
one bounded WXI document per foreground pump, so their worst-case service
latency still needs physical measurement before this integration is accepted
for performance use. Sparse UI/preload/Program Change timings are recorded in
HV-016; they do not bound a full Bank or the largest Instrument.

Saves calculate the resulting sparse-file size and call the existing free-space
admission helper before creating directories or files. They use a unique
exclusive temporary file, check both file closes, then publish under the new
name. Existing destinations and unowned temporaries are preserved. Cancellation
and failure remove only the temporary owned by that job. FatFs requires files
to be closed before [rename](https://elm-chan.org/fsw/ff/doc/rename.html), and
[read-only seeks](https://elm-chan.org/fsw/ff/doc/lseek.html) can clip at EOF;
the adapter verifies the actual position before reading a slot.

Index/read success alone never installs a Track or replaces a live Bank.
The foreground session publishes completed operations and serializes this job
with Project, Instrument, Pattern and card operations.

### Save copy with samples

Bank Manager → Shift → Save copy now asks for confirmation and offers
**WAVs: Off/On**, reset to Off on each entry. On sends `BANK_WITH_SAMPLES` on
`BANK_SAVE_COPY`. A separate new Bank name is required; the active Bank and
Tracks stay unchanged until the new file is published and its index reloads.

The foreground adapter scans every occupied WXI document and stats every Zone
source before creating the destination folder. It reserves space for the new
Bank and all WAV copies. It then copies each Zone's WAV in 4 KiB main-loop
chunks to `banks/<name>/samples/<slot>-<zone>.wav`, rewrites that Zone's path
in a private document and appends it to the new Bank. A WAV used by several
Zones currently gets one copy per Zone; a full Bank needs capacity and timing
measurement before physical acceptance. A failed copy deletes its partial WAV
and temporary Bank file; completed WAVs from an earlier stage of that attempt
may remain for a retry. No Track, Pool record or source Bank is edited. The
serialized WXI is decoded and re-encoded for this option, so unknown future
WXI chunks are not retained in the portable copy. Plain Save copy still
streams the original bytes and preserves those chunks. Host SD tests cover
successful path rewrite, missing sources, preflight space refusal and partial
copy cleanup; physical card and loaded-audio acceptance remains HV-038.

## Bank Manager and Track recall

The [Banks](../ui-architecture.md#banks-ui-v3-2026-10-07) import grid opens first;
its Shift → Slot tools opens this Manager. Previous/Next or encoder rotation
selects one of 128 stable slots. Recall targets the globally selected Track.
Shift exposes Open, New, Save copy, Clear copy and Slot tools. Preload loads Bank
samples. Open presents saved `.wxb` files in `/wavex/banks`, with page controls
and an Open name fallback using the Manager name field. Selection obtains fresh
Bank status before opening; disconnect or expired readback cancels the choice.
The Bank listing excludes same-named portable sample folders and the parent row,
so all 500 Bank file slots remain available. Re-entry restores its selected
index; Back returns to the Manager.
Enter a new destination name to create/store/clear/save a copy. A slot-grid
browser remains outside this implementation.

[`BankSession`](../../firmware/daisy/src/storage/bank_session.hpp) owns one active
index and saved Bank name. This first version uses immutable named files:
Store copy snapshots the selected Track into a slot of a new Bank, Clear copy
empties that slot in a new Bank, and Save copy duplicates the active file.
Successful writes select the new Bank only after an index reload.
There is no unsaved Bank working copy. Editing a recalled Track never updates
the Bank; explicitly Store copy to keep those edits. Embedded Instrument labels
may contain punctuation such as an imported `.sfz` name; the stricter safe-name
rule applies to Bank filenames.

Recall, Store copy and Clear copy require UI confirmation. Recall warns that
the target Track's current Instrument and unsaved sound edits will be replaced.
Cancellation before submission changes nothing. Changing Track or Bank revision
cancels the draft; stale/disconnected status disables submission. Requests carry
an identity and expected Bank revision, and reconnect never replays a mutation.
There is no UI cancellation after a card operation starts.

Recall decodes one WXI into allocator-backed SDRAM, clones the Pool ownership
table, retains every other Track's ownership bits and loads dependencies into
private candidate state. Missing/invalid samples or allocation failures leave
the live Track and Pool untouched and release newly staged PCM. On success,
the foreground stops only the target Track through the existing audio fence,
installs its Instrument and commits Pool ownership before republishing prepared
voices. Track mix and MIDI routing remain unchanged. A refused stop preserves
the old Instrument. The callback performs no Bank I/O or allocation.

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

Restoration admits the Project's complete Instrument table dependencies, including unassigned sounds. It does not
recall a Bank slot or preload Bank-only WAVs; missing Bank-only samples therefore
do not prevent Project Load. Preload and Program Change/explicit recall retain
their existing admission and failure rules. User pins remain session-owned and
are not reconstructed from the Bank reference. Reboot still requires explicit
Project Load; there is no automatic startup Project recall.

**V1 decision, 2026-09-18:** retain explicit immutable named-copy editing.
The Instrument Pool owns editable working sounds, and Store/Clear/Copy/Move publish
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
the embedded WXI bytes in 128-byte slices. Unknown embedded extensions survive;
no Instrument decoding, sample admission, Track mutation or audio fence occurs.
Only successful publication and index reload select the new Bank. Busy/stale
requests, empty sources and identical slots are rejected. At the protocol layer,
Move always requires confirmation; Copy requires it for an occupied destination.

Bank staging selects asset-sidecar metadata independently of its private Track
and Pool destination. Newly admitted dependencies restore saved channel, gain
and region/loop edits. Already resident metadata stays authoritative. Project
recall separately selects captured Project edits and ignores external sidecars;
failed staging publishes neither PCM nor metadata.

## Sample preload

Preload loads dependencies from every occupied slot of the active Bank. It
ignores the selected slot and name field, and needs no replacement confirmation.
It uses the same private loader lease and admission limits as recall, with one
WXI document at a time in allocator-backed scratch. It does not replace any
Instrument, change editor revisions or stop Tracks.

The candidate Pool retains all live records and Track ownership. Existing paths
are reused after the loader validates their file dimensions; missing PCM is
loaded privately. Every Bank dependency is pinned on successful completion,
including samples already resident. Pins are explicit user residency requests,
not Bank ownership: opening another Bank does not unpin them. Unload samples
through the Pool when they are no longer needed. Pins retain residency for this
session; Project Load restores the Bank reference but does not reconstruct pins.

Only after all occupied slots succeed does the foreground publish the additive
Pool metadata. No old PCM is retired, so no audio stop fence is required. A
missing/unsupported dependency, card error or memory refusal discards all newly
staged PCM and pin changes, preserving live Tracks and the original Pool. The
frontend invalidates its Pool cache once for the successful completion.

Competing card/edit requests remain gated for the whole operation, while resident
sequencing and note-off/clock handling continue. There is no in-flight cancel.
The existing selected-document reader rescans the Bank index for each occupied
slot; dense Banks therefore require separate total-time and responsiveness
measurements. Preload removes later PCM reads, but recall still reads/validates
the Instrument and WAV headers; it is not a guarantee of instant switching.

## MIDI Program Change recall

DIN and USB share the MIDI parser/forwarder. Raw program 0–127 selects Bank slot
1–128 on screen. The Daisy captures all Tracks whose MIDI input matches the
message channel (including Omni) and whose Program Change setting is enabled.
Project → Shift → **Program: On/Off** changes that setting for the selected
Track. New Tracks enable it; saved Projects retain their explicit value,
including older Projects saved with it off. MIDI Input Off never matches.

The MIDI event itself authorizes replacement, so it needs no dialog. The job
reads one Instrument and stages its dependencies once in private Pool state.
All non-target ownership bits remain live. Only after successful admission does
one audio stop fence acknowledge the complete target mask; each target receives
an independent copy of the Instrument, retaining its routing, mix and other
Track settings. Prepared sequencer maps are then republished. No Bank I/O,
allocation or Instrument copying occurs in the callback.

A missing/invalid dependency, memory refusal or refused stop keeps every target
Instrument and live Pool unchanged. No Bank or an empty program reports the
existing Bank error. An invalid/unmatched event or any event arriving during a
Bank/Project/Instrument/Pattern/card operation is ignored, with **no queued
recall or automatic retry**. Send again after the operation finishes. New notes
remain gated during staging; note-offs, resident sequencing and clock handling
continue. Send Program Changes ahead of the notes that need the new sound.
Preload reduces PCM work but does not eliminate card/header reads or guarantee
instant switching. Project-wide Bank Select is described below.

Program Change outcomes use retained Bank status with the distinct
`BANK_PROGRAM_RECALL` operation and a foreground-generated request ID. The Bank
page displays the last observed MIDI outcome. Completion identity includes the
operation, so MIDI results cannot acknowledge a coincident UI request ID. The
same program sent again is a new recall, allowing stored sound restoration.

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
Host tests establish no SD durability, recall latency or MIDI behavior.
The two-board Bank HIL case and its timing readback are described below.

Session tests cover private Instrument staging and Track references, preserved routing/shared sample
ownership, newly admitted PCM rollback, missing dependencies, full media,
stale/busy requests and explicit replacement confirmation. Preload tests cover
shared/new dependencies, preserved unpinned records, late-failure rollback,
reserve-aware memory refusal, repeated/empty Banks and all 128 slots with both
full oscillator maps. MIDI cases cover matched/Omni/Off routing, opt-out,
all 16 targets, busy rejection, repeat events, shared sound bindings and rollback
for missing dependencies or an unacknowledged target stop. Wire/dispatch tests
reject malformed messages; real-LVGL tests cover confirmation, Track changes,
stale/offline status, stable slot selection, no mutation replay and idle rendering.

`tests/hil/test_bank_files.py` exercises the Manager through the real UI/UART/SD
path: sparse Store/Save/Clear copies, Open, cancellation, LFO recall, preserved
Track routing/mix, shared and newly admitted samples, duplicate destinations and
missing sources, plus preload with cold/shared dependencies and an unrelated
held voice. It also injects Program Change through the frontend parser/forwarder,
verifies matching and Omni targets, opt-out, empty slots and repeated recall.
Slot tools copies slot 128 to empty slot 2 and moves it over occupied slot 1;
cancel, preserved originals/Tracks/Pool, source clearing and moved sound recall
are checked with another Track holding a note. This slot-transfer extension
remains unrun on hardware because neither board was available at flash time.
This injection does not validate DIN/USB electrical behavior. It retains per-operation `BANKSTATS` and UI wall times in JUnit.
See [the bench command](../testing_guide.md#bank-files-and-track-recall).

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

## Project-wide MIDI Bank Select

One active Bank belongs to the whole Project. Track MIDI routing and the
Program Change enable setting still choose which Tracks receive a recalled
Instrument; Bank identity is not per-channel.

The Project retains up to 128 explicit assignments from a raw 14-bit MIDI
Bank number (`MSB * 128 + LSB`, 0–16383) to a saved Bank filename. Assignments
never depend on directory order. Open the desired Bank, choose the Manager's
**MIDI banks** header tab, select MSB/LSB and press **Assign**. **Shift → Clear**
removes that assignment. Encoder rotation changes the number by one. Physical
softkeys also reach the tab through **Shift → Slot tools → Shift → MIDI banks**.
The source Bank is shown beside the existing mapping; assigning replaces only
that Project mapping, without changing files, Tracks or sound. Save the Project
to retain edits. A full table refuses a new number; existing entries can still
be replaced or cleared. Stale status or competing jobs refuse edits.

CC0 and CC32 update one Project-wide transient selection. Both halves start at
zero; either half may be sent first. Only channels currently routed to at least
one Program-Change-enabled Track can update it. CC alone performs no file I/O
and does not change the active Bank. The next accepted Program Change resolves
the assignment and stages that Bank's program slot. Successful recall installs
the Bank index/name and the matching Tracks together. Subsequent Program Changes
use the selected address until it changes. Missing assignments/files, empty
slots, invalid dependencies, memory refusal or a refused audio stop preserve the
previous active Bank and Tracks. There is no fallback to a similarly named file
or another number, and no queued retry. CC and PC arriving during a competing
job are dropped.

Before any Bank Select CC, Program Change uses the current Bank as before.
Successful manual Open/New/named-copy operations and Project Load/New reset
both transient halves and resume current-Bank Program Change. The transient
selection is not saved. Project Save retains the map and active Bank separately;
Project Load validates map data but does not open or preload every mapped Bank.
A missing mapped file fails only when selected. Project New clears assignments;
a failed Project Load retains the previous assignments.

The optional Project 1.5 map records use explicit little-endian numbers and
bounded safe Bank names. Older files load with an empty map. Duplicate numbers,
duplicate records, invalid names and out-of-range numbers fail decoding before
publication. Physical MIDI, panel, recovery and loaded timing acceptance is
tracked in [HV-037](../hardware-validation.md#hv-037--project-wide-midi-bank-select).

## Related

- [Track, Instrument and Bank ownership](track-and-patch-model.md)
- [Project persistence](project-persistence.md)
- [Instrument model](instrument-model.md)

## Instrument Pool import (2026-10-07)

**As-built backend, transport and Banks page** ([UI](../ui-architecture.md#banks-ui-v3-2026-10-07)).
`BankSession::RequestImport` copies selected occupied slots of the open Bank
into the Project's Instrument Pool, as decided in
[architecture §5.3](../architecture.md#numbered-pool-slots-bank-load-and-program-change-decided-2026-10-06).
The request is `BankImportMessage` (`MSG_BANK_IMPORT`, protocol 14): a request
id, the Bank revision the selection was made against, the operation, flags and
a 128-bit selection of Bank slots, sent by the Banks page. The Daisy dispatches it to the Bank owner;
the ESP32 sends it with `inter_mcu_send_bank_import()`. A completed Add or
Replace invalidates the ESP32's cached Pool view, as recall and preload do.

| Operation | Destination | Tracks | Live PCM |
|---|---|---|---|
| `BANK_IMPORT_ADD` | Each sound's own slot number when free, otherwise the first free slot. Own numbers are reserved before any sound moves, so a moved sound never takes a later selection's number | Unchanged; no voice stop | Never retired |
| `BANK_IMPORT_REPLACE` | The same slot numbers; requires `BANK_CONFIRM_REPLACE` | Every Track that used a replaced sound now references the imported sound in that slot; only those Tracks are stopped | Retired at commit when no other sound, pin or voice holds it |

`BANK_IMPORT_ALL` (**Replace complete set**, also confirmed) makes the Pool the
whole Bank: every occupied Bank slot at its own number and every other Pool
slot empty. It sends an empty selection; an empty Bank is refused.

Refusals happen before any card work: a stale revision, no open Bank, an empty
selected slot, missing confirmation, or too few free Pool slots
(`BANK_POOL_FULL`); they produce a status only. The destinations are planned up
front. After an accepted import completes, its `MSG_BANK_STATUS` is followed by
one `MSG_BANK_IMPORT_RESULT` giving each Bank slot's destination and the number
of sounds that moved; a failed import reports no destinations.

The job allocates the usual private candidate (a complete Pool copy) from the
sample allocator. A preflight pass then reads each selected Instrument and one
WAV header per main-loop pump, counting every file not already resident once
across the whole selection, keyed by path like the Pool. It compares those
bytes and distinct files with the free sample memory (after the shared load
reserve) and free Sample Pool records. A missing or unsupported file refuses
with `BANK_DEPENDENCY`; a shortfall refuses with `BANK_NO_MEMORY` before any
PCM is staged. Otherwise the job reads and stages one selected Instrument at a
time into its planned candidate slot without binding a Track. Missing or unsupported
dependencies, card errors and memory refusals discard all newly staged PCM and
leave the live Pool, Tracks and samples unchanged. Only after every selected
sound has been admitted does the commit stop the retargeted Tracks (Replace
only), publish the candidate Instrument table and the retargeted bindings, and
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
   recorded, every working Instrument is removed, every Track is unassigned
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

**As-built; the Banks page's Save as Bank sends it. Export selected awaits the Pool view.**
`MSG_BANK_EXPORT` (protocol 14, `BankExportMessage`) names a new Bank and
selects Instrument Pool slots; an empty selection means every occupied slot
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

### Instrument Pool recall boundary (2026-10-06)

A recall imports one new working Instrument into the Project Pool. All matching
Program Change targets reference that same sound while preserving their own MIDI,
allocation, Arp and mixer settings. Editing the recalled sound affects all its
bindings; Duplicate provides an independent sound. Replaced Instruments remain
in the Pool. The as-built 128-object capacity is not yet the Bank's slot
numbering, and a full Pool rejects recall before changing targets; 128 distinct
Program Change recalls can therefore fill it. Resident slot selection (the target
above) removes that failure. WXB storage remains an immutable
numbered collection; working edits never rewrite it implicitly.
