# Inter-MCU Protocol — As-Built Wire Specification

**Status**: As-built reference for the live UART framing in `firmware/shared/uart_protocol/uart_protocol.h` and the shared payload catalog in `firmware/shared/spi_protocol/protocol.h` (PROTOCOL_VERSION 26). Historical version references below describe the version at introduction; the current contract lives in `protocol.h`.
**Rule**: `protocol.h` is the contract. This document explains it; if they diverge, fix one of them in the same commit that changed the other. Every message type must have a round-trip test in `firmware/shared/tests/`.
**Supersedes**: the former `communication-protocol.md`, which described an ESP32-S3 / ESP-master / 0xAA-sync design that was never what shipped. Deleted; see git history.

## 1. Physical link

| Property | Value |
|---|---|
| Transport | UART, 8-N-1, full duplex, 4 Mbaud |
| Endpoints | ESP32-P4 UART1 ↔ Daisy UART4; pins live only in `pin_config.h` |
| Daisy RX | continuous circular DMA1 Stream 5 |
| Daisy TX | asynchronous DMA2 Stream 4, one staged frame + four-entry software queue |
| ESP32 | ESP-IDF legacy interrupt-driven UART with 8 KiB RX / 4 KiB TX rings |
| CRC | CRC16-CCITT over flags/type/sequence/payload framing bytes |

The Daisy streams RX and TX simultaneously through independent DMA streams; TX never waits for frame wire time in the main loop. Browse replies retain one main-loop-owned pending listing until the transport can accept it; a newer request or storage-loss notification replaces that unsent listing. This does not add wire acknowledgement or request correlation. The ESP32 uses the IDF IRAM UART ISR and a 64-byte RX FIFO threshold; recoverable driver-ring-full events are drained, while a hardware FIFO overrun still resets framing. The shared selector defaults to UART. The opt-in SPI experiment uses the same length-bearing codec and payload catalog; see below.

### Experimental SPI implementation

The shared `WAVEX_SPI_LINK_ENABLED` selector in
[link_config.h](../../firmware/shared/config/link_config.h) selects initialization,
routing, sends and foreground service on both MCUs. Rebuild and flash both boards
with the same value; only the selected link starts, with no automatic fallback.
SPI DMA follows the selector. Independent USB consoles and flashing remain available.

SPI carries one existing length-bearing `UartProtocol` frame per fixed physical
DMA slot, zero-padded, or an all-zero idle slot. This preserves exact payload
lengths through the maximum payload, including commands whose handlers require
an exact struct size. The older dormant `WaveXPacket` size-class codec cannot
preserve those lengths and is no longer used by the SPI adapters. The UART
wire format, shared message payloads and protocol version are unchanged; old
experimental SPI images are incompatible and must not be mixed with these images.

Both SPI adapters share the ownership/READY rules in
[spi_transport.hpp](../../firmware/shared/spi_protocol/spi_transport.hpp).
The [SPI transport notes](../spi-notes.md#retained-transport-contract) specify
physical completion, short-frame rejection, queue retention and recovery limits.
These source fixes do not change the live UART framing or protocol version.
Macro-selected SPI startup is integrated; production adoption still requires
the remaining hardware verification. The proposed
[hybrid link](hybrid-inter-mcu-link.md) is a separate target design; no hybrid
routing or negotiated bulk session is implemented yet. The sample boot identity
below is independent of that future cutover.

### Sample boot identity (protocol 11)

`backend_session` is an explicit 64-bit, nonzero Daisy boot nonce. The backend
reads two words from libDaisy's hardware RNG after hardware initialization and
before audio/link startup. A failed/zero RNG result leaves the identity zero
and sample edit/seam/envelope admission disabled. The
[libDaisy RNG contract](https://electro-smith.github.io/libDaisy/classdaisy_1_1_random.html)
bounds each read to 100 ms; no random-number read occurs in the audio callback.
Uptime is telemetry, so short reboots and its millisecond rollover do not define
identity. The nonce provides collision-resistant boot identity, not authentication.

The packed layouts in `protocol.h` append this identity to heartbeat, sample
metadata and metadata-page headers, correlated load replies, edit commands,
envelope requests/chunks and seam replies. Seam requests carry it in their
expected edit. Deploy matching firmware on both MCUs; the firmware release
number and saved WXCF formats are unchanged. The nonce is never saved in WXS,
Project, Voice or Kit files.

Frontend metadata records also carry a local lease epoch under SMP locks. A
boot change or expired heartbeat retires that epoch; old records cannot become
valid again when the same backend reconnects. The UI owner retires selections,
pending marker/seam edits and browser load/binding intent. It resets the waveform
cache before use in a new boot/epoch. RX only stages values and validates tags.
Envelope receive identity includes the nonce, so a delayed run cannot fill a
new request with the same ID, revision and geometry. Marker and seam commands
carry the identity captured with the edited metadata; Daisy rejects mismatches
before calling the engine, including the interval before ESP32 sees a new
heartbeat. Re-entering Edit does not restore the retired selection: select a
current resident sample explicitly. Physical restart/latency acceptance is
[HV-034](../hardware-validation.md#hv-034--frontend-note-browser-and-load-recovery).

## 2. Packet framing

```
start(0xA5) | payload_len(u16 LE) | flags(u8) | msg_type(u8) |
sequence(u16 LE) | payload[0..2048] | crc16(u16 LE) | end(0x5A)
```

- Frame overhead is 10 bytes and maximum payload is 2048 bytes.
- Flags: `UART_FLAG_ACK` (0x80), `UART_FLAG_NACK` (0x40), priority and fragmentation bits reserved.
- `FrameScanner` resynchronizes on markers/length/CRC and `SequenceTracker` rejects duplicates or severe out-of-order frames while accepting a peer-reboot resync (a fresh-looking sequence number 1-5, or a run of three consecutive numbers all outside the reorder tolerance, as when the restarted peer's first frames were lost).

## 3. Message catalog (msg_type → payload struct)

| Type | Value | Direction | Payload | Purpose |
|---|---|---|---|---|
| MSG_SYNC | 0x00 | both | `SyncMessage{timestamp_ms}` | keepalive/resync |
| MSG_CONTROL_CHANGE | 0x01 | E→D | `ControlChangeMessage{param, channel, value}` | parameter set (see `ControlParameter` enum); supported voice controls also capture step locks while that Track is armed in playing Live rec mode. **`channel` is the Track index** — filter and envelope belong to that Track's Voice (`track-and-patch-model.md` §3.2), and the sounding-voice push is limited to it, so a knob on one Track cannot move another's held notes. Live ids are 0x01–0x0A; 0x0B–0x15 are reserved for `param-locks-and-modulation.md` §1. `PARAM_LFO_RATE`/`PARAM_LFO_DEPTH` sit at 0x16/0x17 — they used to duplicate `PARAM_PAN`/`PARAM_PITCH` at 0x08/0x09 in the same enum, dead but one wiring-up away from a mis-route. |
| MSG_NOTE_ON / OFF | 0x02/0x03 | E→D | `NoteMessage{note, velocity, channel}` | note events; note and velocity must be 0–127 and reserved address bits 4–6 must be zero. `channel` is an **addressing byte** (`track-and-patch-model.md` §2.2): bit 7 `NOTE_ADDR_TRACK` set → bits 0–3 are a Track index (Play grid, sequencer, arpeggiator — `inter_mcu_send_note_{on,off}_track()`); clear → bits 0–3 are the 0-based MIDI channel the event arrived on and the backend fans the note out to **every** Track whose `midi_in` matches (`inter_mcu_send_note_{on,off}_midi()`). Backward compatible: a build predating the flag masks `& 0x0F` and behaves as before, so `PROTOCOL_VERSION` does not move |
| MSG_SAMPLE_LOAD | 0x04 | E→D | `SampleLoadMessage{sample_id, hints, path[BROWSE_PATH_MAX]}` | load sample from Daisy SD into the Sample Pool (path-based; metadata fields are hints, Daisy re-reads). `sample_id` is a request tag: the Pool assigns the resident id and reports it in `MSG_SAMPLE_STATUS` LOAD_COMPLETE/PROGRESS. An exact path already resident is a hit (no SD read, the id it had). Nothing is evicted: a full Pool or arena fails with `SampleLoadFailReason`; a concurrent instrument import returns `SAMPLE_LOAD_FAIL_BUSY` |
| MSG_SAMPLE_DATA | 0x05 | E→D | raw chunk | sample bytes pushed from ESP32 (rare path; SD-local loads preferred) |
| MSG_PARAMETER_UPDATE | 0x06 | D→E | — | parameter echo/update |
| MSG_STATUS_REQUEST | 0x07 | E→D | `StatusRequestMessage{category}` | request status (`GENERAL`, `SAMPLE_MEM`) |
| MSG_STATUS_RESPONSE | 0x08 | D→E | e.g. `SampleMemStatusMessage` | status payload incl. sample-RAM allocator stats + up to 8 `SampleMemEntryMessage` |
| MSG_SAMPLE_CTRL | 0x09 | E→D | `SampleCtrlMessage{slot, cmd, rate}` | rec start/stop, play start/stop |
| MSG_DATA_REQUEST | 0x0B | E→D | `DataRequestMessage{request_type}` | slave pulls queued data (any/meter/wave) |
| MSG_METER_PUSH | 0x10 | D→E | `MeterPushMessage{rms L/R, peak L/R}` | level meters (20–50 ms cadence) |
| MSG_HEARTBEAT | 0x12 | both | `HeartbeatMessage{uptime, rx_total, loop_counter, cpu avg/min/max ×10, backend_session, sample total/free/largest-free/retired bytes}` | health, CPU load and sample memory telemetry. The sample memory figures drive the header's MEM LOW warning; `retired` is PCM that sample edits replaced, which is freed once nothing plays. `uptime` is the **only** source of backend uptime and needs no diagnostics subscription — the Diagnostics Daisy tab reads it from here rather than from `MSG_DIAG_PUSH`, so there is one copy of the number and one cadence for it. |
| MSG_ACK | 0x13 | both | `AckMessage{serial_id}` | explicit ack of a sequence number |
| MSG_BROWSE_REQ / RESP | 0x30/0x31 | E→D / D→E | path + start_index + max_entries / `BrowseRespHeader` + `FileEntryWire[]` | paginated SD directory listing; entries carry WAV metadata (rate, channels, bits, duration_ms) |
| MSG_SAMPLE_PLAY_REQ | 0x32 | E→D | path string | audition by path |
| MSG_SAMPLE_STOP_REQ / RESP | 0x33/0x35 | E→D / D→E | `SampleStopReqMessage{slot}` / `SampleStopRespMessage{success}` | stop audition |
| MSG_SAMPLE_STATUS | 0x34 | D→E | `SampleStatusMessage{sample_id, state, ch, rate, frames}` | playback/load notifications (`SampleStatusState`: 0x10 load complete, 0x11 progress with `frames` = percent, 0x12 load failed with `frames` = `SampleLoadFailReason`: no SDRAM / open / format / RAM / read / registry full / instrument import busy) |
| MSG_SAMPLE_PLAY_INDEX_REQ | 0x36 | E→D | `SamplePlayIndexMessage{index}` | audition by directory index |
| MSG_SAMPLE_GET_PATH_REQ / RESP | 0x37/0x38 | E→D / D→E | index / `SamplePathResponseMessage{index, path[200]}` | resolve index → full path |
| MSG_STORAGE_STATUS | 0x39 | D→E | `StorageStatusMessage{mounted, reserved[3]}` | **unsolicited**: SD mounted (1) or lost (0). The frontend has no view of the card slot and cannot poll for this, so ejection/insertion is only observable if the backend says so. On loss the backend also sends `MSG_SAMPLE_STOP_RESP` + an empty `MSG_BROWSE_RESP` so audition exits and the listing clears; on mount the browser re-lists its current path. |
| MSG_DIAG_SUBSCRIBE | 0x3A | E→D | `DiagSubscribeMessage{enable, interval_hz, reserved[2]}` | start/stop the telemetry push. Subscription-gated on purpose: the push flows only while the diagnostics page is open, so it costs nothing the rest of the time. `interval_hz` is clamped 1–10 by the backend. |
| MSG_DIAG_PUSH | 0x3B | D→E | `DiagPushMessage` (102 B → `PKT_SIZE_128`) | **unsolicited** while subscribed: one interval of audio/storage/link/MIDI telemetry plus the backend's system-heap level. Counters are **deltas over `interval_ms`, reset on read**; absolute values only for levels and states. At 2 Hz this is ~216 B/s against a 200 KB/s link — under 0.15%. |
| MSG_SAMPLE_EDIT_SET | 0x3C | E→D | `SampleEditMessage{sample_id, loop_enabled, loop_crossfade_ms, gain_db_x10, start_frame, end_frame, loop_start, loop_end, fade_in_ms, fade_out_ms, channel_mode, backend_session}` | non-destructive playback-edit command (roadmap 1.5.1) for Pool sample `sample_id` (16-bit since protocol 3; the one-byte `slot` it replaced truncated every Pool id, and 0 then meant "newest"). An id the backend cannot find is dropped. Sentinel `end_frame`/`loop_end` 0 = end of file/region. This is the **command**; the backend clamps and never assumes these values were taken verbatim — its reply is the authoritative `MSG_SAMPLE_META`. |
| MSG_SAMPLE_META | 0x3D | D→E | `SampleMetadata{sample_id, generation, sample_rate, total_frames, start_frame, end_frame, loop_start, loop_end, gain_db_x10, fade_in_ms, fade_out_ms, channels, bits_per_sample, loop_enabled, channel_mode, flags, loop_crossfade_ms, used_by, name[48], backend_session}` | authoritative per-sample record (roadmap 1.5.5 item 1), owned by the Daisy and pushed on every change — geometry, edit markers, fades, and load/resident state in one place so playback and display paths cannot disagree. `generation` bumps on PCM or channel-mapping changes, not on marker edits, so a waveform cache scoped to one backend session and keyed on (sample_id, generation) survives region-only edits. Since protocol 2 the record carries `used_by` (Track mask) and `flags` bit 0 resident / bit 1 pinned; a record pushed with the resident bit clear means "unloaded, forget it" |
| MSG_SAMPLE_META_REQ | 0x3E | E→D | `SampleMetaReqMessage{sample_id}` | request a metadata resend; `sample_id` 0 means "every loaded sample" (how the frontend repopulates after its own restart) |
| MSG_ENVELOPE_REQ | 0x3F | E→D | `EnvelopeReqMessage{sample_id, columns, start_frame, end_frame, backend_session}` | request a min/max envelope for a frame window (roadmap 1.5.5 item 2), not decimated samples — avoids the aliasing the decimated preview it replaced (`MSG_PREVIEW_REQ` 0x0A / `MSG_WAVE_CHUNK` 0x11, retired in protocol 3; values not reused) was prone to. `sample_id` 0 = most recently loaded; `columns` clamped to `MAX_ENVELOPE_COLUMNS` (1280) |
| MSG_CV_CAL_SET | 0x40 | E→D | `CvCalMessage{group, persist, 7×float}` | apply one group's CV calibration; `persist=1` also requests an SD save of the whole table; Daisy replies with MSG_CV_CAL_RESP at once, and again with the save outcome once storage is idle |
| MSG_CV_CAL_GET | 0x41 | E→D | `CvCalGetMessage{group}` | request one group's calibration |
| MSG_CV_CAL_RESP | 0x42 | D→E | `CvCalMessage` (`persist` = `kCvCalRespValues` / `kCvCalRespSaved` / `kCvCalRespSaveFailed`) | reply to SET and GET; a persisting SET gets a second reply carrying the save outcome |
| MSG_CV_TEST | 0x43 | E→D | `CvTestMessage{group, enable, cutoff, resonance, vca}` | calibration procedure: while enabled, the control tick stages these fixed CVs instead of the paraphonic law |
| MSG_ENVELOPE_CHUNK | 0x44 | D→E | `EnvelopeChunkMessage{sample_id, generation, start_frame, end_frame, total_columns, first_column, columns, channels, encoding, backend_session}` + `EnvelopeColumn8{min_sample, max_sample}[columns × channels]`, channel-interleaved per column | reply to `MSG_ENVELOPE_REQ`; self-describing (repeats the whole window + generation) so a frontend that missed a chunk or has since moved the view can tell without keeping request state |
| MSG_SAMPLE_SELECT | 0x45 | E→D | `SampleSelectMessage{sample_id, slot, reserved}` | binds `sample_id` for playback on `slot` (0..15, matches `MSG_NOTE_ON`'s channel & 0x0F); `sample_id` 0 clears that slot's binding, so its note-on drops rather than falling back to any other slot's or the most-recently-loaded sample (roadmap Phase 2.5 item 1, "retire the fallback" - the any-channel single-selection behaviour this replaced) |
| MSG_SAMPLE_UNLOAD | 0x46 | E→D | `SampleUnloadMessage{sample_id}` | frees a loaded sample's RAM; voices sounding from it are stopped first. `sample_id` 0 is rejected, not treated as "unload everything" |
| MSG_TRACK_BINDING_REQ | 0x47 | E→D | `TrackBindingReqMessage{track}` | requests backend-authoritative binding state for one Track (0..15), or every Track (`track=0xFF`) |
| MSG_SAMPLE_META_PAGE_REQ | 0x49 | E→D | `SampleMetaPageReqMessage{first, count}` | one window of the Sample Pool in registry order: `first` counts resident records, `count` ≤ `MAX_SAMPLE_META_PAGE` (20). The Pool (1024) is paged, not mirrored |
| MSG_SAMPLE_META_PAGE | 0x4A | D→E | `SampleMetaPageHeader{total, first, n, backend_session}` + n × `SampleMetadata` | the whole window in ONE frame, so a page cannot be lost to the 4-deep TX queue the way n separate `MSG_SAMPLE_META` would be; retried next main-loop pass if the queue is full. Records carry `used_by` (Track mask) and `flags` (resident / pinned) filled from the Pool |
| MSG_SAMPLE_AUDITION | 0x4B | E→D | `SampleAuditionMessage{sample_id}` | stream the Pool sample's card file with its current region, loop, gain and fades; never claims a Track. Zero/unknown ids or missing paths fail. Stop with `MSG_SAMPLE_STOP_REQ`. Requires an SD-backed sample |
| MSG_CARD_OP | 0x4C | E→D | `CardOpMessage` | read status, prepare, explicitly confirm or cancel card formatting; see Card maintenance |
| MSG_CARD_STATE | 0x4D | D→E | `CardStateMessage` | correlated card confirmation/progress/result; retained for read-only recovery |
| MSG_CARD_CLEANUP_OP | 0x14 | E→D | `CardCleanupOpMessage` | Clean up card: read status, scan, explicitly confirm or cancel; see Card maintenance |
| MSG_CARD_CLEANUP_STATE | 0x15 | D→E | `CardCleanupStateMessage` | correlated scan counts (temporaries, partial WAVs, bytes), confirmation token and delete result; retained for read-only recovery |
| MSG_TRACK_BINDING | 0x48 | D→E | `TrackBindingMessage{track, state, sample_id, name, pool_slot}` | one Track's actual binding: empty, bare resident sample, imported Patch, or Patch loading. The ESP32 uses this instead of inferring playability from its own Load/Select history; `sample_id` is set only for a bare-sample binding. Protocol 14 appends `pool_slot`, the Instrument Pool slot the Track references (0xFF none), for the Banks page's replacement preview. Protocol 21: a Track plays a Preset, so `name` is the Preset's name, `pool_slot` the Voice Pool slot of its first ref, and the record appends `preset_slot` (0xFF none), `preset_id` and `preset_revision` (zero none) so commands can name what a Track plays without the frontend mirroring the Preset Pool. |
| MSG_SEQ_TRANSPORT | 0x50 | E→D | `SeqTransportMessage{command, clock_source, input_mode, quantize, tempo_bpm_x100, song_position}` | play/stop/continue; Stop ignores bundled settings and preserves backend tempo, clock source and recording mode. Other commands configure tempo, clock source (internal/MIDI), input mode (play/step-rec/live-rec/erase) — `sequencer.md` §4, `midi-sync-tempo-follower.md` §3 |
| MSG_SEQ_PATTERN_OP | 0x51 | E→D | `SeqPatternOpMessage{op, track, step, arg_u8, arg_u16, arg_s16}` | one small idempotent pattern edit; `op` (`SeqPatternOpCode`) selects which fields apply — see the table in `protocol.h` above the struct |
| MSG_SEQ_PATTERN_SYNC | 0x52 | both | SeqPatternRequestMessage / SeqPatternSyncMessage | sixteen-step readback window from the callback-owned pending pattern; see Sequencer page readback below |
| MSG_SEQ_NOTES | 0x88 | E→D / D→E | `SeqPatternRequestMessage` / `SeqNotesMessage` | single-step readback: request/Pattern epoch/revision, four note/velocity/gate lanes, the step's kit pad mask and sixteen per-pad velocities, record cursor and transport settings; unaligned `first_step` allowed only for this request |
| MSG_SEQ_PLAYHEAD | 0x53 | D→E | `SeqPlayheadMessage{pattern, step, playing, sync_state, measured_bpm_x100, loop_count}` | coalesced playhead + sync-lock feedback for the UI (≤ 30 Hz) |
| MSG_SAMPLE_PLAYHEAD | 0x54 | both | SamplePlayheadRequest / SamplePlayheadMessage | identity-scoped, display-only source-frame position; see [Waveform playback head](waveform-playback-head.md) |
| MSG_SEQ_SONG_OP | 0x58 | E→D | SeqSongOpMessage | inspect/edit a Project Song or start/stop selected-section playback; see [Song sequencing](song-sequencing.md) |
| MSG_SEQ_SONG_STATUS | 0x59 | D→E | SeqSongStatusMessage | retained operation result, full bounded arrangement and callback section/repeat position |
| MSG_SEQ_FILE_OP | 0x5A | E→D | SeqFileOpMessage | read retained status or save-copy/load/new a named pattern |
| MSG_SEQ_FILE_STATUS | 0x5B | D→E | SeqFileStatusMessage | active job, retained completion/error and last successful file name |
| MSG_MIDI_CLOCK_EVENT | 0x55 | E→D | `MidiClockEventMessage{event, source, tick_seq, esp_delta_us, spp_beats16}` | forwarded MIDI real-time/transport byte; `esp_delta_us` is the ESP-domain **per-clock delta** (batch mean when timestamps coincide; never an absolute timestamp) so the tempo follower can't mix clock domains — `midi-sync-tempo-follower.md` §2/§3 |
| MSG_MIDI_CC | 0x56 | E→D | `MidiCcMessage{cc, value, channel, reserved}` (4 B) | Raw CC; channel 0–15, cc/value 0–127, reserved zero. CC1 drives Track Mod Wheel; CC121 resets supported expression. |
| MSG_MIDI_PRESSURE | 0x8D | E→D | `MidiPressureMessage{value, channel}` (2 B) | Channel pressure 0–127, channel 0–15; drives Track Pressure. |
| MSG_SEQ_CLOCK_OUT | 0x57 | D→E | `SeqClockOutMessage{event, tick_seq, spp_beats16}` | Daisy audio-time Clock/transport to ESP32 DIN/USB output queues; physical timing gate open |
| MSG_VOICE_OP | 0x60 | E→D | InstOpMessage | SFZ/WXV probe/load, modulation slot update, new drum Voice, name, new-copy save, pad assignment/choke, and pad-map readback request; see Voice editor below; protocol 15: `VOICE_OP_FLAG_POOL_SLOT` loads a WXV/SFZ into a chosen or first free Voice Pool slot without a Track |
| MSG_VOICE_STATUS | 0x61 | D→E | `InstStatusMessage{request_id, slot, op, state, flags, error, zone/sample counts, byte totals/progress, current_name[48]}` | preflight result plus total/current-WAV load progress; flags report missing/invalid WAVs and insufficient resident memory |
| MSG_VOICE_ZONE_SYNC | 0x62 | D→E | InstZoneSyncMessage | sixteen-pad map, Voice identity, busy state and retained mutation result |
| MSG_VOICE_PAD_SOUND_OP | 0x65 | E→D | InstPadSoundOpMessage | read one pad or edit its cutoff/amp envelope inheritance |
| MSG_VOICE_PAD_SOUND_SYNC | 0x66 | D→E | InstPadSoundSyncMessage | effective pad settings, sample identity and retained edit result |
| MSG_MIX_OP (Solo) | 0x78 | E→D | `MixOpMessage` | since 2026-09-14 the Sequencer page's Solo sends `MIX_OP_SET_SOLO_MASK` selecting the audible Track; un-solo sends 0 and preserves user mutes |
| MSG_SAMPLE_FILE_OP | 0x89 | E→D | `SampleFileOpMessage` (56 B) | correlated GET/SAVE/COPY for a resident sample; COPY names a new basename in the source directory |
| MSG_SAMPLE_FILE_STATUS | 0x8A | D→E | `SampleFileStatusMessage` (274 B) | busy/active ID, retained completed ID/op/error, progress and completed destination path |
| MSG_SAMPLE_SEAM_REQ | 0x8B | E→D | `SampleSeamRequest` | correlated check/snap with expected edit and content generation; foreground-only, native stereo policy |
| MSG_SAMPLE_SEAM_STATUS | 0x8C | D→E | `SampleSeamStatus` | applied frame, moved/error, separate native-channel raw and effective seam jumps |
| MSG_BANK_OP | 0x82 | E→D | `BankOpMessage` | named Bank new/open/save-copy and Preset-slot readback (`BANK_GET`). Store/Clear copy (4/5), Track recall and preload (6/7) and slot copy/move (9/10) are retired and their values reserved |
| MSG_MIDI_PROGRAM | 0x84 | E→D | `MidiProgramMessage` | raw channel/program; protocol 14: the Daisy points enabled matching Tracks at resident Voice Pool slot `program`, with no card access |
| (0x97/0x98) | — | — | — | reserved: the Bank Select map messages were retired in protocol 14 |
| MSG_USB_STORAGE_OP | 0x9C | E→D | `UsbStorageOpMessage` (175 B) | correlated GET/BROWSE/COPY/CANCEL; source path and media identity, no file payload |
| MSG_USB_STORAGE_STATUS | 0x9D | D→E | `UsbStorageStatusMessage` (706 B) | operation identity, state/error, progress and eight browser entries |
| MSG_BANK_IMPORT | 0x99 | E→D | `BankImportMessage` | protocol 23, extended in 25 (Bank 4.0): copy selected open-Bank **Preset** slots (128-bit selection) with the Voices they name into the Preset Pool and Voice Pool; `BANK_IMPORT_ALL_VOICES` also brings the Bank's other Voices. Add keeps free own Preset numbers then first free (Voices into free Voice slots, never reused); Replace needs `BANK_CONFIRM_REPLACE` and keeps the Presets' identity; `BANK_IMPORT_ALL` (empty selection, confirmed) replaces both pools with the Bank, every Voice included; `destination` places a single Add selection at a chosen empty Preset slot (`BANK_STALE` if it has filled). Outcome in `MSG_BANK_STATUS` with the import ops, `BANK_POOL_FULL`, `BANK_PRESET_FULL` and `BANK_PARTIAL` ([Import](bank-persistence.md#import)) |
| MSG_BANK_EXPORT | 0x9B | E→D | `BankExportMessage` | protocol 25 (Bank 4.0): Save as Bank (empty selection: the whole set, every Preset and every Voice at its slot number) or Export selected (the selected Preset slots and only the Voices they name, counting the rest as left out in the status); never replaces a file; outcome `BANK_EXPORT` in `MSG_BANK_STATUS`, and the new Bank opens ([Save as Bank](bank-persistence.md#save-as-bank-and-export-selected)) |
| MSG_BANK_IMPORT_RESULT | 0x9A | D→E | `BankImportResultMessage` (156 B) | sent once after an accepted import's completion status, and after a size-report refusal; the destination **Preset** slot of each Bank Preset slot (0xFF = not imported), the count of Presets that moved and of Voices copied, the preflight's needed/available sample bytes and new/free sample records (zero if it did not complete) and the Voice and Preset slots needed and free and (protocol 25) the Bank Voices left behind (`voices_skipped`). Informational; a lost reply loses only this report |
| MSG_POOL_PAGE_REQ | 0xB0 | E→D | `PoolPageReqMessage` (8 B) | protocol 14: read Instrument Pool slots page×16 to page×16+15; answered even while jobs run ([Pool slot commands](#voice-pool-slot-commands)) |
| MSG_POOL_PAGE | 0xB1 | D→E | `PoolPageMessage` (588 B) | those 16 slots (id, revision, Track mask, mode, zone count, name), the occupied count and a whole-Pool generation |
| MSG_POOL_OP | 0xB2 | E→D | `PoolOpMessage` (48 B) | identity- and revision-checked Duplicate/Copy here, Move (swap), Rename, Remove and New by Pool slot; Assign and Unassign are retired in protocol 21 (ids reserved, rejected) |
| MSG_POOL_STATUS | 0xB3 | D→E | `PoolStatusMessage` (20 B) | retained outcome of the last Pool command: resulting sound and slot, changed Tracks, generation |
| MSG_PRESET_PAGE_REQ | 0xB4 | E→D | `PresetPageReqMessage` (8 B) | protocol 21: read Preset Pool slots page×16 to page×16+15; answered even while jobs run ([Preset Pool protocol](#preset-pool-protocol-21)) |
| MSG_PRESET_PAGE | 0xB5 | D→E | `PresetPageMessage` (588 B) | those 16 slots (id, revision, Track mask, type, ref count, name), the occupied count and a whole-pool generation |
| MSG_PRESET_OP | 0xB6 | E→D | `PresetOpMessage` (52 B) | identity- and revision-checked Assign, Unassign, Duplicate, Rename, Remove and New (empty, or from a Voice, optionally bound to a Track) by Preset slot |
| MSG_PRESET_STATUS | 0xB7 | D→E | `PresetStatusMessage` (20 B) | retained outcome of the last Preset command: resulting Preset and slot, changed Tracks, generation |
| MSG_PRESET_EDIT_OP | 0xB8 | E→D | `PresetEditOpMessage` (44 B) | Get, set (or append) one whole ref row, remove a ref row, set master volume / transpose / effect send, set type; identity- and revision-checked |
| MSG_PRESET_EDIT_SYNC | 0xB9 | D→E | `PresetEditSyncMessage` (180 B) | the whole Preset after the edit (name, type, globals, up to eight ref rows) with the outcome |
| MSG_BANK_STATUS | 0x83 | D→E | `BankStatusMessage` (80 B) | revisioned stable Preset slot readback (name, type, reference count), the open Bank's Preset and Voice counts, the Voices the last Save as Bank left out, storage availability and retained completion |
| MSG_ALLOC_OP | 0x86 | E→D | `AllocationOpMessage` (16 B) | revision-checked GET/SET/APPLY/REVERT for Voice default or Track override |
| MSG_ALLOC_SYNC | 0x87 | D→E | `AllocationSyncMessage` (27 B) | correlated policy pair, inheritance, dirty, loaded and retained outcome |
| MSG_VOICE_EDIT_OP | 0x80 | E→D | `InstEditOpMessage` | Track Voice sound snapshot, filter/amp edit, Apply or Revert; retains one backend undo point |
| MSG_VOICE_EDIT_SYNC | 0x81 | D→E | `InstEditSyncMessage` | authoritative audible sound values, revision, busy/error, completion and undo-dirty state |
| MSG_TRACK_OP | 0x63 | E→D | `TrackOpMessage{op, track, value}` | one Track setting (`track-and-patch-model.md` §2.1), idempotent like `MSG_MIX_OP`. `TRACK_OP_SET_MIDI_IN` (`value` = `TrackMidiIn`: 0 Omni, 1..16 that channel **as displayed**, 0xFF Off), `TRACK_OP_SET_POLY_LIMIT` (0 = none, else ≤ `WAVEX_NUM_VOICE_INSTANCES`), `TRACK_OP_SET_PRIORITY`, `TRACK_OP_SET_PROGRAM_CHANGE` (0/1). `midi_in` routes notes and enabled Program Changes; polyphony/priority remain inert legacy metadata; `MSG_ALLOC_OP` owns runtime allocation settings. An out-of-range track or value is rejected and logged, not clamped |
| MSG_MIX_OP | 0x78 | E→D | `MixOpMessage{op, track, value}` | one mixer control change. `value` is op-dependent: gain/master are **centi-dB above the −60 dB floor** (0 = silence, 6000 = 0 dB, 6600 = +6 dB); pan reuses PARAM_PAN's convention (0 left, 32768 centre, 65535 right); `SET_MUTE_MASK` changes user mutes; `SET_SOLO_MASK` (op 0x08) selects audible Tracks without changing those mutes, with zero disabling Solo. Conversions live in `WaveX::Mix` (`shared/audio/track_mix.hpp`) so both ends use one implementation |
| MSG_SCENE_OP | 0x7A | E→D | `SceneOpMessage` (30 B) | GET/STORE/RECALL/CLEAR reach the Daisy Project session; RECALL reports queued status until callback acknowledgement |
| MSG_SCENE_STATUS | 0x7D | D→E | `SceneStatusMessage` (210 B) | correlated retained result and eight-slot name snapshot; frontend validates and polls the retained snapshot |
| MSG_MIX_STATE_REQ | 0x7B | E→D | `MixStateRequest` | correlated mixer read; nonzero request id and Track 0–15, or 0xFF for master gain |
| MSG_MIX_STATE | 0x7C | D→E | `MixStateMessage` | matching identity, validity, gain/pan in existing mixer wire units and mute target; foreground accepted state, applied through the existing block-boundary handoff; no ramp telemetry; master replies use pan=32768 and mute=0 |
| MSG_MIX_METERS | 0x79 | D→E | `MixMetersMessage{peak[16]}` | strongest post-strip voice peak on either side (pre-master), log-mapped by `Mix::PeakToMeterByte` with 0 reserved for true silence. 40 ms peak-hold windows; only while subscribed. `SUB_METERS` renews a three-second lease, `UNSUB_METERS` ends it; master stereo meters stay on MSG_METER_PUSH |
| MSG_ERROR | 0xFF | both | `ErrorMessage{code, msg[48]}` | error report |

## 4. Conventions & invariants

1. **All payload structs are `__attribute__((packed))` and fixed-layout.** Never reorder fields; append only, or bump `PROTOCOL_VERSION`.
2. **Every payload struct has a named constructor** (`Type(field1, field2, ...)`) plus a zero-initializing default constructor, and no other constructors — this makes the type a non-aggregate, so `Type x = {a, b, c};` / designated-initializer construction is a **compile error**, not just a style rule (field-order bugs have bitten before — found in the 2026-06-26 external architecture assessment). Build with the named constructor (`Type x(a, b, c);`); reserved/padding fields are not constructor parameters and are always zeroed internally. `SampleMemStatusMessage` additionally has `AddEntry()` for bounds-checked appends to its fixed `entries[]` array. When adding a new field, update the constructor's parameter list (and every call site the compiler then flags) in the same commit. **One deliberate exception:** `DiagPushMessage` has only the zeroing default constructor. The named constructor exists to force call sites to be re-checked when a field moves; with ~40 telemetry fields filled one at a time by a collector, a 40-argument constructor would be unreadable and would not achieve that. Its fields are assigned by name instead, which fails loudly on a rename and is immune to reordering — and its round-trip test sets every field to a distinct value so a swap of two same-width neighbours is caught.
3. **String fields** are fixed-size, null-terminated, `FILE_NAME_MAX=48`, `BROWSE_PATH_MAX=256` (path response uses 200).
4. **Flow control**: packet statistics (per-type counters, CRC error counts) are tracked on both sides; NACK triggers resend; Daisy retries a failed DMA frame for up to 1 s after the first reported failure. A receive error cannot release the TX buffer. If transmit completion is missing after the frame wire time plus margin, foreground recovery disables TX DMA and waits across pumps for the stream to stop before allowing a retry. A stream that stays enabled keeps the queue paused.
5. **Nothing latency-critical rides the link**: audio never crosses it; note events do (from MIDI on the ESP32), so keep the note path under 5 ms end-to-end — this bounds acceptable polling cadence.

## 5. Planned extensions (design first, then implement — see roadmap)

Message-ID blocks are reserved: 0x50–0x5F for sequencer/clock/arp, 0x60–0x6F
for instruments/tuning, 0x70–0x7F for recording/mix/scenes, 0x80–0x81 for
the retained Voice sound edit extension, 0x82–0x85 for Bank operations and Program Change, 0x86–0x87 for allocation policy, 0x89–0x8A for standalone sample files, 0x8E–0x8F for arp, 0x90–0x91 for global LFO and 0x92 for lock eviction, 0xA0–0xAF for render jobs and 0xB0–0xB3 for Voice Pool slots.
Do not assign a new ID outside these blocks without updating this document and
`protocol.h`.

- **Phase 2 (sequencer)**: pattern-edit ops, transport control, playhead/step feedback (coalesced), MIDI clock in/out (`midi-sync-tempo-follower.md`). Kit management is subsumed by instrument ops (`voice-model.md` §8; 0x54 stays reserved-unused).
- **Phase 2.5:** recording, arp and global LFO are implemented below. Zone, mixer and Voice matrix editing are live. `SRC_MODWHEEL`/`SRC_AFTERTOUCH` receive Track-routed CC1/channel pressure through foreground-to-callback snapshots.
- **Phase 4 (offline editing)**: render-job submit/progress/cancel (0xA0–0xA3), sidecar marker sync.
- **Phase 5**: Scene Song references/macros and tuning protocol allocation.
- Consider a generational "capabilities" handshake at boot (versions on both sides) before the first extension ships.

## Waveform transfer scheduling (as-built)

The wire envelope uses signed 8-bit min/max per channel; it is a visual summary,
not PCM or a bitmap. Keeping both extremes preserves transients and separate
channel levels without cancellation. The source audio remains unchanged.
Request identity remains the sample, content generation and frame window; marker/gain edits do not invalidate the underlying PCM cache.

Protocol 4 uses the former reserved header byte as an explicit encoding tag.
Both firmware images must be updated together: encoding 0 (the previous 16-bit
layout) and unknown encodings are rejected. The canonical codec is
EnvelopeColumn8 in protocol.h. Its 256 levels include exact silence and both
signed full-scale endpoints. Minima round down and maxima round up; exhaustive
host tests bound each endpoint's error to 258 units on the 16-bit display
scale. Quantization runs once per completed column, outside the audio callback.

The ESP32 router validates the encoding, counts and payload before expanding
a chunk into at most 512 bytes of stack scratch. Its synchronous listener copies
those values into the existing receive staging; the UI cache and renderer keep
their signed 16-bit coordinate scale, without gaining additional precision.
No allocation or LVGL work is added to the receive path. At 1,140 stereo columns,
the amplitude payload is 4,560 bytes, and headers/framing bring the transfer to
5,244 bytes in 18 packets with protocol 11. Cache-tier rounding can still request extra columns;
8-bit encoding does not change the horizontal cache/request policy.

EnvelopeScan (firmware/daisy/src/audio/envelope_scan.hpp) owns a partial-column
cursor and one retained packet on the Daisy main loop. Each pump reads at most
24,576 source PCM values, including both reads for summed stereo. Column scans
can yield mid-column, and completed columns accumulate across pump calls until
a packet is full or the run ends. TX backpressure retains the packet without
rescanning. Sample unload/replacement cancels the job; the engine revalidates
the sample and generation before each scan or send.

Envelope packets carry at most 256 data bytes. They are admitted only to an
idle UART TX queue, including the DMA-active frame. This leaves queue slots for
normal replies and prevents a backlog of waveform packets. One already-admitted
frame cannot be preempted: its maximum serialization time is 1.47 ms at the
current link rate, excluding main-loop scheduling and unrelated traffic.
The scan runs after streaming refill and does no SD I/O, allocation, interrupt
masking or blocking TX. Incoming controls use the independent RX direction.

The frontend rounds requests to a cache-tier grid. When only the last bin
extends beyond EOF, the backend preserves those requested bin boundaries and
clips the last bin, while the response header reports the actual EOF. Spreading
the EOF-clamped span evenly over every bin would shift transients into the wrong
cache columns. Arbitrary requests extending by more than a final bin retain
the bounded, evenly divided clamped-window behavior.

The ESP32 still assembles a complete run under the existing receive-state
handoff before the UI commits it. It immediately renders cached data on window
changes; only missing-data requests wait for the settle. A complete finer-tier
run satisfies a coarser view without another scan or transfer.

Host regression: an 8,000,000-frame stereo run at 1,280 columns takes 20 packets
and 5,880 framed bytes with protocol 11. The earlier per-pump packet flush
used 640 packets and 29,440 bytes with the old header. This is a byte-count comparison, not measured hardware
latency. Small scans can use more framing bytes with the smaller packets.
Bench acceptance remains concurrent streamed playback, control bursts, repeated
sample/window changes, UART queue statistics and a zero-underrun soak.


## Sequencer page readback

MSG_SEQ_PATTERN_SYNC now has directional payloads defined in protocol.h:
the frontend requests one Track and one aligned 16-step window with a nonzero
request id; the backend echoes that id with the complete pending-pattern page,
global groove/transport settings and all four locks per step. Invalid windows
return valid = 0. Runtime sample ids and Voice bindings are absent:
Patterns own steps, and Tracks retain their Voices.

Clients keep one page request outstanding, reject stale request ids and retry
a timed-out read rather than replaying non-idempotent edits. Callback-owned
readback is published as one immutable value to the main loop; serialization
and UART transmission remain foreground work. Multiple reads in one callback
may coalesce to the newest request.

SEQ_TRANSPORT_CONFIGURE updates tempo/mode without restarting playback.
SEQ_OP_CLEAR_TRACK clears every step and lock in one row while preserving its
mute setting. The wire shapes, sizes and bounds are centralized in
firmware/shared/spi_protocol/protocol.h.


## Voice editor (introduced in protocol 5, extended in protocol 9)

InstOpMessage appends explicit pad_index, pad_choke and pad_sample_id fields.
Both images must use the current `PROTOCOL_VERSION` in `protocol.h`. Existing probe/load/modulation fields retain
their meanings. The central enums and packed structs in protocol.h define
the wire layout.

NEW creates an empty drum Voice after its Track's stop acknowledgement;
SET_PAD_SAMPLE assigns a resident Pool id to a fixed pad, sets its choke group
(0 off, 1-15), or clears it when the id is zero. Pad indices 0-15 map to the
General MIDI drum notes `VOICE_PAD_FIRST_NOTE` + index (pad 1 is the GM kick);
the pad index stays a plain 0-15 so a later pad-bank bit cannot collide with
it. Protocol 18 moved the base from the former 60-based layout. Imported key/velocity maps outside that shape are read-only here.
SET_NAME changes the in-memory name. SAVE writes a new WXV copy using path as
the filename stem. NEW, SET_NAME and SAVE accept 1-23 ASCII letters, digits,
spaces, hyphens and underscores, without leading/trailing spaces.

`flags` (`InstOpFlags`) occupies the low byte of what was a zero `reserved`
word, so the layout and `PROTOCOL_VERSION` are unchanged and an older frontend
still asks for a plain save. SAVE accepts `VOICE_OP_FLAG_WITH_SAMPLES` ("Save
with samples", `track-and-patch-model.md` §3.3) and SFZ_LOAD accepts
`VOICE_OP_FLAG_POOL_SLOT`; any other flag, or a flag on another op, returns
BAD_FILE. A copy runs one io-buffer chunk per main loop pass and reports only
its completed id/error, like a plain save; the Track keeps playing.

Protocol 15 adds `VOICE_OP_FLAG_POOL_SLOT` for SFZ_LOAD: the load creates
an unassigned sound in a chosen empty Voice Pool slot (0–127) or
at the lowest free slot when `POOL_FIRST_FREE` is passed, without stopping,
binding or changing any Track. An occupied slot is refused with
`VOICE_ERROR_EXISTS`, an out-of-range slot with `VOICE_ERROR_BAD_FILE`,
a full Pool with `VOICE_ERROR_NO_MEMORY`. Status replies echo the requested
slot; `VOICE_STATUS_LOAD_COMPLETE` carries the Pool slot actually used.

GET_PAD_MAP returns MSG_VOICE_ZONE_SYNC. Each response echoes the read id and
retains the Track's completed mutation id/error, so retrying a read cannot
mistake a lost or failed mutation for success. Repeated completed mutation
ids return their outcome without repeating the mutation. Main-loop replies
are retained on a full UART queue. The UI never changes LVGL objects on RX.

Protocol 9 appends `tags` and `revision` to InstOpMessage and InstZoneSyncMessage.
SET_TAGS requires a loaded Voice and matching nonzero revision. Success
updates only metadata and increments the shared map revision; stale requests
return BAD_FILE. GET_PAD_MAP supplies authoritative tags/revision and the retained
mutation result. Both images must be updated together. WXV HEAD is unchanged.

The bounded debug MSG payload now accommodates the 512-byte packet class's
payload, including these extended requests.

## Per-pad sound editing (additive to protocol 6)

MSG_VOICE_PAD_SOUND_OP and MSG_VOICE_PAD_SOUND_SYNC carry the types and bounds
defined in `firmware/shared/spi_protocol/protocol.h`. No existing payload or
WXV layout changes. GET returns effective cutoff, amp attack/decay/sustain,
inheritance state and sample identity. Mutations require a populated fixed
drum pad and its current sample id; invalid, stale and busy edits return a
retained error without changing the Voice. Protocol 19 adds
`PAD_SOUND_LIMIT` (0 to 8), `PAD_SOUND_STEAL` (0 to 8) and `PAD_SOUND_PROTECT`
(0 or 1) to the op, and appends pad limit, steal group and protect bytes to the
sync reply (27 bytes); out-of-range values are invalid. These edit the zone's
allocation fields, not a sound override: they leave the override flag alone and
INHERIT keeps them. INHERIT clears the zone's
shared filter/envelope override flag. Editing the first field copies the
Voice defaults into the zone before changing that field, preserving
untouched floating-point values.

The Daisy foreground owns these edits and republishes only the affected
Track's prepared voice map. No sample allocation, retirement or voice-stop
barrier is needed. Edits apply to subsequent hits. Sounding overridden voices
keep their cutoff and amp envelope when Voice controls move; resonance
continues to follow the Voice. Release is not exposed for one-shot pads,
which ignore note-off.

The UI consumes synchronized snapshots under its normal LVGL lock, retains
coalesced desired values while one mutation is pending, and retries GET to
recover a dropped completion. Timed-out edits return to authoritative
readback. The Pad Sound page is reached from Pad Map's shifted Sound key;
Save copy on Pad Map persists the existing zone fields in WXV.

## Track Voice sound preview and undo

Allocation operations share the Voice edit revision. Scope 0 edits the
sound default and its common sound undo point; scope 1 edits the independent
Track override/undo point. Both validate mode 0/1, limit 0–8 and stealing 0–2;
inheritance is allowed only at Track scope. GET is read-only. Completed IDs
are retained per Track/scope; stale revisions cannot consume later undo state.
Successful edits publish an immutable prepared map at the callback boundary.
Legacy `TRACK_OP_SET_POLY_LIMIT`/priority values remain metadata and do not
compete with the explicit allocation contract. See
[allocation ownership and legacy rules](project-menu-and-voice-model.md#voice-and-kit-allocation-policy).

`MSG_VOICE_EDIT_OP` (0x80) and `MSG_VOICE_EDIT_SYNC` (0x81) extend the exhausted
Voice message range with typed filter and amp edits plus GET, Apply and
Revert. The backend keeps one `InstrumentSoundUndo` point per Track for sound
controls only: filter cutoff/resonance and Voice amp trim gain/pan. It
does not include PCM references, key maps, zones or names. The first edit
captures the baseline; subsequent edits preview automatically, while Apply
commits the current audible values and Revert restores the baseline. A
successful WXV save also commits the audible working values; a failed save
leaves the undo point intact. Switching pages or Tracks retains it, while
replacing the Instrument clears it.

The frontend coalesces edits and uses the common Edited marker/actions. Page
navigation waits for an outstanding delivery, not for Apply/Revert, so the
working sound remains audible while the user moves among Osc, Env, Mod, Filter
and Amp. Held-note updates use the bounded live handoff described in
`voice-model.md`; map/sample assignment and Instrument replacement retain
their stop/next-note boundaries.

The matrix destination id `VOICE_MOD_RESONANCE` is 5; ids 0–4 remain unchanged
and the oscillator pitch destination uses id 6 (`OSC1_PITCH`). Protocol 16
retires ids 7 (Osc 2 pitch) and 8 (Osc mix): they are never renumbered, and
`IsValidInstModSlot` rejects them. IDs 9–10 are `LFO1_RATE` and `LFO2_RATE`;
the destination count is 11 and higher IDs remain unsupported. The existing revisioned
Voice matrix snapshot and 34-byte request/112-byte sync payloads are
unchanged. Resonance routes use a signed normalized offset, sum before
clamping to `[-1, 1]`, and apply to the base value before the filter's
`[0, 1]` clamp. This reuses the existing matrix preview, Apply/Revert and WXV
save path. The oscillator pitch route composes with the common pitch scale
and applies only to a voice playing the Voice's oscillator; full-depth
source 1 spans ±2 semitones. LFO rates span ±4 octaves with a
one-block causal delay, as specified in [the modulation design](param-locks-and-modulation.md).
Sync/FM remain separate work.

The filter edit group supports four Voice-owned modes: `LP` (0), `HP`
(1), `BP` (2) and `Notch` (3). `VOICE_EDIT_FILTER_SETTINGS` (op 5) carries
cutoff, resonance and the mode in the former reserved byte at offset 10;
that byte is zero for every other edit op. The sync message returns the mode
in its former reserved byte at offset 17, with the remaining reserved bytes
zero. The packed payload sizes were 28 bytes for the edit request and 36
bytes for sync until the slope/drive growth described below. Modes outside 0–3 and nonzero reserved fields are rejected;
legacy filter edits preserve the current mode.

The same op also carries the Voice's filter **topology**, which
implementation renders that mode: `SVF` (0, the first-party 12/24 dB
state-variable filter) or `LADDER` (1, the first-party zero-delay-feedback
four-pole ladder). Values 2 and 3 carried two Huovilainen ladders for one
day (2026-09-14) and are retired, not reused. It
occupies the edit request's byte at offset 11 and the sync message's byte at
offset 18, both formerly reserved; the sync message's last byte at offset 19
stays reserved and zero. Topologies at or above
`VOICE_FILTER_TOPOLOGY_COUNT` are rejected, and like the mode the byte must
be zero for every op other than 5, so a legacy filter edit preserves the
current topology. Zones never override it.

Since 2026-09-14 op 5 also carries the Voice's filter **slope**
(`VOICE_FILTER_SLOPE_12` = 0 or `VOICE_FILTER_SLOPE_24` = 1) and **drive**
(float 0..1: the SVF's soft-clip amount, the ladder's input drive). They
follow the 16-byte sound block: the edit request grew from 28 to 36 bytes
(slope at offset 28, three reserved zero bytes, drive at 32) and the sync
message from 36 to 44 bytes (slope at 36, three reserved bytes, drive at
40). Like mode and topology they must be zero for every op other than 5.
Both are Voice-owned and applied by whichever topology renders the
voice; the former engine-wide `WAVEX-FILTER` bench switch is gone. The
`.wxv` FILT chunk is 23 bytes (topology at 17, slope at 18, drive at 19);
17- and 18-byte chunks from earlier files load with the defaults `SVF`,
12 dB and no drive.

Because this changes the meaning of formerly reserved bytes, the frontend
and Daisy images must be deployed as a pair. A peer that does not understand
op 5 or the returned mode and topology bytes is not a compatible
mixed-version endpoint; the reserved byte remains zero for all other
operations.

## Per-step notes (protocol 6, replaced in protocol 20)

Protocol 20 removed `SEQ_OP_SET_STEP_NOTE` and the `SeqStepState` note byte
(see [Kit steps](#kit-steps-protocol-20)). The historical text follows:
SEQ_OP_SET_STEP_NOTE sets arg_u8 to a MIDI note 0-127, independently of
step on/off and velocity. Out-of-range notes are rejected. SeqStepState used
its former reserved byte for note (default `VOICE_PAD_FIRST_NOTE`, the first
kit pad), preserving the page's byte
size. Both MCUs must use protocol 6: a protocol-5 page's reserved zero is
not a valid substitute for a protocol-6 step's default note.

Daisy resolves prepared zone keys against the scheduled note and velocity,
including layer selection and crossfade weights. Retriggers preserve the
primary hit's note and velocity. This is one note per drum-shaped step,
not the separate melodic single-step payload (`MSG_SEQ_NOTES`).


### Pattern file operations

`SeqFileOpMessage` and `SeqFileStatusMessage` in `protocol.h` define the
32-byte request and 40-byte response. GET is read-only; SAVE_COPY, LOAD and
NEW are mutations. Nonzero request IDs correlate replies. GET returns the
last mutation's completion independently of its own read ID; a duplicate
active or most recently completed mutation is not replayed. The UI never
automatically replays a timed-out mutation.

File names are bounded, terminated path components, not arbitrary paths.
LOAD/NEW replace the working pattern after confirmation; tempo and Track
instruments are not file-owned. Busy, invalid name, missing/duplicate file,
I/O, invalid format, insufficient space and capture-busy errors are explicit. See
[sequencer.md](sequencer.md#pattern-files-as-built) for storage and handoff
behavior. These additive messages keep protocol version 6; both updated
MCUs are needed for the new page. The arpeggiator uses 0x8E/0x8F; 0x58 belongs to Song operations.

### Card maintenance

`CardOpMessage` and `CardStateMessage` in `protocol.h` are the authoritative
payload definitions (12-byte request, 16-byte response). These additive
messages retain protocol 6 and require both updated firmware images.
Nonzero request IDs correlate replies; reserved bytes must be zero. The
frontend stores a complete response snapshot outside LVGL and the Storage
page consumes it on its UI timer.

GET only reads state. PREPARE_FORMAT arms a token; CONFIRM_FORMAT must echo
that token within 60 seconds on the same observed card generation. CANCEL
disarms it. The page only exposes **Erase all data** after its own explicit
PREPARE receives the matching token, alongside **ALL CARD DATA WILL BE LOST**
and Cancel. Unsolicited or stale confirmation cannot arm the page. While the
format is accepted/running, mutations are ignored; the last completion ID
prevents replay of the same confirmation. GET retains that completion ID
separately from its read ID, and reconnect polling never sends CONFIRM again.

The Daisy retains pending responses under TX backpressure, leaves a short
foreground interval after acceptance, then rechecks storage ownership and
stops playback before formatting. During maintenance, the dispatcher admits
only card status/control and heartbeat messages. Errors distinguish busy,
missing card, invalid/expired confirmation, unsafe audio stop and I/O failure.
An I/O failure may mean the card was already erased or only partly initialized;
only DONE means format, remount and directory creation all succeeded. Firmware
reboot loses the retained result; the page reports an unknown result when its
confirmed ID is no longer present. See [architecture](../architecture.md#card-saves-and-formatting-as-built)
for foreground timing and resident-sample behavior.

**Clean up card** (`CardCleanupOpMessage`, 12 bytes; `CardCleanupStateMessage`, 28 bytes; additive, protocol 26) removes what interrupted saves leave where the mount-time recovery pass does not look. Mount recovery owns Project transaction markers. Other save temporaries are matched anywhere on the card, and partial WAVs (no RIFF/WAVE header, or a data chunk longer than the file) are matched only in the folders WaveX writes WAVs into (samples, recordings, edits, and a Bank's `banks/<name>/` and its `samples/`), and a deleted WAV's `.wxs` sidecar goes with it. `.old` backups are left to mount recovery. SCAN walks the card one directory entry per main-loop pass and, when it finds anything, answers CONFIRMATION with the counts and a token (the SCAN's request ID). A scan that finds nothing answers DONE. CONFIRM must echo that token within 60 seconds on the same card generation, and walks the card again under the same rules, deleting. CANCEL disarms the token and also stops a running walk. GET only reads. Either walk is admitted only while no other storage job runs, and holds its own storage owner bit, so every other storage admission is refused until it ends. Unlike a format, the link stays open and playback continues; the browser audition stream is closed when a CONFIRM is accepted. Errors reuse `CardError` (busy, missing card, invalid/expired confirmation, I/O).

Save admission adds `VOICE_ERROR_NO_SPACE` and `SEQ_FILE_NO_SPACE`; query
failure remains an I/O error. CV calibration saves are deferred to the main loop until no storage job owns
the card; the follow-up `MSG_CV_CAL_RESP` reports `kCvCalRespSaved` or
`kCvCalRespSaveFailed` (no-space and I/O failures both read as failed).

## Track page readback (additive to protocol 6)

The Track page requests the selected Track through MSG_TRACK_STATE_REQ and
consumes MSG_TRACK_STATE, using the shared TrackStateRequest/TrackStateMessage
definitions in `firmware/shared/spi_protocol/protocol.h`. A nonzero request id
and Track identity distinguish current replies from old selections. The Daisy
foreground snapshots the binding and routing fields and retains a reply when
the UART queue is full. No callback work is added.

MIDI input edits use the existing MSG_TRACK_OP, followed by authoritative
readback. Values are validated before narrowing to the engine's byte fields;
wide values cannot wrap into another channel. The UI offers Omni, 1-16 and Off.
Track setup exposes Program Change enable/disable through the same
request/readback path. Polyphony/priority remain stored for their later engine
stage.

### Filtered browser requests (as built, 2026-09-11)

MSG_BROWSE_REQ retains its legacy start-index byte and NUL-terminated directory
path. An optional final BrowseFilter byte selects samples, instruments or an
Voice tag category;
omitting it lists all supported files. The values and bounded encoder/decoder
live in protocol.h. Directories remain visible, and the Daisy applies filtering
before counting and pagination. Sample listings contain WAV; Voice listings
contain WXV and SFZ, case-insensitively. Empty, unterminated, overlong or malformed
requests are rejected without accessing a silently shortened path.
Protocol 10 raises the listing limit to 500 entries, including the parent entry.
The correlated payload version 2 uses 16-bit start cursors in both directions.
The frontend retains one 20-entry page; the Daisy index cache retains the bounded
listing so index-based audition resolves the same entries. The Banks filter
selects `.wxb` files; the Projects and Patterns filters select `.wxp` and
`.wxpat` files (case-insensitive, exact extension). The three saved-file
filters (Banks, Projects, Patterns) list files only: directories, including a
Project's same-named sounds folder, are dropped before counting so they cannot
use the 500-entry budget. The two new values follow Banks in `BrowseFilter`;
no compatibility shim is kept for a Daisy that predates them. Legacy requests retain their
8-bit cursor and cannot address starts above 255. Both MCUs must be updated.
Protocol 9 adds the eight Voice category filters. Metadata scanning keeps
folders and matching WXV entries from the bounded cache, then paginates the
compacted snapshot. SFZ and unreadable/malformed WXV are excluded from tagged
listings. Small foreground reads yield between steps and pause during streaming
or other storage jobs; the UI keeps filter changes disabled while awaiting a list.
The live frontend uses correlated `MSG_BROWSE_PAGE_REQ` requests. Each page has
at most three attempts, spaced by a 1.5-second deadline, including failed queue
admissions. Retries use fresh IDs; late replies cannot satisfy them. Exhaustion
invalidates the partial listing and offers explicit Retry. Navigation and storage
loss cancel retry state. This read-only recovery does not replay mutations.
Shifted Previous 20 / Next 20 controls navigate Sample and Voice listings.
The Banks grid's Open presents saved Banks (NAV_B pages the list). A selected
Bank waits for fresh Bank status; a failed or expired read does not replay it.

### Keyboard Key Map (as built, 2026-09-11)

The centralized Key Map request/snapshot records in protocol.h carry all 32
stable zone slots, inclusive key and velocity ranges, root notes and pool sample
ids. A per-Track revision plus the expected sample id guards each mutation;
replacing the Instrument invalidates edits even when its sample ids are reused.
Range changes are atomic and affect newly prepared triggers. Sample assignment
or clearing waits for the target Track's voice-stop acknowledgement, rechecks
the revision, then updates pool references. Other Tracks keep their references.

Read requests retain the last completed editor request id and error, so a lost
reply cannot turn an unconfirmed mutation into success. New keyboard Voices
use the additive VOICE_OP_NEW_KEYBOARD operation; naming and WXV save copies use
the existing Voice operations. Host round-trip, dispatch, stale revision,
pool ownership and sparse WXV tests cover the contract.

### Parameter-lock editing

The existing MSG_SEQ_PATTERN_OP/MSG_SEQ_PATTERN_SYNC messages carry four locks
per step. SET_PARAM_LOCK retains its by-parameter update/oldest-eviction policy.
CLEAR_PARAM_LOCK removes a single parameter. SET_PARAM_LOCK_SLOT atomically
replaces one slot, rejects unsupported or duplicate ids, and accepts parameter
zero to clear it. Field assignments and stable ids live in
[protocol.h](../../firmware/shared/spi_protocol/protocol.h). Full pattern readback
acknowledges accepted edits; no optimistic UI value becomes the pattern authority.

## Oscillator settings and readback

Protocol 16: a Voice has one oscillator, so the oscillator index is gone
from `InstOscOpMessage` / `InstOscSyncMessage`, along with `InstOscSettings::mix`,
the sync `type` byte and `VOICE_OSC_COPY_EMPTY`. The request is now 19 B and the
snapshot 26 B (`protocol.h` holds the exact layouts). Operations are GET, SET and
`VOICE_OSC_SET_PLAYBACK`; the playback choice rides in the request's `playback`
byte, which must be zero for the other operations.
`VOICE_OSC_SET_PLAYBACK` selects an `Audio::Playback` choice, including Mirage DOC32
EII (3, 2026-12-12) and DSS-1 at 12, 10, 8, 7 or 6 bits (4–8, 2026-12-12),
independently of sample preparation. It is a next-note setting.
Requests use the same revision, duplicate detection and sound Revert lifecycle.
SET updates level, coarse/fine tuning, key tracking and Mono (validated 0/1,
default 0). Mono applies to new notes only so held voices retain their channel
reservation. Reads return the authoritative values, map occupancy,
Voice revision and retained mutation outcome. Mutations require that
revision; a stale edit or busy loader is rejected. These operations change
future triggers through the immutable prepared-map handoff.
The ESP32 consumes complete synchronized snapshots for the Osc editor.
SET accepts the same level and signed tuning ranges as saved WXV settings;
unrelated edits preserve untouched fields exactly. These operations do not
implement per-oscillator stereo pan or Bank recall.

## Key Map addressing

Protocol 16 removes the oscillator byte from InstKeyMapOpMessage (now 20 B); every
request addresses the Voice's single map. Each read request ID is scoped to
the Track. A page change creates a new request identity, so an old map cannot
replace the current selection. Mutations use the Instrument revision and keep
the existing expected-sample and voice-stop checks.

## Voice envelopes and modulation matrix

InstModOpMessage / InstModSyncMessage provide GET, SET_ENV and SET_SLOT.
The centralized schema in protocol.h defines the complete envelope and
eight-slot snapshot. Every mutation carries the Voice revision and
retains its completion id/error for polling and duplicate delivery.
Envelope values use seconds and linear sustain; matrix depth is signed,
with existing source/destination/curve numbering retained. Env 1 and Env 3
append source ids without changing the original Env 2 source. GET never
changes a Track; malformed, busy or stale edits are rejected.

## Voice LFO snapshots

`MSG_VOICE_LFO_OP` (0x6E) and `MSG_VOICE_LFO_SYNC` (0x6F) provide typed,
revisioned GET/SET snapshots for the two Voice-owned per-voice LFOs.
The request identifies the Track and LFO index and carries the expected
Voice revision for mutations; the retained completion id and error status
make duplicate delivery and timeout recovery observable without retrying a
blind edit. Snapshots carry waveform, rate mode/value, sync division,
retrigger, pitch-follow, delay and fade. Runtime Hz values clamp to 0.01–100
(the storage/wire domain retains 0–1000). Sync divisions span 1/16 through
4 bars including the append-only 3/16 selector; identities are centralized in
`audio/lfo_config.hpp`. Pitch-follow is meaningful only for
Hz mode. Source id 5 remains retired and reads zero, while source ids 6 and 17
identify voice LFO 1 and 2.

The Daisy backend evaluates both LFOs from a Q32 free-running frame/beat epoch
and retains them in WXV. This transport is host-tested and covered by a
two-board save/reload check. The ESP32 LFO touch tab and live audition
Apply/Revert flow are not yet connected; the typed messages therefore expose
the backend foundation rather than a completed panel workflow.

### Project transactions

`MSG_PROJECT_OP` / `MSG_PROJECT_STATUS` use the centralized Project operation,
status and error definitions in `firmware/shared/spi_protocol/protocol.h`.
GET reads retained state; SAVE_COPY, SAVE, LOAD and NEW carry nonzero request IDs.
Active/completed IDs, progress, failure Track and the last successful name let
the frontend distinguish a long operation from an unconfirmed completion.
Readback never repeats an operation.

**Protocol 25 (Stage 7c, Project 4.0).** `PROJECT_SAVE` (4) overwrites the Project the
session is: its `name` must equal the status `name`, else `PROJECT_BAD_NAME`;
`PROJECT_SAVE_COPY` (1) still saves under a new name and never overwrites. The op's
first reserved byte became `flags` with one bit, `PROJECT_DISCARD_CHANGES`: a Load or
New that would lose unsaved work is refused with `PROJECT_UNSAVED` (12) unless it
carries the bit. The status's reserved word became `dirty` (bit 0
`PROJECT_DIRTY_SOUNDS`, bit 1 `PROJECT_DIRTY_SEQUENCE`) plus one reserved byte; it is
refreshed on every request and periodically, and pushed when it changes. New errors:
`PROJECT_SOUNDS_MISSING` (13, the folder has no sounds Bank), `PROJECT_SOUNDS_REFUSED`
(14, the Bank is damaged or older than 4.0) and `PROJECT_PARTIAL` (15, the sounds were
replaced but some Voices or sample edits could not be restored). Both messages keep
their sizes (32 and 44 bytes). The frontend's Save / Discard / Cancel rule is
`firmware/shared/spi_protocol/project_flow.hpp`. See [Project persistence](project-persistence.md)
for lease, stop acknowledgement, commit and failure semantics. Round-trip tests
cover every operation/error and reject malformed status bounds.

**Protocol 26 (Stage 8a, Clear all sounds).** `PROJECT_CLEAR_SOUNDS` (5) empties the
Voice Pool and the Preset Pool and unbinds every Track. The name is ignored. It runs
synchronously in the foreground (no card access): every Track stops through the usual
audio-stop boundary, the pools are emptied, the empty voice maps and Track bindings are
republished. No sample is unloaded; the samples lose their Voice owners and so become
unloadable, and Unload stays an explicit command. The reply is the usual
`MSG_PROJECT_STATUS` (`completed_op` 5, `error`, and `dirty`, which then shows the sounds
as changed since the last save). Refusals change nothing: `PROJECT_BUSY` (a Bank,
Project, sample or card job is running), `PROJECT_AUDIO_BUSY` (the stop was not
acknowledged) and `PROJECT_UNSAVED` (the sounds have unsaved changes and the request lacks
`PROJECT_DISCARD_CHANGES`; unsaved sequence changes alone do not refuse it). The
frontend's dialog rule (Save as Bank / Clear / Cancel) is in `project_flow.hpp`. Sizes are
unchanged (32 and 44 bytes). Round-trip tests cover the op, the validators and the dialog
rule; the Daisy session test covers the refusals, the empty pools, the unbound Tracks, the
resident samples and the dirty bits.


## Project Pattern slots

`MSG_SEQ_SLOT_OP` / `MSG_SEQ_SLOT_STATUS` add stopped Create, Copy active,
Rename, Select and retained GET for 128 Project Pattern slots. Exact payloads,
operation values and validators live in `protocol.h`; both images need this
additive protocol-v6 feature. Destination IDs are stable zero-based slots;
Create/Copy refuse occupied slots. GET may inspect another slot while a job
runs without changing its destination. Active and last completed request IDs
allow lost replies to be recovered without repeating mutations. The callback
rejects playing or MIDI-armed captures, and Select completes only after install
acknowledgement. See [Pattern management](pattern-management.md).


### Pattern launch and scoped grid

Pattern slot Launch now selects immediately while stopped or queues for the next
full loop while playing. Slot status includes the queued destination (or none)
and retains cancellation from Stop/restart. Create/Copy/Rename remain stopped.
The existing playhead carries the active slot. `MSG_SEQ_SLOT_PAGE` wraps the
existing page with slot identity and a replacement epoch; its request uses the
existing bounded page request. `MSG_SEQ_SLOT_EDIT` echoes that identity with an
edit. The callback rejects stale identities; legacy unscoped commands retain
their current-working-Pattern semantics. All layouts remain in `protocol.h`.
Project save now permits MIDI clock messages through the dispatcher so the
engine can retain ticks/Stop and reject Start/Continue during its lease.

### Song ownership and readback

`SeqSongOpMessage` and `SeqSongStatusMessage` are defined only in `protocol.h`.
Commands and replies require exact size and validated bounds. GET reads retained
results without replaying mutations. Song playback keeps its active request while
reporting successful start; STOP is accepted during that lifetime and completes
only after callback release. The existing Project WXCF Song records are unchanged.
Scoped Pattern pages also carry `read_only`, set while the callback borrows a Song;
clients retain the grid picture but refuse Pattern edits. Both MCU images
must be updated together for the extended scoped-page payload.

## Bank management

`BankOpMessage` (36 bytes) carries request ID, expected Bank revision, operation,
stable Preset slot (0–127), a reserved byte, flags and a 24-byte name. Only
`BANK_GET` (0), `BANK_NEW` (1), `BANK_OPEN` (2) and `BANK_SAVE_COPY` (3) are valid
requests. `BankStatusMessage` (80 bytes, protocol 23) returns the selected Preset
slot, the Bank and Preset names, revision, occupied/loaded flags, the Preset's
type and Voice reference count, the open Bank's Preset and Voice counts, the
Voices the last Save as Bank left out (`omitted`; protocol 25: the live Voices a
selected export did not write, zero for the whole set), own busy/external blocked state
and retained active/completed request IDs, operations and error. Unknown flags and
invalid bounds are rejected; names use the Bank file codec's admission rules.

GET is read-only and can recover a lost completion. Mutations never auto-replay;
active/completed operation-and-ID pairs are deduplicated. New/Open/Save copy require
a fresh revision. Save copy and Save as Bank publish a new named file, preserving the
old one. Operations 4 and 5 (Store/Clear copy), 6 (selected-Track recall), 7 (sample
preload) and 9/10 (slot copy/move) are retired: `IsValidBankOp` rejects them and
their values stay reserved (`BANK_RETIRED_*`). `MSG_BANK_SLOT_OP` (0x85) is dropped
and its ID reserved. Presets load through `MSG_BANK_IMPORT`.
See [Bank persistence](bank-persistence.md) for ownership and SD semantics.

### Import and Save as Bank (protocol 23)

`BankImportMessage` (28 bytes) selects **Bank Preset slots**; `BankExportMessage`
(52 bytes) selects live Preset slots (empty = all). Both keep their earlier layouts;
only the meaning of the slot numbers changed. `BankImportResultMessage` (152 bytes)
lists each Bank Preset's destination Preset slot and gains `voices`, `voices_needed`,
`voices_free`, `presets_needed` and `presets_free`. `BANK_PRESET_FULL` (18) joins the
errors: an Add that needs more Preset slots than are free is refused at the request
with a result that carries the counts, and `BANK_POOL_FULL` (16) is raised, after the
selected Presets are read, when their Voices need more Voice slots than are free.

### Bank 4.0 (protocol 25)

`BankExportMessage` keeps its layout: an **empty selection is the whole set** (every
Preset and every Voice of the Pools, at their slot numbers) and a selection is
**Export selected** (those Presets and only the Voices they name). A Preset's refs are
Voice Pool slot numbers in the file. `BankImportMessage` flag bit 1
`BANK_IMPORT_ALL_VOICES` (Add and Replace only) also imports the Bank Voices no
selected Preset names; with it an Add may select no Preset and imports just the Voices.
`BANK_IMPORT_ALL` always brings every Voice and rejects the flag.
`BankImportResultMessage` grew to 156 bytes with `voices_skipped`, the Bank Voices the
import did not bring, plus three reserved bytes. Banks below 4.0 are refused with
`BANK_BAD_FILE`.

### Project Bank mapping (retired)

`BankMapOpMessage`/`BankMapStatusMessage` (0x97/0x98) and the Project-wide
Bank Select map were removed in protocol 14. CC0/CC32 are ignored; the IDs stay
reserved. See [Bank persistence](bank-persistence.md#retired-features).

### MIDI Program Change

`MSG_MIDI_PROGRAM` (0x84) carries `MidiProgramMessage` (4 bytes): program and
channel bytes followed by a zero reserved uint16. Programs are raw 0–127 and
channels raw 0–15, following the [MIDI 1.0 message summary](https://midi.org/summary-of-midi-1-0-messages).
The shared parser supports Program Change running status and interleaved
real-time bytes; DIN and USB use the same forwarding path.

Protocol 14: the foreground captures all enabled matching/Omni Tracks and points
them at resident Voice Pool slot `program` synchronously, stopping only the
Tracks that change sound; there is no card access or Bank job. Protocol 21
(Voice/Preset Stage 6a): program *n* selects **Preset** slot *n* (shown as slot
*n* + 1); a Track binds a Preset, never a Voice, and the Presets it leaves stay
in the pool.
`BANK_PROGRAM_RECALL` (operation 8) is status-only and is rejected in
`MSG_BANK_OP`. Outcomes carry a fresh foreground-generated ID in
`BankStatusMessage` (`BANK_EMPTY_SLOT` for an empty slot, `BANK_AUDIO_BUSY` for
a refused stop). Consumers match completion by operation **and** ID.

`BANK_WITH_SAMPLES` uses flag bit 1 of `BankOpMessage` for `BANK_SAVE_COPY`
only; no Bank operation takes the replacement-confirmation bit any more (import
and its confirmation have their own message). Other operations reject the bit.
Save completion retains the usual correlated `BankStatusMessage` outcome.

Busy or unmatched events are not queued/replayed. An empty slot or refused stop
preserves Track Presets. See
[Bank persistence](bank-persistence.md#midi-program-change-resident-preset-slots-2026-10-07) for routing,
new-Track defaults and opt-out.

### Voice Pool slot commands

Protocol 14 makes the 128 Voice Pool slots addressable from the ESP32
(architecture §5.3). `PoolPageReqMessage` names a page 0–7; the reply carries
16 `PoolPageEntry` records (id 0 is an empty slot with every field zero), the
number of occupied slots and `generation`, an FNV-1a digest of every slot's
identity and revision and every Track's sound. Equal generations mean cached
pages are still current; any assignment, edit, rename or slot change alters it.
Page reads are read-only and are answered even while a Bank or Project job
runs; a lost reply is simply asked for again.

`PoolOpMessage` names the sound it expects at `slot` by boot-scoped `id` and
`revision`, and `dest_id` names what it expects at the destination: the sound
now at `dest` for Duplicate, Move and New, or the Track's current sound for
Assign (0 = empty). Unused fields must be zero. A mismatch returns
`POOL_STALE` and changes nothing.

| Op | Effect | Confirmation (`POOL_CONFIRM`) |
|---|---|---|
| `POOL_ASSIGN` | Track `track` plays the sound; only that Track is stopped | when the Track plays another sound |
| `POOL_UNASSIGN` | the Track becomes empty; the sound stays in the Pool | — |
| `POOL_DUPLICATE` | copy named `name` at `dest`, or the first free slot for `POOL_FIRST_FREE`; over an occupied `dest` the old sound is removed and its Tracks play the copy (they keep their slot numbers) | when `dest` is occupied |
| `POOL_MOVE` | the sound moves to `dest`, swapping with an occupied one; Tracks keep playing the same sounds, so none is stopped | — |
| `POOL_RENAME` | renames the sound and bumps its revision | — |
| `POOL_REMOVE` | removes the sound; the Tracks playing it become empty and unshared samples are freed | always |
| `POOL_NEW` | an empty Keys or Kit sound named `name` at an empty `dest` or the first free slot | — |

Commands run synchronously in the foreground with no card access, through the
Bank owner's stop fence. While a Bank, Project, card, load or edit job owns the
Pool the answer is `POOL_BUSY`; a refused stop is `POOL_AUDIO_BUSY` and the
Tracks keep their sounds. Every valid request leaves one retained
`PoolStatusMessage`; a repeated request ID with the same operation is answered
from it and never rerun. The status names the resulting sound (`id`, `slot`;
0/0xFF after Remove), the Tracks whose sound changed and the new generation.
Track bindings and voice maps are republished after every executed command.

### Preset Pool protocol (21)

Stage 6a of the Voice/Preset roadmap adds the 128-slot Preset Pool beside the
Voice Pool. A Preset is up to eight Voice references (each a Voice Pool slot,
key range, velocity range, volume, pan offset and coarse/fine tune) plus master
volume, transpose, effect send, a drum/melodic type and a name. Pages, commands
and statuses mirror the Voice Pool above: `PresetPageReqMessage` names a page;
`PresetPageEntry` carries id, revision, the Tracks playing it, type, ref count
and name; `generation` digests every slot and every Track's Preset.

`PresetOpMessage` names the Preset at `slot` by `id` and `revision`, `dest_id`
what it expects at `dest`, and `track_id` what the named Track must still be
playing (0 = empty). Unused fields are zero.

| Op | Effect | Confirmation (`PRESET_CONFIRM`) |
|---|---|---|
| `PRESET_ASSIGN` | Track `track` plays the Preset; only that Track is stopped; refused with `PRESET_TOO_MANY_KEYS` if the Preset no longer flattens into 128 keys | when the Track plays another Preset |
| `PRESET_UNASSIGN` | the Track becomes empty; the Preset stays (an unedited bridge Preset is dropped) | — |
| `PRESET_DUPLICATE` | copy named `name` at `dest` or the first free slot; over an occupied `dest` the old Preset is removed and its Tracks play the copy | when `dest` is occupied |
| `PRESET_RENAME` | renames and bumps the revision | — |
| `PRESET_REMOVE` | removes the Preset; its Tracks become empty; Voices are untouched | always |
| `PRESET_NEW` | an empty Preset of `type`, or with `voice` set a one-ref Preset from that Voice slot (full ranges, unity gain, type from the Voice's mode, named after it when `name` is empty); with `track` set the Track is bound in the same command | when `track` plays another Preset |

`PRESET_NEW` with a Voice and a Track is the interim "Assign to Track" that the
Voices page sends: the Preset it makes is flagged as the bridge's (see
[the roadmap](../voice-preset-roadmap.md#stage-6--preset-object)); the Track's
previous unedited bridge Preset is dropped so the 128 slots are not consumed
before the Preset UI exists. `PresetEditOpMessage` edits one Preset in place
(`PRESET_EDIT_SET_REF` replaces row `index`, or appends when `index` equals the
ref count; `PRESET_EDIT_REMOVE_REF` closes the stack) and the reply is the
whole Preset. An edit that makes the flattened keys exceed 128 is refused with
`PRESET_TOO_MANY_KEYS` and nothing changes, as is a ref naming an empty Voice
slot (`PRESET_BAD_REF`). Removing a Voice from the Voice Pool (`POOL_REMOVE`,
confirmed) clears its refs from every Preset first; refs name Voice slots, so
`POOL_MOVE` rewrites them and a Bank replace keeps them. Edits republish the
prepared keys of the Tracks that play the Preset. Busy, stale and refused-stop
answers are as for the Voice Pool (`PRESET_BUSY`, `PRESET_STALE`,
`PRESET_AUDIO_BUSY`). Tests: `firmware/shared/tests/protocol/preset_protocol_test.cpp`.

### Preset editing and Voice layers (22, 24)

Stage 6b of the Voice/Preset roadmap gives the Preset UI two things on the wire.

**Preset edits.** The ESP32 Preset editor uses the 6a `MSG_PRESET_EDIT_OP` /
`MSG_PRESET_EDIT_SYNC` pair unchanged: `PRESET_EDIT_GET` (identity fields zero),
`SET_REF`, `REMOVE_REF`, `SET_GLOBALS` and `SET_TYPE`, each carrying the
Preset's `id` and `revision`, answered by the whole Preset with `error` set to
a `PresetError` and the unchanged Preset on a refusal. The editor sends one
request at a time, only the final value of a coalesced field, and re-reads after
a lost reply instead of replaying; a GET of an empty slot answers
`PRESET_EMPTY_SLOT` with an empty body.

**Layers (protocol 22, superseded by 24).** Protocol 22 added a `layer` byte
beside `track` in the Voice edit messages. Protocol 24 removes it: see the next
section.

### Voice-slot addressing (24)

Stage 7a of the Voice/Preset roadmap: the Voice editors address the *current
Voice* (the ESP32's global cursor), not a (Track, layer). Every Voice editor
message names a **Voice Pool slot** (`voice`, 0..127), the Voice's **boot-scoped
id** (`voice_id`, non-zero) and, for a mutation, the **expected revision** (the
Voice Pool record's revision, the one the Pool view shows). `IsValidVoiceAddress`
in `protocol.h` is the rule; the Daisy resolves the pair against the Voice Pool
record (`FindVoice`) and never edits a Voice that has taken over the slot.

| Message | Address fields | Size |
|---|---|---|
| `VoiceEditOpMessage` / `VoiceEditSyncMessage` | `voice`, `voice_id` | 40 / 48 B |
| `VoiceOscOpMessage` / `VoiceOscSyncMessage` | `voice`, `voice_id` | 23 / 30 B |
| `VoiceLfoOpMessage` / `VoiceLfoSyncMessage` | `voice`, `voice_id` | 31 / 52 B |
| `VoiceModOpMessage` / `VoiceModSyncMessage` | `voice`, `voice_id` | 37 / 116 B |
| `AllocationOpMessage` / `AllocationSyncMessage` | Sound scope: `voice`, `voice_id` (`track` 0); Track scope: `track` (`voice`, `voice_id` 0) | 20 / 31 B |
| `VoiceKeyMapOpMessage` / `VoiceKeyMapSyncMessage` | `voice`, `voice_id` | 24 / 269 B |
| `VoicePadSoundOpMessage` / `VoicePadSoundSyncMessage` | `voice`, `voice_id`, `revision` (every mutation) | 20 / 35 B |
| `SampleProcessOpMessage` / `SampleProcessStatusMessage` | `voice`, `voice_id`, `zone` | grows by 3 B |
| `VoiceOpMessage` | `slot` is a Voice slot plus `voice_id` and `revision` for SET_MOD_SLOT, SAVE, SET_NAME, SET_PAD_SAMPLE, GET_PAD_MAP, SET_TAGS, SET_MAP_MODE; a Track for probe, load, New and New Keyboard | appends `voice_id` |
| `VoiceZoneSyncMessage` | `voice`, `voice_id` (a New reply names the new Voice; `voice` 0xFF on failure) | appends `voice_id` |
| `TrackStateRequest` / `TrackStateMessage` | Track; the `layer` byte is removed | 5 / 39 B |
| `TrackBindingMessage` | appends `voice_id`, `voice_name`, `ref_count`, `ref_voices[8]` | grows by 37 B |

**Refusal.** A request whose id is not the one now at the slot, or whose
revision is out of date, is refused with the existing stale error
(`VOICE_ERROR_BAD_FILE`; `SAMPLE_PROCESS_STALE` for sample processing) and changes
nothing. A read for such an address answers `valid = 0` with revision 1. The
revision is the Voice record's own, so a rename, a tag edit or any sound edit
makes an older view stale. Retained outcomes (a repeated request id is answered
from them, never run again) are kept per Voice. New and New Keyboard are
retained per Track.

**Unassigned Voices.** A Voice no Preset references is editable. Its edits
republish nothing to Tracks (`VoiceTracks(slot)` is empty). Editing a played Voice
republishes the prepared keys, live parameters and modulation tables of every
(Track, layer) whose Preset ref names it. A PCM-replacing edit (key assignment,
pad sample, map mode) stops only the Tracks that play the Voice; none for an
unassigned Voice.

**Still Track-addressed.** Track allocation override (`ALLOC_TRACK`), Arp, MIDI,
mix, Program Change, the CC knobs (`MSG_CONTROL_CHANGE`) and the Play page's live
knob reads, which use the Track's own first Voice from `TrackBindingMessage`.
The Daisy debug console verbs (`EDIT`, `ALLOC`, `LFO`, `ENV`, `MOD`, `OSC`) stay
Track-addressed and read that Track's first Voice.

Tests: `firmware/shared/tests/protocol/` (address validity and sizes) and
`SfzLoaderTest` addressing, stale-refusal and unassigned-Voice cases on the Daisy.

### Kit steps (protocol 20)

A drum step is a 16-bit pad mask plus one velocity per pad (Voice/Preset
roadmap Stage 4). `SEQ_OP_SET_PAD` (id 11, replacing `SEQ_OP_SET_STEP_NOTE`)
takes `arg_u8` = pad 0-15 and `arg_u16` = velocity: 1-127 sets the pad at that
velocity, 0 clears it, other pads are untouched, and the step stays on while a
pad or a note lane remains. `SeqStepState` loses `note` and gains `pad_mask`
(21 bytes; the 16-step page is 352 bytes, the scoped page 358);
`SeqNotesMessage` loses `melodic` and appends the mask and sixteen velocity
bytes (57 bytes). `SEQ_OP_SET_MELODIC` (id 15) is retired and rejected by
`IsValidSeqPatternOp`: the bound Voice decides whether a row plays lanes or
pads, so `TrackBindingMessage` appends `mode` (`PoolSoundMode`, kit = 1). The
sequencer page asks for the binding again about every 1.5 s because a Voice
change is not pushed. Both MCUs flash from one build; no older layout is read.

### Melodic lane editing and capture

`SEQ_OP_SET_NOTE_LANE` atomically replaces one lane (note, velocity, gate ticks)
and enables the step when velocity is nonzero. `SEQ_OP_RECORD_TARGET` selects the
capture Track/step without changing Pattern data. The UI sends these through
`MSG_SEQ_SLOT_EDIT` with the confirmed Pattern slot and epoch; Song playback
rejects edits. The existing grid payload is unchanged.

`MSG_SEQ_NOTES` uses a request ID and one unaligned step address. Its fixed
snapshot carries all four lanes, the step's kit pad mask and sixteen pad
velocities (a bit is set exactly when that pad's velocity is 1-127, otherwise
the reply is invalid), plus Pattern identity, revision,
read-only status, input mode, quantize (0 off / 1 step / 2 half-step), clock source, tempo, playing state and
record cursor. Request/reply validators reject invalid addresses, notes,
velocities and gates before use. The editor reads after a mutation rather than
automatically replaying a lost edit. Definitions/sizes remain in `protocol.h`.

The existing transport modes now drive callback-owned step/live capture and
held-pitch erase. See [melodic sequencing](melodic-sequencing.md) for gate and
capture ownership; audio recording remains a separate subsystem.

## Standalone sample files (as-built)

Sample file requests validate exact payload size, nonzero request ID, operation,
sample identity for mutations, allowed operation flags and bounded strings. The backend
retains one active and one completed request ID; repeated IDs do not replay a
mutation. GET is available during a job. The frontend polls at 300 ms, disables
mutations when status is older than 1.5 seconds and never automatically resends
a mutation after a timeout/reconnect. Backend reboot loses retained results;
a pending UI save then remains unconfirmed until the user leaves and reopens
the page and checks the destination before explicitly retrying.

SAVE snapshots the current Pool metadata into a sidecar; COPY snapshots it and
copies the complete source WAV. Storage admission excludes other file jobs,
card operations and Pool edits. The job uses foreground chunked copying; it
stops audition but does not replace Track bindings or callback PCM. Errors
identify busy, missing sample, invalid name, existing destination, insufficient
space, I/O failure or changed geometry/sidecar. See the
[save model](offline-sample-editing.md#standalone-edits-as-built) for ownership
and recovery semantics.

`SAMPLE_FILE_RENDER_TRIM` uses the existing request and status layouts. It
renders the selected START–END source frames to a new WAV beside the source,
with a new sidecar and the same no-replay request identity. Status reports
bounded copy progress. This adds an operation value without changing the
packed layout or `PROTOCOL_VERSION`; use matching firmware on both MCUs.
`SAMPLE_FILE_RENDER_GAIN` prints sample-wide gain into PCM16 without cropping;
`SAMPLE_FILE_RENDER_TRIM_GAIN` combines the operations. Unsupported source
depth is refused before creating output files.
`SAMPLE_FILE_RENDER_NORMALIZE` and `SAMPLE_FILE_RENDER_TRIM_NORMALIZE` scan the
chosen PCM16 range before writing a full-scale-peak render. Both passes report
progress through the same correlated status; they create no output before the
scan completes. Saved gain metadata is reset in the output.
The request's former reserved byte now admits only
`SAMPLE_FILE_FLAG_PRINT_FADES` and `SAMPLE_FILE_FLAG_REVERSE` for COPY/RENDER
(excluding standalone loop render). Bit 2, the retired EII preparation flag,
is rejected.
The first applies saved region fades
to a PCM16 render and clears fade metadata on the new sidecar; active loop
crossfade is refused. The second reverses whole PCM frames and mirrors the
region/loop sidecar bounds. Both flags may be combined. The packed request
size and wire version are unchanged.
EII preparation is a Process operation only; see
[EII preparation](offline-sample-editing.md#eii-preparation-as-built-groundwork-2026-09-28).
Metadata flags carry only resident/pinned ownership.
`SAMPLE_FILE_CANCEL` carries the active operation's request ID and sample ID
in the unchanged request layout. Only that active pair may stop a job; the
terminal status retains the original operation and request ID with
`SAMPLE_FILE_CANCELLED`. A late or unrelated cancel cannot stop a replacement
job. No automatic retry follows a lost cancel request.

`SAMPLE_FILE_RENDER_LOOP` extracts the enabled PCM16 loop's repeating period,
including its crossfade, into a new WAV. It takes no print flags. The output
sidecar loops the whole new file and clears region fades and playback crossfade,
while retaining gain/channel metadata. See the [render model](offline-sample-editing.md#destructive-edits-trim-level-fades-and-reverse-as-built-other-operations-target)
for exact range semantics. The packed layouts and wire version remain unchanged;
use matching MCU images for the additional operation value.

## Sample seam requests (protocol 8)

`protocol.h` owns the packed layouts and limits. Protocol 7 assigns the former
reserved byte in the 26-byte edit and 90-byte metadata to `loop_crossfade_ms`
(0–20, default zero). Flash both MCUs together. Existing zero-valued commands
remain crossfade-off; this is not firmware release versioning.

Protocol 8 appends `channel_mode` to the edit (now 27 bytes) and its embedded
seam expectation (request now 37 bytes). Valid modes are As Recorded, Left,
Right and Mono Sum; malformed modes are refused. Metadata `generation` is a
waveform revision: it also advances when channel mapping changes, invalidating
old envelope cache entries without replacing PCM. Both MCUs must match.

The seam request carries a nonzero request ID, waveform generation,
source-frame search radius, action, marker and complete expected edit. Check
and Snap use the same optimistic comparison, because content generation alone
does not change when markers move. Requests with malformed enums, lengths or
bounds are dropped. A valid stale request returns STALE and current metadata;
a missing sample or storage conflict is not an invitation to edit another ID.

The 30-byte reply identifies the request/sample/generation and reports its
error, whether the marker moved, the applied frame and signed PCM16 differences
for raw and effective L/R loop boundaries. These are amplitude diagnostics,
not an audible-quality verdict. A missing shared stereo crossing is an
explicit result, with unchanged markers. There is no automatic retry of Snap.
Frontend reception publishes one locked snapshot; only UI service touches LVGL.
See [the stereo policy and crossfade semantics](offline-sample-editing.md#stereo-markers-seam-checks-and-playback-crossfade).

## Recording, arpeggiator and performance controls

These append-only messages retain protocol version 7 and use the current UART
transport. Payload definitions and validation live in `protocol.h`.

| Message | ID | Direction | Contract |
|---|---|---|---|
| `MSG_REC_OP` | 0x70 | E→D | `RecordOpMessage`: request/take identity; GET, ARM, START, STOP, SAVE, DISCARD, AUDITION; source, threshold, pre-roll, ceiling, monitoring and name |
| `MSG_REC_STATUS` | 0x71 | D→E | `RecordStatusMessage`: correlated active/completed operation, take/Pool identity, capture state/error, frames, progress, selected-source RMS/peak/clips and saved path |
| `MSG_VOICE_ARP_OP` | 0x8E | E→D | `InstArpOpMessage`: Track, GET/SET, expected Track-performance revision and complete eight-field config |
| `MSG_VOICE_ARP_SYNC` | 0x8F | D→E | `InstArpSyncMessage`: retained mutation outcome, revision, validity/busy and confirmed config |
| `MSG_GLOBAL_LFO_OP` | 0x90 | E→D | `GlobalLfoOpMessage`: GET/SET/RESET, expected session revision and waveform/rate/sync/restart settings |
| `MSG_GLOBAL_LFO_SYNC` | 0x91 | D→E | `GlobalLfoSyncMessage`: current session settings, revision and retained completed request/error |
| `MSG_SEQ_LOCK_NOTICE` | 0x92 | D→E | `SeqLockNoticeMessage`: latest eviction's cumulative count, Pattern epoch/slot, Track/step and removed/added parameter |

Record status preserves the RAM take after a failed save. Done is DISCARD on a
saved take and releases only recorder ownership. Arp uses an independent
Track-performance revision and Project chunk (WXP 1.9), with no Voice
Apply/Revert or WXV persistence. Protocol 12 requires paired firmware; legacy
INST Arp message names and payload sizes are retained. GET remains readable
during Project/Bank transactions; SET returns busy without changing state.
Global LFO settings are Project-owned (WXP 1.7). Global LFO sync errors are
0 accepted, 1 stale revision, and 2 Project busy. SET/RESET are rejected during
Project transactions; GET remains readable. Successful Load/New revises the
LFO snapshot and resets phase through the existing callback handoff.
GET replies never acknowledge a different pending mutation. Callback-generated
eviction notices cross a latest-value mailbox and retry link enqueue in the
foreground; bursts retain the newest identity and cumulative count.

Diagnostic MIDI note/CC/clock fields now report received channel-addressed
messages per subscription interval. UI Track notes and generated notes are
excluded. Subscription establishes fresh counter baselines; transport/tempo
fields come from the authoritative callback playhead snapshot.

## Correlated directory pages

The frontend browser uses additive `MSG_BROWSE_PAGE_REQ` / `MSG_BROWSE_PAGE_RESP`
(`BrowsePageRequest` / `BrowsePageHeader`, payload version 2 in `protocol.h`).
The response prefix echoes a nonzero request ID, payload version, start offset
and filter, followed by the existing listing header and entries. One page is
outstanding; every navigation/page request gets a fresh UI-session ID. The UI
rejects mismatched/duplicate replies before parsing names against its path.
The Daisy retains the complete correlated response through TX backpressure.
A new listing is read a bounded number of directory entries per Daisy
main-loop pass (`kDirEntriesPerPass` in `daisy_filesystem.cpp`), and the page
reply goes out when the scan reaches the end of the folder or the listing bound.
Streaming refills keep running while a large folder is scanned. A newer request
or storage loss abandons a running scan.
Legacy browse messages remain available for bench clients; they cannot complete
an active correlated UI read. Storage-loss notifications invalidate the UI read.
Malformed replies are ignored. A manual refresh issues a new read; automatic
wire-loss timeout/retry remains a roadmap follow-up. Directory capacity and
path limits remain defined in `protocol.h`.

### Correlated resident sample loading

The frontend uses the additive versioned `MSG_SAMPLE_LOAD_REQ` /
`MSG_SAMPLE_LOAD_REPLY` pair defined in `protocol.h`. The request ID is separate
from the resident Pool ID and is echoed through progress, completion and failure,
including immediate busy/unavailable refusals. The cooperative load job retains
its request identity until its terminal reply enters the TX queue. Reusing an
existing resident file returns its existing Pool ID with the new request ID.

Legacy `MSG_SAMPLE_LOAD` / `MSG_SAMPLE_STATUS` remains supported for bench clients;
legacy load notifications never satisfy a typed UI request. Audition statuses
continue on the legacy status message. The payload version is 1 and the additive
pair leaves `PROTOCOL_VERSION` unchanged. Deploy matching updated images to use
correlated frontend loading. Navigation discards UI intent, not backend storage
work: an old load may finish in the Pool but cannot select or bind a newer load.

Scene status uses `SCENE_CANCELLED` when Stop or a transport epoch change
cancels a recall already queued by the callback. The packed layouts are
unchanged. `active_scene` identifies the last recalled slot until a live mix
edit, slot replacement/clear or Project replacement invalidates that identity;
`queued_scene` and `active_request_id` identify the outstanding recall.
See [Scene ownership and timing](project-menu-and-voice-model.md#scenes-and-songs).

## Daisy USB storage

The packed layouts and validators live in `protocol.h`; USB source volume and
copy ownership are described in [USB import](usb-sample-import.md). No bulk
message is defined. GET returns a snapshot without starting work. BROWSE/COPY
require an idle engine and exclusive storage lease. COPY must carry the media
generation from the listing; changed media rejects that selection. CANCEL names
the operation it targets and cannot revoke a completed publication.

Every request has a nonzero correlation ID. Status distinguishes the requesting
ID from the retained operation ID; refusal can report the current operation
plus an error for the new request. Duplicate current-operation IDs only observe.
Only the most recent operation is retained in RAM; clients never automatically
replay mutations, including after either MCU reboots. Path, name, enum, count,
progress and exact payload size validation precede dispatch/mailbox storage.
The UART path carries the exact payload; the unified packet adapter removes its
fixed envelope padding before validating. The frontend only accepts correlated
reads or mutation acknowledgements and polls progress without PCM traffic.

Preparing, copying and finalizing are separate states. Admission/preparation
requires idle audio; prepared DMA copying permits resident notes/transport while
excluding streamed audition and other storage work. Finalization/Cancel cleanup
waits for idle audio. Controller reset/quarantine reports restart-required.
Preparation still uses synchronous I/O and can delay status/Cancel; a UI timeout
means unconfirmed. Leaving/reopening observes without resubmitting work.

### Resident sample processing (2026-09-29)

`MSG_SAMPLE_PROCESS_OP` / `MSG_SAMPLE_PROCESS_STATUS` use the packed definitions
and validators in `protocol.h`. The command names a Track and zone plus
expected revision and Pool sample identity. Operations are GET, Normalize,
Reverse, Trim, Print gain, Print fades, EII prep, Undo, Cancel, Save, the
Emax/DSS-1/Mirage capture recipes, the four DSS-1 DAC-resolution recipes,
Swap (A/B, 2026-12-10), then the five further Emax rates and the DSS-1's
48, 24 and 16 kHz rates (appended after Swap, 2026-12-12). Names are used only by Save. Status retains
active/completed request IDs, current binding revision/sample ID, progress,
error, Undo availability, unsaved state and `ab`: which version of an A/B pair
is bound (none, original, processed). `SAMPLE_PROCESS_LAST` bounds the
operations; the status grew by one byte.

GET never mutates; a duplicate active/completed mutation never reruns DSP.
Cancel must name the active request and target. Stale bindings reject publication;
reconnects query status rather than replaying edits. Messages are additive;
existing payload layouts/version are unchanged. Deploy matching firmware.
See the [resident lifecycle](offline-sample-editing.md#resident-process-workflow-as-built-2026-09-29)
for ownership and retirement. The round-trip tests precede engine/UI integration.


### Sample map authoring (protocol 13, oscillator index removed in 16)

The canonical opcodes/field meanings remain in
[protocol.h](../../firmware/shared/spi_protocol/protocol.h). Protocol 16 uses the
Voice-op `reserved` byte only for SET_MAP_MODE, where it is the requested
Voice mode; Pad GET/assignment require it to be zero. Pad assignment accepts
a nonzero expected Voice revision; zero retains legacy behavior. New UI
writes always carry a revision, checked again after the Track voice-stop barrier.
Replies are scoped by request identity.

SET_MAP_MODE checks a nonzero revision and changes the map only
following voice retirement. Pads conversion refuses occupied slots beyond the
16-pad view before changing anything; otherwise
it remaps occupied slots to fixed pad notes/full velocity and sets one-shot.
Keys retains current ranges and removes pad one-shot flags. Pool references,
root notes and sound settings are preserved. Retained completion prevents
replaying duplicate conversions; stale revisions are rejected.

KEY_MAP_ASSIGN_RANGE publishes a Sample reference plus validated inclusive
key/velocity/root values in one edit. It retains the existing expected-Sample,
revision, playable-residency and voice-stop checks. Ordinary ASSIGN still
preserves current ranges. No message grows, and no alternate wire format is
introduced. The UI sends a bounded batch sequentially from confirmed revisions,
stops on failure, and reports the confirmed prefix; it does not claim whole-batch
rollback or atomicity. See [map UI](../ui-architecture.md#sample-maps-as-built-2026-10-06).

### Resident Voice preview (additive protocol 26)

`MSG_VOICE_PREVIEW_OP` and `MSG_VOICE_PREVIEW_STATUS` carry correlated,
boot-scoped resident audition requests and results. The exact message fields,
IDs and validators live in [protocol.h](../../firmware/shared/spi_protocol/protocol.h).
Select captures a Voice identity/revision, a Preset identity/revision and ref
index, and an input Track. Keep renews its 1.5-second lease; Cancel detaches;
Use commits only the guarded ref change; Audition requests a short gate.
Non-Select requests carry only request, boot, session and operation identity.
A late Cancel cannot cancel a newer session. Replies remain pending until TX
admission; UI timeouts never replay Use. Existing note messages retain their
press identity and routing contract; only the selected input Track's live
press is redirected to the internal audition owner during preview. No new
Track address, file format or persistent Voice object is created.

See [playable preview](voice-model.md#playable-resident-voice-preview-2026-10-18)
for lifetime, admission and preservation rules. Older backends do not answer
these additive messages; the picker times out without changing a Preset.
