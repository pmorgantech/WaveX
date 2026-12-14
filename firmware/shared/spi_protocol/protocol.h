#ifndef WAVEX_PROTOCOL_H
#define WAVEX_PROTOCOL_H

#include <stddef.h>
#include <stdint.h>

#include "audio/arp_config.hpp"
#include "audio/lfo_config.hpp"
#include "audio/note_policy.hpp"
#include "audio/preset.hpp"
#include "audio/sample_playback.hpp"
#include "audio/voice_tags.hpp"
#include <cstring>

namespace WaveX {
namespace Protocol {

// Shared limits
#define WAVEX_SAMPLE_STATUS_MAX_ENTRIES 8

// Protocol constants
// 2 (2026-09-05): SampleMetadata grew `used_by` (88 -> 90 B) for the Sample
// Pool; MSG_SAMPLE_META_PAGE_REQ/PAGE added.
// 3 (2026-09-06): SampleEditMessage addresses the sample by its 16-bit Pool
// id (`sample_id`, was the one-byte `slot`); id 0 no longer means "newest".
// MSG_PREVIEW_REQ (0x0A) / MSG_WAVE_CHUNK (0x11) retired.
// 4: envelope payloads use signed 8-bit extrema and an explicit encoding tag.
// 5: VoiceOpMessage appends explicit pad index, choke and Sample Pool id fields.
// 7: sample reserved bytes now carry loop_crossfade_ms (0..20); stereo seam requests.
// 8: sample edit/seam requests append the playback channel mode.
// 9: Voice tag edits/readback and tagged Voice browse filters.
// 11: sample metadata, edits and waveform traffic carry a backend boot identity.
// 13: map mode conversion and oscillator-addressed pads; explicit sample/range assignment.
// 14: MSG_BANK_IMPORT copies selected Bank slots into the Voice Pool;
//     Bank status gains the import ops and BANK_POOL_FULL; MSG_BANK_IMPORT_RESULT
//     reports each selected sound's destination slot; MSG_BANK_EXPORT saves
//     Voice Pool slots as a new Bank; TrackBindingMessage appends pool_slot;
//     Program Change selects resident Pool slots and the Bank Select map
//     (MSG_BANK_MAP_OP/STATUS) is retired, as are Bank recall into a Track and
//     Preload (BankOpMessage ops 6 and 7, values reserved). MSG_POOL_PAGE_REQ/
//     MSG_POOL_PAGE read Voice Pool slots and MSG_POOL_OP/MSG_POOL_STATUS
//     assign, duplicate, move, rename, remove and create sounds by slot.
// 15: VOICE_OP_FLAG_POOL_SLOT loads a WXV/SFZ into a chosen or first free Pool
//     slot without a Track; BankImportMessage::destination places a single
//     Add selection at a chosen Pool slot.
// 16: one oscillator per Voice. Sample process, pad map, oscillator and key
//     map messages lose their oscillator index; VoiceOscSettings loses `mix`;
//     VOICE_OSC_COPY_EMPTY and the Osc 2 pitch / Osc mix modulation destinations
//     are retired (ids 7 and 8 stay reserved).
// 17: Instrument renamed Voice. MSG_INST_* became MSG_VOICE_*, INST_* became
//     VOICE_*; numeric ids and layouts are unchanged, but both MCUs must be
//     built from the renamed headers.
// 18: Stage 3 of the Voice/Preset roadmap. Kit pads moved to the General MIDI
//     drum range: VOICE_PAD_FIRST_NOTE is 36 (was 60), so pad notes in
//     NoteMessage, sequencer steps and VoicePadState change meaning. The
//     default drum Step note follows it. Stored WXV/Bank/Project files were
//     reset to new versions; no wire layout changed.
// 19: Stage 5 of the Voice/Preset roadmap. Per-pad allocation: the pad sound op
//     gains PAD_SOUND_LIMIT / STEAL / PROTECT and VoicePadSoundSyncMessage
//     appends pad_limit, steal_group and protect (24 -> 27 B). The stored WXV
//     version moves to 2.1 with the same three zone fields.
// 20: Stage 4 of the Voice/Preset roadmap. A drum step is a 16-bit pad mask
//     plus one velocity per pad. SEQ_OP_SET_PAD replaces SEQ_OP_SET_STEP_NOTE
//     (11); SEQ_OP_SET_MELODIC (15) is retired and rejected. SeqStepState
//     loses `note` and gains `pad_mask` (20 -> 21 B; the page grows 336 ->
//     352 B). SeqNotesMessage loses `melodic` and appends pad_mask plus 16
//     per-pad velocities (40 -> 57 B). TrackBindingMessage appends `mode`
//     (PoolSoundMode of the bound Voice) so the sequencer page can show a pad
//     grid for a kit. The Pattern file moves to 2.0 and the Project file to 3.1.
// 21: Stage 6a of the Voice/Preset roadmap. A Track binds a Preset, not a Voice.
//     New Preset Pool messages MSG_PRESET_PAGE_REQ / MSG_PRESET_PAGE (slot view),
//     MSG_PRESET_OP / MSG_PRESET_STATUS (new, duplicate, rename, remove, assign)
//     and MSG_PRESET_EDIT_OP / MSG_PRESET_EDIT_SYNC (whole ref rows, globals,
//     type). TrackBindingMessage appends `preset_slot`; its `name` is now the
//     Preset's name and `pool_slot` the Voice Pool slot of the Preset's first
//     ref. MSG_POOL_OP Assign and Unassign are retired (a Voice reaches a Track
//     only through a Preset). MSG_MIDI_PROGRAM selects Preset slot n+1. The
//     Project file moves to 3.2.
// 22: Stage 6b of the Voice/Preset roadmap. The Voice edit messages carry a
//     `layer` (0..7, the Preset ref) beside `track`: the Daisy resolves
//     (Track, layer) to the Voice slot the Track's Preset names at that ref.
//     VoiceEditOp/Sync reuse a reserved byte (sizes unchanged); VoiceOscOp/Sync
//     (19/26 -> 20/27 B) and VoiceLfoSync (48 -> 49 B) and VoiceModSync
//     (112 -> 113 B) append it; VoiceLfoOp, VoiceModOp and AllocationOp turn
//     their reserved byte into it. Layer 0 is the earlier behaviour.
//     TrackStateRequest/Message (5/39 -> 6/40 B) append it too, so the Voice
//     editor can name the Voice a layer plays.
// 23: Stage 6c of the Voice/Preset roadmap. A Bank stores Presets plus the Voices
//     they reference (Bank file 3.0). MSG_BANK_IMPORT selects Bank *Preset* slots
//     and `destination` is a Preset Pool slot; MSG_BANK_EXPORT selects Preset
//     slots (empty = every Preset); MSG_BANK_IMPORT_RESULT lists each Preset's
//     destination slot and appends the Voice and slot counts of the preflight
//     (28 -> 28, 148 -> 152 B). MSG_BANK_OP loses Store/Clear copy (ops 4 and 5)
//     and its `track` byte becomes reserved; MSG_BANK_SLOT_OP (0x85) and the
//     slot copy/move ops (9, 10) are retired and their values reserved.
//     MSG_BANK_STATUS reads a Preset slot: `voice` became `preset`, and it
//     appends the Preset's type and ref count, the open Bank's Preset and Voice
//     counts and the Voices the last Save as Bank left out (72 -> 80 B).
//     BANK_PRESET_FULL (18) is added.
// 24: Stage 7a of the Voice/Preset roadmap. The Voice editors address the
//     *current Voice*, not a (Track, layer): every Voice edit, oscillator, LFO,
//     modulation/envelope, Sound-scope allocation, key map, pad map, pad sound
//     and sample-process message names a Voice Pool slot, the Voice's boot-scoped
//     id and the expected revision (the Pool record's revision, the same one the
//     Pool view shows). The Daisy refuses a stale id or revision with the
//     existing stale error and never edits a newly allocated Voice. The 6b
//     `layer` byte is removed everywhere (TrackStateRequest/Message return to
//     5/39 B). Unassigned Voices are editable; their edits republish nothing to
//     Tracks. VoiceOpMessage appends `voice_id` (slot is a Voice slot for
//     SET_MOD_SLOT, SAVE, SET_NAME, SET_PAD_SAMPLE, GET_PAD_MAP, SET_TAGS and
//     SET_MAP_MODE; a Track for probe/load/new). Track allocation override, Arp,
//     MIDI and mix stay Track-addressed. TrackBindingMessage appends
//     `voice_id` and `voice_name` (its first ref's Voice) plus the Voice slot of
//     every ref (`ref_count`, `ref_voices`).
// 25: Stage 7c of the Voice/Preset roadmap (decision 16). A Bank (file 4.0) holds
//     the whole Voice Pool at its slot numbers plus the Preset Pool; a Project
//     (file 4.0) holds the sequence and its folder Bank `sounds.wxb`.
//     MSG_PROJECT_OP gains PROJECT_SAVE (4: overwrite the current Project, atomic)
//     and a flags byte (`PROJECT_DISCARD_CHANGES`, the reserved byte 0): a Load or
//     New that would lose unsaved work is refused with PROJECT_UNSAVED without it.
//     MSG_PROJECT_STATUS reports `dirty` (PROJECT_DIRTY_SOUNDS |
//     PROJECT_DIRTY_SEQUENCE; the low byte of the old reserved word) so the ESP32
//     can ask Save / Discard / Cancel. ProjectError adds PROJECT_UNSAVED,
//     PROJECT_SOUNDS_MISSING, PROJECT_SOUNDS_REFUSED and PROJECT_PARTIAL; sizes
//     are unchanged (32 / 44 B). MSG_BANK_EXPORT with an empty selection saves the
//     whole set (every Preset and every Voice, referenced or not); a selection
//     saves those Presets and the Voices they name. MSG_BANK_IMPORT adds
//     BANK_IMPORT_ALL_VOICES (flag 2: also import Bank Voices the selected
//     Presets do not name; with it an Add may select no Preset) and
//     MSG_BANK_IMPORT_RESULT appends `voices_skipped`, the Bank Voices the
//     import did not bring (152 -> 156 B).
// 26: Stage 8a of the Voice/Preset roadmap (decision 23). MSG_PROJECT_OP gains
//     PROJECT_CLEAR_SOUNDS (5): empty every Preset slot and every Voice slot and
//     unbind every Track, with the Tracks stopped through the usual boundary. It
//     completes synchronously (no card access), unloads no sample, and is refused
//     with PROJECT_BUSY while any storage job runs and with PROJECT_UNSAVED when the
//     sounds hold unsaved changes and the request lacks PROJECT_DISCARD_CHANGES.
//     The result is the usual MSG_PROJECT_STATUS (`completed_op` 5, `error`,
//     `dirty`); sizes are unchanged (32 / 44 B).
static const uint32_t PROTOCOL_VERSION = 26;

// A Voice address (Stage 7a): the Voice Pool slot and the boot-scoped id of the
// Voice the sender last saw there. Mutations also carry the expected revision.
// The backend refuses an address whose id is not the one now at the slot, or a
// revision that is out of date, with the existing stale error (VOICE_ERROR_BAD_FILE
// for the Voice editors, SAMPLE_PROCESS_STALE for sample processing; a read
// answers `valid` = 0), so a command never edits a newly allocated Voice that
// took over the slot.
inline bool IsValidVoiceAddress(uint8_t slot, uint32_t id) {
    return slot < kVoicePoolCapacity && id != 0;
}

// Boot-local Pool IDs must never authorize work in another backend boot.
inline bool SameBackendSession(uint64_t expected, uint64_t actual) {
    return expected != 0 && actual != 0 && expected == actual;
}

// Wire layout (review M10: a packed `WaveXPacket` struct used to "document"
// this but placed `crc` at offset 4 while the wire puts it at the packet
// end - misleading and unused, so it was deleted):
//   [0]      flags_size (4 LSB = size code, 4 MSB = flags)
//   [1]      msg_type
//   [2..3]   16-bit sequence number, little-endian (0 is reserved)
//   [4..]    payload, zero-padded to the size class
//   [N-2..]  CRC16-CCITT over bytes [0, N-2), little-endian
// Total size N is one of the PKT_SIZE_* classes (32..2048 bytes).

// Size encoding (4 LSB of flags_size)
#define PKT_SIZE_32 0x00    // 32 bytes total
#define PKT_SIZE_64 0x01    // 64 bytes total
#define PKT_SIZE_128 0x02   // 128 bytes total
#define PKT_SIZE_256 0x03   // 256 bytes total
#define PKT_SIZE_512 0x04   // 512 bytes total (future)
#define PKT_SIZE_1024 0x05  // 1024 bytes total
#define PKT_SIZE_2048 0x06  // 2048 bytes total

// Flags (4 MSB of flags_size)
#define PKT_FLAG_ACK 0x80   // This is an acknowledgment packet
#define PKT_FLAG_NACK 0x40  // This packet is corrupted/needs resent
#define PKT_FLAG_RES1 0x20  // Reserved for future use
#define PKT_FLAG_RES2 0x10  // Reserved for future use

// Masks
#define PKT_SIZE_MASK 0x0F  // 4 LSB for size encoding
#define PKT_FLAG_MASK 0xF0  // 4 MSB for flags

// Helper macros
#define PKT_GET_SIZE(flags_size)                \
    ((flags_size & PKT_SIZE_MASK) == 0   ? 32   \
     : (flags_size & PKT_SIZE_MASK) == 1 ? 64   \
     : (flags_size & PKT_SIZE_MASK) == 2 ? 128  \
     : (flags_size & PKT_SIZE_MASK) == 3 ? 256  \
     : (flags_size & PKT_SIZE_MASK) == 4 ? 512  \
     : (flags_size & PKT_SIZE_MASK) == 5 ? 1024 \
                                         : 2048)

#define PKT_GET_FLAGS(flags_size) (flags_size & PKT_FLAG_MASK)
#define PKT_SET_FLAGS(flags_size, flags) ((flags_size & PKT_SIZE_MASK) | (flags & PKT_FLAG_MASK))
#define PKT_MAKE_FLAGS_SIZE(size_code, flags) \
    ((flags & PKT_FLAG_MASK) | (size_code & PKT_SIZE_MASK))

// Message types
enum MessageType : uint8_t {
    MSG_SYNC = 0x00,
    MSG_CONTROL_CHANGE = 0x01,
    MSG_NOTE_ON = 0x02,
    MSG_NOTE_OFF = 0x03,
    MSG_SAMPLE_LOAD = 0x04,
    MSG_SAMPLE_DATA = 0x05,
    MSG_PARAMETER_UPDATE = 0x06,
    MSG_STATUS_REQUEST = 0x07,
    MSG_STATUS_RESPONSE = 0x08,
    // Phase I new message types
    MSG_SAMPLE_CTRL = 0x09,
    // 0x0A was MSG_PREVIEW_REQ and 0x11 MSG_WAVE_CHUNK: the decimated
    // waveform preview, retired in protocol 3 for the min/max envelope
    // (MSG_ENVELOPE_REQ / MSG_ENVELOPE_CHUNK below). Not reused, so a stale
    // build sending either is dropped as unknown rather than misread.
    MSG_DATA_REQUEST = 0x0B,  // ESP32 requests queued data from Daisy
    MSG_METER_PUSH = 0x10,    // backend -> frontend
    MSG_HEARTBEAT = 0x12,     // periodic health beacon
    MSG_ACK = 0x13,           // Acknowledgment message
    // File browse and sample playback control (MVP)
    MSG_BROWSE_REQ = 0x30,
    MSG_BROWSE_RESP = 0x31,
    MSG_SAMPLE_PLAY_REQ = 0x32,
    MSG_SAMPLE_STOP_REQ = 0x33,
    MSG_SAMPLE_STATUS = 0x34,
    MSG_SAMPLE_PLAYHEAD = 0x54,  // E->D identity request / D->E consumed-source cursor
    MSG_SAMPLE_STOP_RESP = 0x35,
    // Index-based file selection (new)
    MSG_SAMPLE_PLAY_INDEX_REQ = 0x36,  // Play sample by index
    MSG_SAMPLE_GET_PATH_REQ = 0x37,    // Get full path for index
    MSG_SAMPLE_GET_PATH_RESP = 0x38,   // Full path response
    MSG_STORAGE_STATUS = 0x39,         // Daisy -> ESP32: SD mounted/unmounted (unsolicited)
    MSG_CARD_OP = 0x4C,                // E->D: inspect/arm/confirm/cancel card formatting
    MSG_CARD_STATE = 0x4D,             // D->E: retained card-maintenance result
    MSG_CARD_CLEANUP_OP = 0x14,        // E->D: scan/confirm/cancel Clean up card
    MSG_CARD_CLEANUP_STATE = 0x15,     // D->E: retained cleanup counts and result
    MSG_PROJECT_OP = 0x4E,             // E->D: Project save/load/new or retained status request
    MSG_PROJECT_STATUS = 0x4F,         // D->E: session transaction and retained completion
    // Diagnostics telemetry (docs/ui-diagnostics-spec.md). Subscription-gated:
    // the push flows only while the diagnostics page is open, so it costs
    // nothing the rest of the time.
    MSG_DIAG_SUBSCRIBE = 0x3A,   // ESP32 -> Daisy: start/stop the push
    MSG_DIAG_PUSH = 0x3B,        // Daisy -> ESP32: one interval of telemetry
    MSG_SAMPLE_EDIT_SET = 0x3C,  // ESP32 -> Daisy: playback region, loop, gain (command)
    MSG_SAMPLE_META = 0x3D,      // Daisy -> ESP32: authoritative per-sample record (state)
    MSG_SAMPLE_META_REQ = 0x3E,  // ESP32 -> Daisy: resend metadata (all, or one id)
    MSG_ENVELOPE_REQ = 0x3F,     // ESP32 -> Daisy: min/max envelope for a frame window
    // CV calibration (Stage A analog path - analog-voice-board.md §3)
    MSG_CV_CAL_SET = 0x40,   // ESP32 -> Daisy: apply (and optionally persist) one group's cal
    MSG_CV_CAL_GET = 0x41,   // ESP32 -> Daisy: request one group's cal
    MSG_CV_CAL_RESP = 0x42,  // Daisy -> ESP32: one group's cal (reply to SET and GET)
    MSG_CV_TEST = 0x43,      // ESP32 -> Daisy: override CVs with fixed values (cal procedure)
    // Reply to MSG_ENVELOPE_REQ. Not adjacent to the request because the
    // 0x3F..0x43 run was already taken by CV calibration when the envelope
    // path was added; the pair is documented rather than renumbered, since
    // renumbering a shipped id is worse than a gap.
    MSG_ENVELOPE_CHUNK = 0x44,  // Daisy -> ESP32: one run of envelope columns

    // Which loaded sample notes address, and freeing them again.
    //
    // Until these existed the backend had no concept of a *selected* sample:
    // OnNoteOn just took the most recently loaded playable one. That made the
    // keyboard and the edit page's preview unaddressable - load a second sample
    // and the first became unreachable - and left no way to reclaim its RAM.
    MSG_SAMPLE_SELECT = 0x45,  // ESP32 -> Daisy: sample that notes trigger
    MSG_SAMPLE_UNLOAD = 0x46,  // ESP32 -> Daisy: free a loaded sample
    // Backend-authoritative Track/Voice binding state. A request addresses one
    // Track (or all Tracks); replies are one compact state record per Track.
    MSG_TRACK_BINDING_REQ = 0x47,  // ESP32 -> Daisy: request Track binding state
    MSG_TRACK_BINDING = 0x48,      // Daisy -> ESP32: Track binding state
    // The Sample Pool is paged, not mirrored (track-and-patch-model.md §4):
    // 1024 records is more than the link should push eagerly and more than
    // the frontend wants to hold. One request names a window of resident
    // records in registry order; ONE reply carries the whole window, so a
    // 20-row page cannot be lost to the backend's 4-deep TX queue the way
    // 20 separate MSG_SAMPLE_META would be.
    MSG_SAMPLE_META_PAGE_REQ = 0x49,  // ESP32 -> Daisy: {first, count}
    MSG_SAMPLE_META_PAGE = 0x4A,      // Daisy -> ESP32: header + count records
    MSG_SAMPLE_AUDITION = 0x4B,       // ESP32 -> Daisy: stream one Pool id without binding a Track
    // Sequencer / transport / MIDI clock (Phase 2; docs/features/sequencer.md,
    // midi-sync-tempo-follower.md, melodic-sequencing.md). ID block reserved in
    // docs/features/inter-mcu-protocol.md - do not assign outside this block.
    MSG_SEQ_TRANSPORT = 0x50,     // E->D: play/stop/continue, tempo, clock source, input mode
    MSG_SEQ_NOTES = 0x88,         // E->D single-step request / D->E melodic lane snapshot
    MSG_SEQ_PATTERN_OP = 0x51,    // E->D: small idempotent pattern edits (step/track/pattern)
    MSG_SEQ_PATTERN_SYNC = 0x52,  // E->D page request / D->E page snapshot
    MSG_SEQ_PLAYHEAD = 0x53,      // D->E: playhead/step/sync feedback (coalesced)
    MSG_MIDI_CLOCK_EVENT = 0x55,  // E->D: forwarded MIDI real-time clock/transport byte
    MSG_MIDI_CC = 0x56,           // E->D: forwarded MIDI control change
    MSG_SEQ_CLOCK_OUT = 0x57,     // D->E: MIDI clock/transport for the ESP32 to serialize outbound
    MSG_SEQ_SONG_OP = 0x58,       // E->D: Project Song arrangement and playback
    MSG_SEQ_SONG_STATUS = 0x59,   // D->E: arrangement and callback play position
    MSG_SEQ_FILE_OP = 0x5A,       // E->D: named pattern save/load/new or retained status request
    MSG_SEQ_FILE_STATUS = 0x5B,   // D->E: foreground job and retained completion
    MSG_SEQ_SLOT_OP = 0x5C,       // E->D: Project Pattern slot management
    MSG_SEQ_SLOT_EDIT = 0x5E,     // E->D: edit guarded by active Pattern identity
    MSG_SEQ_SLOT_PAGE = 0x5F,     // E->D page request / D->E identity plus page
    MSG_SEQ_SLOT_STATUS = 0x5D,   // D->E: selected slot and retained completion
    // Voice browser/load lifecycle (voice-model.md §6).
    MSG_VOICE_OP = 0x60,              // E->D: inspect or load one voice file
    MSG_VOICE_STATUS = 0x61,          // D->E: inspection result and load progress
    MSG_VOICE_ZONE_SYNC = 0x62,       // D->E: Voice pad map and retained edit result
    MSG_VOICE_PAD_SOUND_OP = 0x65,    // E->D: read/edit one pad's sound overrides
    MSG_VOICE_PAD_SOUND_SYNC = 0x66,  // D->E: effective values and retained completion
    MSG_TRACK_STATE_REQ = 0x64,       // E->D: request selected Track settings
    MSG_VOICE_KEY_MAP_OP = 0x68,      // E->D: read/edit keyboard zone map
    MSG_VOICE_OSC_OP = 0x6A,          // E->D: oscillator read/settings
    MSG_VOICE_OSC_SYNC = 0x6B,        // D->E: authoritative oscillator settings
    MSG_VOICE_MOD_OP = 0x6C,          // E->D: envelope and matrix edits
    MSG_VOICE_LFO_OP = 0x6E,          // E->D: Voice LFO edit/read
    MSG_VOICE_LFO_SYNC = 0x6F,        // D->E: both Voice LFO settings
    MSG_VOICE_MOD_SYNC = 0x6D,        // D->E: authoritative envelopes/matrix
    MSG_VOICE_KEY_MAP_SYNC = 0x69,    // D->E: 32 stable slots, revision and edit outcome
    MSG_TRACK_STATE = 0x67,           // D->E: authoritative Track settings and binding
    MSG_TRACK_OP = 0x63,              // E->D: one Track setting (track-and-patch-model.md §2)
    // Mixer (output-routing-and-mixer.md §4). 0x70-0x7F is the recording /
    // mix / scenes block reserved in features/inter-mcu-protocol.md.
    MSG_REC_OP = 0x70,         // E->D: correlated recording session operation
    MSG_REC_STATUS = 0x71,     // D->E: retained recording status and take identity
    MSG_MIX_OP = 0x78,         // E->D: one mixer control change
    MSG_MIX_METERS = 0x79,     // D->E: per-track peak, while the mixer page is open
    MSG_MIX_STATE_REQ = 0x7B,  // E->D: correlated selected Track mix read
    MSG_MIX_STATE = 0x7C,      // D->E: foreground-owned accepted mix settings
    MSG_SCENE_OP = 0x7A,       // E->D: Project Scene store/recall/read
    MSG_SCENE_STATUS = 0x7D,   // D->E: Scene slots and retained operation result
    MSG_VOICE_EDIT_OP = 0x80,  // E->D: sound undo/apply/filter/amp
    // 0x85 reserved: retired Bank slot copy/move (protocol 23).
    MSG_BANK_OP = 0x82,          // E->D: Bank open/new/copy and Preset-slot readback
    MSG_MIDI_PROGRAM = 0x84,     // E->D: channel-routed MIDI Program Change
    MSG_BANK_STATUS = 0x83,      // D->E: stable slot and retained operation outcome
    MSG_VOICE_EDIT_SYNC = 0x81,  // D->E: audible sound and retained undo state
    MSG_ALLOC_OP = 0x86,         // E->D: Voice policy or Track override
    MSG_ALLOC_SYNC = 0x87,       // D->E: policy, inheritance and retained edit outcome
    MSG_SAMPLE_FILE_OP = 0x89,   // E->D: standalone sample save/copy and retained status
    MSG_SAMPLE_FILE_STATUS = 0x8A,
    MSG_SAMPLE_SEAM_REQ = 0x8B,
    MSG_SAMPLE_SEAM_STATUS = 0x8C,
    MSG_MIDI_PRESSURE = 0x8D,  // E->D: channel pressure, independent of CC numbers
    MSG_VOICE_ARP_OP = 0x8E,
    MSG_VOICE_ARP_SYNC = 0x8F,
    MSG_GLOBAL_LFO_OP = 0x90,
    MSG_GLOBAL_LFO_SYNC = 0x91,
    MSG_SEQ_LOCK_NOTICE = 0x92,
    MSG_BROWSE_PAGE_REQ = 0x93,  // Correlated directory read, payload version 1
    MSG_BROWSE_PAGE_RESP = 0x94,
    MSG_SAMPLE_LOAD_REQ = 0x95,  // Correlated resident load, payload version 1
    MSG_SAMPLE_LOAD_REPLY = 0x96,
    // 0x97/0x98 reserved: retired Bank Select map (protocol 14).
    MSG_BANK_IMPORT = 0x99,         // E->D: copy selected Bank Presets (and their Voices) in
    MSG_BANK_IMPORT_RESULT = 0x9A,  // D->E: destination Preset slot of every imported Preset
    MSG_BANK_EXPORT = 0x9B,         // E->D: save Presets and their Voices as a new Bank
    MSG_USB_STORAGE_OP = 0x9C,
    MSG_USB_STORAGE_STATUS = 0x9D,
    MSG_SAMPLE_PROCESS_OP = 0x9E,
    MSG_SAMPLE_PROCESS_STATUS = 0x9F,
    // 0xA0-0xAF reserved for offline render jobs (inter-mcu-protocol.md).
    MSG_POOL_PAGE_REQ = 0xB0,     // E->D: read 16 Voice Pool slots
    MSG_POOL_PAGE = 0xB1,         // D->E: those slots plus a whole-Pool generation
    MSG_POOL_OP = 0xB2,           // E->D: identity-checked Pool slot command
    MSG_POOL_STATUS = 0xB3,       // D->E: retained outcome of the last Pool command
    MSG_PRESET_PAGE_REQ = 0xB4,   // E->D: read 16 Preset Pool slots
    MSG_PRESET_PAGE = 0xB5,       // D->E: those slots plus a whole-pool generation
    MSG_PRESET_OP = 0xB6,         // E->D: identity-checked Preset slot command
    MSG_PRESET_STATUS = 0xB7,     // D->E: retained outcome of the last Preset command
    MSG_PRESET_EDIT_OP = 0xB8,    // E->D: read or edit one Preset's refs and globals
    MSG_PRESET_EDIT_SYNC = 0xB9,  // D->E: one whole Preset and the edit outcome
    MSG_VOICE_PREVIEW_OP = 0xBA,  // E->D: leased, reversible resident Voice audition
    MSG_VOICE_PREVIEW_STATUS = 0xBB,
    MSG_ERROR = 0xFF
};

// Daisy-local USB storage. Only control and directory/status data cross the link.
constexpr unsigned USB_STORAGE_ENTRIES = 8;
constexpr uint32_t USB_STORAGE_MAX_BYTES = 512u * 1024u * 1024u;
enum UsbStorageOp : uint8_t {
    USB_STORAGE_GET,
    USB_STORAGE_BROWSE,
    USB_STORAGE_COPY,
    USB_STORAGE_CANCEL
};
enum UsbStorageState : uint8_t {
    USB_STORAGE_OFFLINE,
    USB_STORAGE_WAITING,
    USB_STORAGE_SCANNING,
    USB_STORAGE_READY,
    USB_STORAGE_COPYING,
    USB_STORAGE_DONE,
    USB_STORAGE_FAILED,
    USB_STORAGE_PREPARING,
    USB_STORAGE_FINALIZING
};
enum UsbStorageError : uint8_t {
    USB_STORAGE_OK,
    USB_STORAGE_BUSY,
    USB_STORAGE_STOP_FIRST,
    USB_STORAGE_NOT_READY,
    USB_STORAGE_STALE,
    USB_STORAGE_BAD_FILE,
    USB_STORAGE_EXISTS,
    USB_STORAGE_NO_SPACE,
    USB_STORAGE_IO,
    USB_STORAGE_CANCELLED,
    USB_STORAGE_TIMEOUT,
    USB_STORAGE_RESTART_REQUIRED
};
struct UsbStorageOpMessage {
    uint32_t request_id = 0, target_id = 0, media = 0;
    uint16_t page = 0;
    uint8_t op = USB_STORAGE_GET;
    char path[160]{};  // canonical USB path: 1:/...
} __attribute__((packed));
struct UsbStorageEntry {
    char name[64]{};
    uint8_t directory = 0;
} __attribute__((packed));
struct UsbStorageStatusMessage {
    uint32_t request_id = 0, operation_id = 0, media = 0, copied = 0, total = 0;
    uint16_t page = 0;
    uint8_t state = USB_STORAGE_OFFLINE, error = USB_STORAGE_OK, count = 0, more = 0;
    char path[160]{};
    UsbStorageEntry entries[USB_STORAGE_ENTRIES]{};
} __attribute__((packed));
inline bool UsbStorageName(const char* name, size_t capacity, bool wav) {
    size_t n = 0;
    for (; n < capacity && name[n]; ++n) {
        const auto c = static_cast<uint8_t>(name[n]);
        if (c < 32 || c >= 127 || std::strchr("\\/:*?\"<>|", c))
            return false;
    }
    if (!n || n == capacity || name[0] == '.' || name[0] == ' ' || name[n - 1] == '.' ||
        name[n - 1] == ' ')
        return false;
    return !wav || (n >= 5 && name[n - 4] == '.' && (name[n - 3] == 'w' || name[n - 3] == 'W') &&
                    (name[n - 2] == 'a' || name[n - 2] == 'A') &&
                    (name[n - 1] == 'v' || name[n - 1] == 'V'));
}
inline bool UsbStoragePath(const char (&path)[160]) {
    if (path[0] != '1' || path[1] != ':' || path[2] != '/')
        return false;
    size_t start = 3;
    for (size_t i = 3; i < sizeof(path); ++i) {
        const auto c = static_cast<uint8_t>(path[i]);
        if (!c)
            return i == 3 || (i > start && path[start] != '.' && path[start] != ' ' &&
                              path[i - 1] != '.' && path[i - 1] != ' ');
        if (c == '/') {
            if (i == start || path[start] == '.' || path[start] == ' ' || path[i - 1] == '.' ||
                path[i - 1] == ' ')
                return false;
            start = i + 1;
        } else if (c < 32 || c >= 127 || std::strchr("\\:*?\"<>|", c))
            return false;
    }
    return false;
}
inline bool IsValidUsbStorageOp(const UsbStorageOpMessage& m) {
    return m.request_id && m.op <= USB_STORAGE_CANCEL &&
           (m.op != USB_STORAGE_CANCEL || m.target_id) && (m.op != USB_STORAGE_COPY || m.media) &&
           ((m.op != USB_STORAGE_BROWSE && m.op != USB_STORAGE_COPY) || UsbStoragePath(m.path));
}
inline bool IsValidUsbStorageStatus(const UsbStorageStatusMessage& m) {
    if (!m.request_id || m.state > USB_STORAGE_FINALIZING ||
        m.error > USB_STORAGE_RESTART_REQUIRED || m.count > USB_STORAGE_ENTRIES || m.more > 1 ||
        m.total > USB_STORAGE_MAX_BYTES || m.copied > m.total ||
        !std::memchr(m.path, 0, sizeof(m.path)))
        return false;
    for (unsigned i = 0; i < m.count; ++i)
        if (m.entries[i].directory > 1 ||
            !UsbStorageName(m.entries[i].name, 64, !m.entries[i].directory))
            return false;
    return true;
}
static_assert(sizeof(UsbStorageOpMessage) == 175);
static_assert(sizeof(UsbStorageStatusMessage) == 706);

// Mixer ops (MSG_MIX_OP). One small idempotent verb per change rather than a
// bulk state blob: a project load replays them, and a dropped one is corrected
// by the next touch of that control instead of desynchronising a whole table.
enum MixOp : uint8_t {
    MIX_OP_SET_GAIN = 0x01,       // track, value = centi-dB above the floor
    MIX_OP_SET_PAN = 0x02,        // track, value = pan offset (see MixWireToPan)
    MIX_OP_SET_MUTE = 0x03,       // track, value = 0 or 1
    MIX_OP_SET_MASTER = 0x04,     // value = centi-dB above the floor; track ignored
    MIX_OP_SET_MUTE_MASK = 0x05,  // value = bit per track, 1 = muted; track ignored
    MIX_OP_SUB_METERS = 0x06,     // start MSG_MIX_METERS; value/track ignored
    MIX_OP_UNSUB_METERS = 0x07,   // stop it
    MIX_OP_SET_SOLO_MASK = 0x08,  // bit per audible solo Track; 0 disables Solo, preserves mutes
};

/**
 * One mixer control change (frontend -> backend).
 *
 * `value` is op-dependent and always unsigned, so every encoding is stated
 * where the op is declared above rather than left to the reader:
 *
 * - Gain and master are **centi-dB above the mixer floor**: 0 = silence
 *   (-60 dB), 6600 = +6 dB. An unsigned offset rather than a signed dB value
 *   keeps the field's whole range meaningful and puts silence at 0.
 * - Pan matches PARAM_PAN's existing convention exactly - 0 hard left, 32768
 *   centre, 65535 hard right - because a second pan encoding on the same wire
 *   is how the two ends end up disagreeing about centre.
 *
 * MUTE_MASK changes stored Track mutes atomically. SOLO_MASK is a separate
 * temporary selection: zero disables Solo, otherwise only selected Tracks
 * are audible (subject to their own mute). One message avoids intermediate
 * states, and clearing Solo never erases user mute settings.
 */
struct MixOpMessage {
    uint8_t op;      // MixOp
    uint8_t track;   // 0..15; ignored by master/mask/meter ops
    uint16_t value;  // op-dependent; see above

    MixOpMessage() : op(0), track(0), value(0) {}
    MixOpMessage(uint8_t op_, uint8_t track_, uint16_t value_)
        : op(op_), track(track_), value(value_) {}
} __attribute__((packed));

// Readback is the foreground-owned accepted target, applied by the existing
// immutable mixer handoff at the next audio block. It is not ramp telemetry.
constexpr uint8_t MIX_MASTER_TRACK = 0xFF;  // read master gain; pan=center, mute=0

struct MixStateRequest {
    uint32_t request_id = 0;
    uint8_t track = 0;
} __attribute__((packed));

struct MixStateMessage {
    uint32_t request_id = 0;
    uint8_t track = 0;
    uint8_t valid = 0;
    uint16_t gain = 6000;
    uint16_t pan = 32768;
    uint8_t mute = 0;
} __attribute__((packed));
static_assert(sizeof(MixStateRequest) == 5, "Mixer request wire layout");
static_assert(sizeof(MixStateMessage) == 11, "Mixer state wire layout");

inline bool IsValidMixState(const MixStateMessage& m) {
    return m.request_id != 0 && m.valid == 1 && m.gain <= 6600 &&
           ((m.track < 16 && m.mute <= 1) ||
            (m.track == MIX_MASTER_TRACK && m.pan == 32768 && m.mute == 0));
}

constexpr uint8_t SCENE_CAPACITY = 8;
constexpr uint8_t SCENE_NAME_BYTES = 24;
constexpr uint8_t SCENE_NONE = 0xff;
enum SceneOp : uint8_t { SCENE_GET, SCENE_STORE, SCENE_RECALL, SCENE_CLEAR };
enum SceneError : uint8_t {
    SCENE_OK,
    SCENE_BUSY,
    SCENE_EMPTY,
    SCENE_BAD_NAME,
    SCENE_NO_MEMORY,
    SCENE_NOT_READY,
    SCENE_CANCELLED
};
struct SceneOpMessage {
    uint32_t request_id = 0;
    uint8_t op = SCENE_GET, slot = 0;
    char name[SCENE_NAME_BYTES]{};  // STORE: explicit snapshot name
} __attribute__((packed));
struct SceneStatusMessage {
    uint32_t request_id = 0, active_request_id = 0, completed_request_id = 0;
    uint8_t busy = 0, completed_op = SCENE_GET, error = SCENE_OK;
    uint8_t used_mask = 0, active_scene = SCENE_NONE, queued_scene = SCENE_NONE;
    char names[SCENE_CAPACITY][SCENE_NAME_BYTES]{};
} __attribute__((packed));
static_assert(sizeof(SceneOpMessage) == 30 && sizeof(SceneStatusMessage) == 210,
              "Scene wire layout");
inline bool IsValidSceneOp(const SceneOpMessage& m) {
    return m.request_id && m.op <= SCENE_CLEAR && m.slot < SCENE_CAPACITY &&
           std::memchr(m.name, 0, sizeof(m.name));
}
inline bool IsValidSceneStatus(const SceneStatusMessage& m) {
    if (!m.request_id || m.busy > 1 || bool(m.busy) != bool(m.active_request_id) ||
        m.completed_op > SCENE_CLEAR || m.error > SCENE_CANCELLED ||
        (m.active_scene != SCENE_NONE && m.active_scene >= SCENE_CAPACITY) ||
        (m.queued_scene != SCENE_NONE && m.queued_scene >= SCENE_CAPACITY))
        return false;
    for (const auto& name: m.names)
        if (!std::memchr(name, 0, sizeof(name)))
            return false;
    return true;
}

/// Tracks a MixMetersMessage reports on. Matches WaveX::Mix::kNumTracks and
/// the voice slot count; static_asserted where they meet.
#define WAVEX_MIX_TRACKS 16

/**
 * Per-track peak (backend -> frontend), sent only while the mixer page has
 * subscribed. Each byte is a log-mapped peak with 0 reserved for true silence
 * - see WaveX::Mix::PeakToMeterByte, which both ends must use so the bar drawn
 * matches the level measured.
 *
 * Master stereo meters stay on MSG_METER_PUSH; this does not replace them.
 */
struct MixMetersMessage {
    uint8_t peak[WAVEX_MIX_TRACKS];

    MixMetersMessage() {
        for (uint8_t i = 0; i < WAVEX_MIX_TRACKS; ++i) {
            peak[i] = 0;
        }
    }
} __attribute__((packed));

// Control change parameters
enum ControlParameter : uint8_t {
    PARAM_VOLUME = 0x01,
    PARAM_FILTER_CUTOFF = 0x02,
    PARAM_FILTER_RESONANCE = 0x03,
    PARAM_ENVELOPE_ATTACK = 0x04,
    PARAM_ENVELOPE_DECAY = 0x05,
    PARAM_ENVELOPE_SUSTAIN = 0x06,
    PARAM_ENVELOPE_RELEASE = 0x07,
    // Sample-stage controls. Added with the Voice page: the chain it draws
    // starts at the sample (pitch, pan, gain), and shipping two of those three
    // as controls the protocol cannot carry would repeat the "drawn but inert"
    // problem the sample edit page already had.
    PARAM_PAN = 0x08,    // 0 = hard left, 32768 = centre, 65535 = hard right
    PARAM_PITCH = 0x09,  // semitone offset, 32768 = no transposition
    PARAM_MODULATION_MATRIX = 0x0A,
    // Per-trigger controls (parameter locks); full uint16_t normalized range.
    // Start offsets stay inside the resolved region, leaving two playable frames.
    PARAM_SAMPLE_START = 0x0D,
    PARAM_LOOP_START = 0x0E,
    PARAM_GAIN = 0x0F,  // 0..2 times the resolved zone gain; 32768 is unity
    // 0x0B..0x0C and 0x10..0x15 remain reserved.
    //
    // These two used to be 0x08 and 0x09: the same values as PARAM_PAN and
    // PARAM_PITCH, in the same enum. Harmless only because nothing has ever
    // sent or handled them - the Voice page sends PAN/PITCH and the engine's
    // switch has cases for PAN/PITCH, so the duplicates were dead aliases
    // rather than a live mis-route. Moved clear of both the live ids and the
    // reserved block so the collision cannot come back the day an LFO is
    // wired up. PAN and PITCH keep their wire values, so this is not a
    // wire-format change.
    PARAM_LFO_RATE = 0x16,
    PARAM_LFO_DEPTH = 0x17
};

// Common string limits (used by multiple messages)
static const size_t FILE_NAME_MAX = 48;
// One path bound for the whole system: the wire, the SFZ importer's resolved
// paths, the Pool's stored path and the .wxv's stored path all use it.
//
// It was 96 while three different numbers coexisted - 96 here, 200 in the SFZ
// importer, 255 for a FatFs long name - so the importer could build a path the
// wire could not carry and the Pool could not store. A sample library nested a
// few folders deep exceeds 96 easily, and a truncated path is not a shorter
// path, it is one that opens nothing.
//
// 256 is chosen against FatFs's 255-character long-name limit rather than any
// message's convenience: a request carrying one simply lands in a larger
// packet class, which the size-driven selector already handles.
static const size_t BROWSE_PATH_MAX = 256;

namespace detail {
// Bounded, always-null-terminated string copy for fixed-size wire char arrays.
// dest_size must be the full array size (including the byte reserved for '\0').
inline void CopyWireString(char* dest, size_t dest_size, const char* src) {
    if (!dest || dest_size == 0)
        return;
    if (!src) {
        dest[0] = '\0';
        return;
    }
    size_t i = 0;
    for (; i < dest_size - 1 && src[i] != '\0'; ++i) {
        dest[i] = src[i];
    }
    dest[i] = '\0';
}

// Zero a wire struct without pulling <cstring> into this header, which is
// included by both the Daisy and ESP32 builds.
inline void ZeroWire(void* dest, size_t size) {
    uint8_t* p = static_cast<uint8_t*>(dest);
    for (size_t i = 0; i < size; ++i) {
        p[i] = 0;
    }
}
}  // namespace detail

// All message structs below are wire formats sent verbatim over SPI/UART: keep
// them packed, standard-layout, and free of virtual functions. Each has a
// zero-initializing default constructor (for the "declare then Parse() into
// it" pattern) and a named-argument constructor. Having any user-declared
// constructor makes the type a non-aggregate, so `Type x = {a, b, c};` /
// designated-initializer construction no longer compiles — construct with
// `Type x(a, b, c);` instead. This is deliberate: it forces every call site to
// be updated (and re-checked) whenever a field is added, reordered, or a
// reserved slot is repurposed, instead of silently reinterpreting positional
// braces.

// Control change message
struct ControlChangeMessage {
    uint8_t parameter;  // ControlParameter
    uint8_t channel;    // 0-15
    uint16_t value;

    ControlChangeMessage() : parameter(0), channel(0), value(0) {}
    ControlChangeMessage(uint8_t parameter_, uint8_t channel_, uint16_t value_)
        : parameter(parameter_), channel(channel_), value(value_) {}
} __attribute__((packed));

/**
 * How a note is addressed (track-and-patch-model.md §2.2).
 *
 * A note from the MIDI input carries a **channel**; a note from an internal
 * source (Play grid, sequencer, arpeggiator) is addressed to a **Track**.
 * These are different things and the wire has to say which, or the backend
 * cannot route: with `midi_in` per Track, one MIDI channel may reach several
 * Tracks (a layer) while an internal note must reach exactly one.
 *
 * Bit 7 of `NoteMessage::channel` carries that distinction:
 *   set   -> bits 0-3 are a Track index (internal sources always set it)
 *   clear -> bits 0-3 are a MIDI channel (the ESP32 MIDI task never sets it)
 *
 * Backward-compatible by construction: a build that predates this masks
 * `& 0x0F` and sees exactly today's behaviour, so PROTOCOL_VERSION does not
 * move. Bits 4-6 stay reserved (0).
 */
static const uint8_t NOTE_ADDR_TRACK = 0x80;
static const uint8_t NOTE_ADDR_INDEX_MASK = 0x0F;

/// True when `channel` addresses a Track rather than a MIDI channel.
inline bool NoteAddressesTrack(uint8_t channel) {
    return (channel & NOTE_ADDR_TRACK) != 0;
}

/// The Track index or MIDI channel carried in `channel`, without the flag.
inline uint8_t NoteAddressIndex(uint8_t channel) {
    return channel & NOTE_ADDR_INDEX_MASK;
}

/// Encode a Track-addressed note channel (internal sources).
inline uint8_t NoteChannelForTrack(uint8_t track) {
    return static_cast<uint8_t>(NOTE_ADDR_TRACK | (track & NOTE_ADDR_INDEX_MASK));
}

// Note message
struct NoteMessage {
    uint8_t note;      // MIDI note number
    uint8_t velocity;  // 0-127
    uint8_t channel;   // Addressing byte: see NOTE_ADDR_TRACK above. Bit 7
                       // set -> bits 0-3 are a Track index; clear -> bits
                       // 0-3 are the MIDI channel the note arrived on, and
                       // the backend routes it to every Track listening on
                       // that channel.
    uint8_t reserved;  // Reserved for future use

    NoteMessage() : note(0), velocity(0), channel(0), reserved(0) {}
    NoteMessage(uint8_t note_, uint8_t velocity_, uint8_t channel_)
        : note(note_), velocity(velocity_), channel(channel_), reserved(0) {}
} __attribute__((packed));

// Sample load message
struct SampleLoadMessage {
    uint16_t sample_id;               // Unique sample identifier
    uint32_t sample_size;             // Size in bytes (optional hint; Daisy re-reads)
    uint16_t sample_rate;             // Sample rate in Hz (optional hint; Daisy re-reads)
    uint8_t channels;                 // Number of channels (1 or 2) (optional hint)
    uint8_t bit_depth;                // Bit depth (16 or 24) (optional hint)
    char path[BROWSE_PATH_MAX] = {};  // Absolute/normalized path on Daisy SD

    SampleLoadMessage() : sample_id(0), sample_size(0), sample_rate(0), channels(0), bit_depth(0) {
        path[0] = '\0';
    }
    SampleLoadMessage(uint16_t sample_id_,
                      uint32_t sample_size_,
                      uint16_t sample_rate_,
                      uint8_t channels_,
                      uint8_t bit_depth_,
                      const char* path_)
        : sample_id(sample_id_),
          sample_size(sample_size_),
          sample_rate(sample_rate_),
          channels(channels_),
          bit_depth(bit_depth_) {
        detail::CopyWireString(path, sizeof(path), path_);
    }
} __attribute__((packed));

// Sample control message
enum SampleCtrlCmd : uint8_t {
    SAMPLE_REC_START = 1,
    SAMPLE_REC_STOP = 2,
    SAMPLE_PLAY_START = 3,
    SAMPLE_PLAY_STOP = 4
};
struct SampleCtrlMessage {
    uint8_t slot;  // 0 for now
    uint8_t cmd;   // SampleCtrlCmd
    float rate;    // playback rate (1.0 = normal)

    SampleCtrlMessage() : slot(0), cmd(0), rate(1.0f) {}
    SampleCtrlMessage(uint8_t slot_, uint8_t cmd_, float rate_)
        : slot(slot_), cmd(cmd_), rate(rate_) {}
} __attribute__((packed));

// Data request message (ESP32 → Daisy: request queued data)
struct DataRequestMessage {
    uint8_t request_type;  // 0 = any data, 1 = meter data, 2 = wave data
    uint8_t reserved[3];   // Reserved for future use

    DataRequestMessage() : request_type(0), reserved{0, 0, 0} {}
    explicit DataRequestMessage(uint8_t request_type_)
        : request_type(request_type_), reserved{0, 0, 0} {}
} __attribute__((packed));

// Status request/response categories
enum StatusCategory : uint8_t {
    STATUS_CATEGORY_GENERAL = 0,
    STATUS_CATEGORY_SAMPLE_MEM = 1,
};

// Status request (ESP32 -> Daisy)
struct StatusRequestMessage {
    uint8_t category;  // StatusCategory
    uint8_t reserved[3];

    StatusRequestMessage() : category(0), reserved{0, 0, 0} {}
    explicit StatusRequestMessage(uint8_t category_) : category(category_), reserved{0, 0, 0} {}
} __attribute__((packed));

// Meter push (backend->frontend) - stereo version
struct MeterPushMessage {
    uint16_t rms_left;    // Left channel RMS (0-32767)
    uint16_t rms_right;   // Right channel RMS (0-32767)
    uint16_t peak_left;   // Left channel peak (0-32767)
    uint16_t peak_right;  // Right channel peak (0-32767)

    MeterPushMessage() : rms_left(0), rms_right(0), peak_left(0), peak_right(0) {}
    MeterPushMessage(uint16_t rms_left_,
                     uint16_t rms_right_,
                     uint16_t peak_left_,
                     uint16_t peak_right_)
        : rms_left(rms_left_),
          rms_right(rms_right_),
          peak_left(peak_left_),
          peak_right(peak_right_) {}
} __attribute__((packed));

// Stream the Pool sample's card file with its authoritative edits. No Track
// is read or changed. id 0/unknown/missing-path fails without replacing the
// current audition; MSG_SAMPLE_STOP_REQ stops the singleton audition stream.
struct SampleAuditionMessage {
    uint16_t sample_id;
    SampleAuditionMessage() : sample_id(0) {}
    explicit SampleAuditionMessage(uint16_t id) : sample_id(id) {}
} __attribute__((packed));
static_assert(sizeof(SampleAuditionMessage) == 2, "audition carries the full Pool id");

// Binds `sample_id` for playback on `slot` (0..15, the same voice slot
// MSG_NOTE_ON's channel & 0x0F addresses - voice-model.md's numbering).
// sample_id 0 clears that slot's binding: its note-on then drops rather than
// falling back to "whatever was most recently loaded, on any channel", which
// was this message's original (single, engine-global) behaviour before
// per-slot addressing existed (roadmap Phase 2.5 item 1, "retire the
// fallback").
struct SampleSelectMessage {
    uint16_t sample_id;
    uint8_t slot;
    uint8_t reserved;

    SampleSelectMessage() : sample_id(0), slot(0), reserved(0) {}
    SampleSelectMessage(uint16_t sample_id_, uint8_t slot_)
        : sample_id(sample_id_), slot(slot_), reserved(0) {}
} __attribute__((packed));

// The frontend must never infer whether a Track is playable from the samples
// it happened to load or select locally: an SFZ Voice has its own resident
// sample table, and a select can be refused while that Voice owns the Track.
// These values describe the Daisy's actual Track binding.
enum TrackBindingState : uint8_t {
    TRACK_BINDING_EMPTY = 0,
    TRACK_BINDING_SAMPLE = 1,
    TRACK_BINDING_PATCH = 2,
    TRACK_BINDING_LOADING = 3,
};

struct TrackBindingReqMessage {
    // 0..15 selects one Track; 0xFF requests one reply for every Track.
    uint8_t track;
    uint8_t reserved[3];

    TrackBindingReqMessage() : track(0xFF), reserved{0, 0, 0} {}
    explicit TrackBindingReqMessage(uint8_t track_) : track(track_), reserved{0, 0, 0} {}
} __attribute__((packed));

// How many bytes of a Track's bound-voice name ride the wire. Matches
// AudioEngine::kVoiceNameBytes on the backend.
#define WAVEX_TRACK_BINDING_NAME_BYTES 24

struct TrackBindingMessage {
    uint8_t track;       // 0..15, the Track a NoteMessage addresses today
    uint8_t state;       // TrackBindingState
    uint16_t sample_id;  // valid only for TRACK_BINDING_SAMPLE
    // What to call what is bound, NUL-terminated. For a Voice this is the
    // .sfz basename, which the frontend cannot derive any other way: an
    // import's samples are private to the loader and never pushed as
    // MSG_SAMPLE_META. Empty for a bare sample, whose name the frontend
    // already holds in its metadata cache, and empty while loading if the
    // backend has not stamped one yet.
    char name[WAVEX_TRACK_BINDING_NAME_BYTES] = {};
    // Protocol 14: the Voice Pool slot the Track references (0..127), or
    // 0xFF for none. Lets Bank import preview which Tracks a replacement moves.
    uint8_t pool_slot = 0xFF;
    // Protocol 20: PoolSoundMode of the bound Voice (0 keys, 1 kit); 0 when
    // nothing is bound. The sequencer page chooses its row view from this.
    uint8_t mode = 0;
    // Protocol 21: the Preset Pool slot the Track binds (0..127), or 0xFF for
    // none. `name` is that Preset's name and `pool_slot` its first ref's Voice.
    uint8_t preset_slot = 0xFF;
    // The identity of that Preset, so a command can name what the Track plays
    // now (PresetOpMessage::track_id) without the frontend mirroring the pool.
    // Both are zero when no Preset is bound.
    uint32_t preset_id = 0;
    uint32_t preset_revision = 0;
    // Protocol 24: the boot-scoped identity and name of the Voice at `pool_slot`
    // (the Preset's first ref), so the frontend's Voice cursor can address and
    // label it without mirroring the Voice Pool. Zero / empty when no Voice is bound.
    uint32_t voice_id = 0;
    char voice_name[WAVEX_TRACK_BINDING_NAME_BYTES] = {};
    // Every ref of the bound Preset, in order: the Voice Pool slot each names (the
    // first is `pool_slot`). Tells a Voice editor whether the Voice it edits is one
    // this Track plays. `ref_count` is 0 when no Preset is bound.
    uint8_t ref_count = 0;
    uint8_t ref_voices[kMaxPresetRefs] = {};

    TrackBindingMessage() : track(0), state(TRACK_BINDING_EMPTY), sample_id(0), name{} {}
    TrackBindingMessage(uint8_t track_, uint8_t state_, uint16_t sample_id_ = 0)
        : track(track_), state(state_), sample_id(sample_id_), name{} {}
} __attribute__((packed));

// Frees a loaded sample's RAM. Voices sounding from it are stopped first;
// sample_id 0 is rejected rather than treated as a wildcard, because "unload
// everything" should be an explicit decision, not a default-constructed one.
struct SampleUnloadMessage {
    uint16_t sample_id;

    SampleUnloadMessage() : sample_id(0) {}
    explicit SampleUnloadMessage(uint16_t id) : sample_id(id) {}
} __attribute__((packed));

struct FileEntryWire {
    uint8_t is_dir;
    uint32_t size_bytes;
    char name[FILE_NAME_MAX] = {};
    // WAV metadata (only valid for audio files)
    uint32_t sample_rate;      // 0 if not a WAV file or unknown
    uint16_t channels;         // 0 if not a WAV file or unknown
    uint16_t bits_per_sample;  // 0 if not a WAV file or unknown
    uint32_t duration_ms;      // Duration in milliseconds (0 if unknown)

    FileEntryWire()
        : is_dir(0),
          size_bytes(0),
          sample_rate(0),
          channels(0),
          bits_per_sample(0),
          duration_ms(0) {
        name[0] = '\0';
    }
    FileEntryWire(uint8_t is_dir_,
                  uint32_t size_bytes_,
                  const char* name_,
                  uint32_t sample_rate_ = 0,
                  uint16_t channels_ = 0,
                  uint16_t bits_per_sample_ = 0,
                  uint32_t duration_ms_ = 0)
        : is_dir(is_dir_),
          size_bytes(size_bytes_),
          sample_rate(sample_rate_),
          channels(channels_),
          bits_per_sample(bits_per_sample_),
          duration_ms(duration_ms_) {
        detail::CopyWireString(name, sizeof(name), name_);
    }
} __attribute__((packed));

// BROWSE_REQ retains [start_index][NUL-terminated path]. A trailing
// filter byte is optional; legacy requests list all supported audio files.
// This directory limit matches the device's browser path/cache storage.
static constexpr size_t BROWSE_DIRECTORY_PATH_MAX = 96;
// Bounded listing including the parent entry; versioned pages use 16-bit cursors.
static constexpr size_t BROWSE_DIRECTORY_ENTRY_LIMIT = 500;
enum class BrowseFilter : uint8_t {
    All = 0,
    Samples = 1,
    Voices = 2,
    Drum = 3,
    Bass,
    Lead,
    Pad,
    Keys,
    Fx,
    Vocal,
    Loop,
    Banks,
    Projects,
    Patterns
};
inline uint8_t BrowseTagMask(BrowseFilter filter) {
    const auto value = static_cast<uint8_t>(filter);
    return value >= 3 && value <= 10 ? VoiceTags::Mask(value - 3) : 0;
}
inline bool BrowseFilterValid(BrowseFilter filter) {
    return static_cast<uint8_t>(filter) <= static_cast<uint8_t>(BrowseFilter::Patterns);
}
inline bool BrowseExtensionEquals(const char* name, const char* suffix) {
    if (!name || !suffix)
        return false;
    const char* dot = nullptr;
    for (const char* p = name; *p; ++p)
        if (*p == '.')
            dot = p;
    if (!dot)
        return false;
    while (*dot && *suffix) {
        char c = *dot++;
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c + ('a' - 'A'));
        if (c != *suffix++)
            return false;
    }
    return !*dot && !*suffix;
}
// Copies `name` without the trailing `suffix` (".wxp") into `out`, the way
// saved files are shown and loaded by name. False when the extension does not
// match, the stem is empty, or it does not fit with its terminator.
inline bool BrowseStemOf(const char* name, const char* suffix, char* out, size_t capacity) {
    if (!out || !capacity || !BrowseExtensionEquals(name, suffix))
        return false;
    size_t n = 0, ext = 0;
    while (name[n])
        ++n;
    while (suffix[ext])
        ++ext;
    n -= ext;
    if (!n || n >= capacity)
        return false;
    for (size_t i = 0; i < n; ++i)
        out[i] = name[i];
    out[n] = '\0';
    return true;
}
inline bool IsVoiceFileName(const char* name) {
    return BrowseExtensionEquals(name, ".wxv") || BrowseExtensionEquals(name, ".sfz");
}
// Saved-file listings (Banks, Projects, Patterns) show files only: a Project's
// same-named sounds folder is not a choice and must not use the listing budget.
inline bool BrowseFilterListsFilesOnly(BrowseFilter filter) {
    return filter == BrowseFilter::Banks || filter == BrowseFilter::Projects ||
           filter == BrowseFilter::Patterns;
}
inline bool BrowseFileMatches(const char* name, BrowseFilter filter) {
    if (!BrowseFilterValid(filter))
        return false;
    if (filter == BrowseFilter::Banks)
        return BrowseExtensionEquals(name, ".wxb");
    if (filter == BrowseFilter::Projects)
        return BrowseExtensionEquals(name, ".wxp");
    if (filter == BrowseFilter::Patterns)
        return BrowseExtensionEquals(name, ".wxpat");
    return (static_cast<uint8_t>(filter) < 2 && BrowseExtensionEquals(name, ".wav")) ||
           (filter != BrowseFilter::Samples && IsVoiceFileName(name));
}
inline size_t EncodeBrowseRequest(uint8_t* out,
                                  size_t capacity,
                                  const char* path,
                                  uint8_t start_index,
                                  BrowseFilter filter = BrowseFilter::All) {
    if (!out || !path || !BrowseFilterValid(filter))
        return 0;
    size_t n = 0;
    while (n < BROWSE_DIRECTORY_PATH_MAX && path[n])
        ++n;
    if (!n || n == BROWSE_DIRECTORY_PATH_MAX)
        return 0;
    const size_t bytes = n + 2 + (filter != BrowseFilter::All ? 1 : 0);
    if (bytes > capacity)
        return 0;
    out[0] = start_index;
    for (size_t i = 0; i <= n; ++i)
        out[i + 1] = static_cast<uint8_t>(path[i]);
    if (filter != BrowseFilter::All)
        out[n + 2] = static_cast<uint8_t>(filter);
    return bytes;
}
inline bool DecodeBrowseRequest(const uint8_t* payload,
                                size_t size,
                                uint8_t& start_index,
                                char (&path)[BROWSE_DIRECTORY_PATH_MAX],
                                BrowseFilter& filter) {
    if (!payload || size < 3)
        return false;
    size_t n = 0;
    while (n + 1 < size && payload[n + 1] && n < BROWSE_DIRECTORY_PATH_MAX)
        ++n;
    if (!n || n >= BROWSE_DIRECTORY_PATH_MAX || n + 1 >= size || size > n + 3)
        return false;
    filter = size == n + 3 ? static_cast<BrowseFilter>(payload[n + 2]) : BrowseFilter::All;
    if (!BrowseFilterValid(filter))
        return false;
    start_index = payload[0];
    for (size_t i = 0; i <= n; ++i)
        path[i] = static_cast<char>(payload[i + 1]);
    return true;
}

struct BrowseRespHeader {
    uint32_t total_count;
    uint8_t n;

    BrowseRespHeader() : total_count(0), n(0) {}
    BrowseRespHeader(uint32_t total_count_, uint8_t n_) : total_count(total_count_), n(n_) {}
} __attribute__((packed));

// Sample status (playback or load notifications). `state` values:
// Additive versioned browsing. Legacy 0x30/0x31 remains available to bench
// clients; UI browsing uses only this pair and validates every page identity.
struct BrowsePageRequest {
    uint32_t request_id = 0;
    uint8_t version = 2;
    uint16_t start_index = 0;
    BrowseFilter filter = BrowseFilter::All;
    char path[BROWSE_DIRECTORY_PATH_MAX] = {};
} __attribute__((packed));
struct BrowsePageHeader {
    uint32_t request_id = 0;
    uint8_t version = 2;
    uint16_t start_index = 0;
    BrowseFilter filter = BrowseFilter::All;
} __attribute__((packed));
static_assert(sizeof(BrowsePageRequest) == 8 + BROWSE_DIRECTORY_PATH_MAX, "browse request size");
static_assert(sizeof(BrowsePageHeader) == 8, "browse correlation header size");
inline bool IsValidBrowsePageRequest(const BrowsePageRequest& m) {
    if (!m.request_id || m.version != 2 || m.start_index >= BROWSE_DIRECTORY_ENTRY_LIMIT ||
        !BrowseFilterValid(m.filter) || !m.path[0])
        return false;
    for (size_t i = 0; i < sizeof(m.path); ++i)
        if (!m.path[i])
            return true;
    return false;
}
// Header is followed by the existing BrowseRespHeader and FileEntryWire array.
inline bool IsValidBrowsePageResponse(const uint8_t* payload, size_t size) {
    if (!payload || size < sizeof(BrowsePageHeader) + sizeof(BrowseRespHeader))
        return false;
    BrowsePageHeader page;
    BrowseRespHeader listing;
    memcpy(&page, payload, sizeof(page));
    memcpy(&listing, payload + sizeof(page), sizeof(listing));
    return page.request_id && page.version == 2 && BrowseFilterValid(page.filter) &&
           page.start_index < BROWSE_DIRECTORY_ENTRY_LIMIT && listing.n <= 20 &&
           listing.total_count <= BROWSE_DIRECTORY_ENTRY_LIMIT &&
           size == sizeof(page) + sizeof(listing) + listing.n * sizeof(FileEntryWire);
}

enum SampleStatusState : uint8_t {
    SAMPLE_STATUS_STOPPED = 0,
    SAMPLE_STATUS_PLAYING = 1,
    SAMPLE_STATUS_ENDED = 2,
    SAMPLE_STATUS_LOAD_COMPLETE = 0x10,  // frames_played = total frames loaded
    SAMPLE_STATUS_LOAD_PROGRESS = 0x11,  // frames_played = percent
    SAMPLE_STATUS_LOAD_FAILED = 0x12,    // frames_played = SampleLoadFailReason
};

// Why a MSG_SAMPLE_LOAD did not complete (track-and-patch-model.md §7). Rides
// SAMPLE_STATUS_LOAD_FAILED's frames_played so the frontend can say what went
// wrong instead of timing out on a spinner. Additive: an old frontend ignores
// the unknown state.
enum SampleLoadFailReason : uint8_t {
    SAMPLE_LOAD_FAIL_NONE = 0,
    SAMPLE_LOAD_FAIL_NO_SDRAM = 1,       // sample memory never came up
    SAMPLE_LOAD_FAIL_OPEN = 2,           // file not found / unreadable
    SAMPLE_LOAD_FAIL_FORMAT = 3,         // not a WAV the voice path can play resident
    SAMPLE_LOAD_FAIL_RAM = 4,            // does not fit the sample pool
    SAMPLE_LOAD_FAIL_READ = 5,           // SD read error mid-load
    SAMPLE_LOAD_FAIL_REGISTRY_FULL = 6,  // too many resident samples
    SAMPLE_LOAD_FAIL_BUSY = 7,           // a voice import owns the sample pool
};

struct SampleStatusMessage {
    uint16_t sample_id;  // logical sample identifier
    uint8_t state;       // SampleStatusState
    uint8_t channels;
    uint32_t sample_rate;
    uint32_t frames_played;  // meaning depends on state, see SampleStatusState

    SampleStatusMessage() : sample_id(0), state(0), channels(0), sample_rate(0), frames_played(0) {}
    SampleStatusMessage(uint16_t sample_id_,
                        uint8_t state_,
                        uint8_t channels_,
                        uint32_t sample_rate_,
                        uint32_t frames_played_)
        : sample_id(sample_id_),
          state(state_),
          channels(channels_),
          sample_rate(sample_rate_),
          frames_played(frames_played_) {}
} __attribute__((packed));

// Resident load identity is separate from the Pool ID. Legacy LOAD/STATUS
// remains supported for bench clients; the frontend uses this versioned pair.
struct SampleLoadRequest {
    uint32_t request_id = 0;
    uint8_t version = 1;
    SampleLoadMessage sample{};
} __attribute__((packed));
struct SampleLoadReply {
    uint32_t request_id = 0;
    uint8_t version = 1;
    SampleStatusMessage status{};
    uint64_t backend_session = 0;  // nonzero boot nonce; never persisted
} __attribute__((packed));
inline bool IsSampleLoadState(uint8_t state) {
    return state == SAMPLE_STATUS_LOAD_COMPLETE || state == SAMPLE_STATUS_LOAD_PROGRESS ||
           state == SAMPLE_STATUS_LOAD_FAILED;
}
inline bool IsValidSampleLoadRequest(const SampleLoadRequest& m) {
    return m.request_id && m.version == 1 && m.sample.path[0] &&
           memchr(m.sample.path, 0, sizeof(m.sample.path));
}
inline bool IsValidSampleLoadReply(const SampleLoadReply& m) {
    if (!m.request_id || m.version != 1 || !IsSampleLoadState(m.status.state))
        return false;
    if (m.status.state == SAMPLE_STATUS_LOAD_COMPLETE)
        return m.status.sample_id != 0;
    if (m.status.state == SAMPLE_STATUS_LOAD_PROGRESS)
        return m.status.frames_played <= 100;
    return m.status.frames_played >= SAMPLE_LOAD_FAIL_NO_SDRAM &&
           m.status.frames_played <= SAMPLE_LOAD_FAIL_BUSY;
}
static_assert(sizeof(SampleLoadRequest) == 5 + sizeof(SampleLoadMessage), "load request size");
static_assert(sizeof(SampleLoadReply) == 25, "load reply size");

// Display-only audio position, absolute source frames. Never an SD read pointer.
struct SamplePlayheadRequest {
    uint32_t request_id = 0;
    uint16_t sample_id = 0, generation = 0;
} __attribute__((packed));
enum SamplePlayheadSource : uint8_t { PLAYHEAD_IDLE, PLAYHEAD_VOICE, PLAYHEAD_STREAM };
struct SamplePlayheadMessage {
    uint32_t request_id = 0;
    uint16_t sample_id = 0, generation = 0;
    uint32_t frame = 0;
    uint8_t source = PLAYHEAD_IDLE;
    uint8_t reserved[3]{};
} __attribute__((packed));
inline bool IsValidSamplePlayheadRequest(const SamplePlayheadRequest& m) {
    return m.request_id && m.sample_id;
}
inline bool IsValidSamplePlayhead(const SamplePlayheadMessage& m) {
    return m.request_id && m.sample_id && m.source <= PLAYHEAD_STREAM && !m.reserved[0] &&
           !m.reserved[1] && !m.reserved[2];
}
static_assert(sizeof(SamplePlayheadRequest) == 8 && sizeof(SamplePlayheadMessage) == 16,
              "Sample playhead wire sizes");

// Sample stop request (now includes slot)
struct SampleStopReqMessage {
    uint8_t slot;         // Slot of currently playing sample (0 for now)
    uint8_t reserved[3];  // Reserved for alignment/future

    SampleStopReqMessage() : slot(0), reserved{0, 0, 0} {}
    explicit SampleStopReqMessage(uint8_t slot_) : slot(slot_), reserved{0, 0, 0} {}
} __attribute__((packed));

// Sample stop response
struct SampleStopRespMessage {
    uint8_t success;      // 1=successfully stopped, 0=failed
    uint8_t reserved[3];  // Reserved for future use

    SampleStopRespMessage() : success(0), reserved{0, 0, 0} {}
    explicit SampleStopRespMessage(uint8_t success_) : success(success_), reserved{0, 0, 0} {}
} __attribute__((packed));

// Storage availability, sent unsolicited by the backend when the SD card is
// mounted or lost. The frontend cannot poll for this - it has no view of the
// card slot - so without it the browser keeps showing a listing for a card
// that is gone, or an empty one for a card that has been re-inserted.
struct StorageStatusMessage {
    uint8_t mounted;      // 1 = mounted and readable, 0 = absent or unusable
    uint8_t reserved[3];  // Reserved for future use

    StorageStatusMessage() : mounted(0), reserved{0, 0, 0} {}
    explicit StorageStatusMessage(uint8_t mounted_) : mounted(mounted_), reserved{0, 0, 0} {}
} __attribute__((packed));

// How a sample's channels are rendered, wherever it is played.
enum SampleChannelMode : uint8_t {
    SAMPLE_CH_AS_RECORDED = 0,  // stereo stays stereo, mono stays mono
    SAMPLE_CH_LEFT = 1,         // left only
    SAMPLE_CH_RIGHT = 2,        // right only
    SAMPLE_CH_MONO_SUM = 3,     // (L+R)/2
};

/**
 * The authoritative per-sample record. Owned by the Daisy, pushed to the
 * frontend on every change (MSG_SAMPLE_META).
 *
 * This exists because the same facts were previously scattered and diverging:
 * geometry arrived incidentally through the browse listing, edit markers went
 * out through MSG_SAMPLE_EDIT_SET with nothing coming back, the streaming
 * audition kept its own copy of the region, VoiceManager ignored markers
 * entirely, and the preview generator silently rendered the left channel. Any
 * playback or display path that needs to know something about a sample reads
 * it from here, so those paths cannot disagree.
 *
 * `generation` increments whenever the AUDIO CONTENT changes (a destructive
 * render), not when markers move - so a waveform cache keyed on
 * (sample_id, generation) survives marker edits and is invalidated by a
 * re-render, which is exactly the desired behaviour.
 */
// De-click applied to a region boundary unless the user asks for something
// else. 1 ms is long enough to turn a step into a slope and short enough to be
// inaudible against a drum transient, whose rise time is 5-20 ms.
static const uint16_t kDefaultDeclickMs = 1;
static constexpr uint8_t kMaxLoopCrossfadeMs = 20;

struct SampleMetadata {
    uint16_t sample_id;
    uint16_t generation;  // waveform revision: PCM or channel mapping, not marker edits
    uint32_t sample_rate;
    uint32_t total_frames;

    // Non-destructive playback edit. Frames, absolute, at the file's rate.
    uint32_t start_frame;
    uint32_t end_frame;  // exclusive; 0 = total_frames
    uint32_t loop_start;
    uint32_t loop_end;    // exclusive; 0 = end_frame
    int16_t gain_db_x10;  // -240..+120

    // Playback-time region fades (roadmap 1.5.6 item 3). Milliseconds at the
    // file's own rate, applied at the region head and tail on BOTH playback
    // paths. Defaults to kDefaultDeclickMs rather than 0: a region that starts
    // mid-waveform starts on a step, and a step is a click - so de-clicking is
    // the default behaviour, visible in this record, and turned off by asking
    // for 0 rather than by being absent.
    uint16_t fade_in_ms;
    uint16_t fade_out_ms;

    uint8_t channels;         // as stored: 1 or 2
    uint8_t bits_per_sample;  // 8 / 16 / 24
    uint8_t loop_enabled;
    uint8_t channel_mode;       // SampleChannelMode
    uint8_t flags;              // SampleMetaFlags
    uint8_t loop_crossfade_ms;  // 0 = off; stereo-linked linear overlap
    // Which Tracks' Voices reference this sample (bit t = Track t) -
    // the Sample Manager's "used by" column, and what decides whether an
    // unbind frees it. Filled by the Pool at send time; ignored on receive.
    uint16_t used_by;

    char name[FILE_NAME_MAX] = {};

    SampleMetadata()
        : sample_id(0),
          generation(0),
          sample_rate(0),
          total_frames(0),
          start_frame(0),
          end_frame(0),
          loop_start(0),
          loop_end(0),
          gain_db_x10(0),
          fade_in_ms(kDefaultDeclickMs),
          fade_out_ms(kDefaultDeclickMs),
          channels(0),
          bits_per_sample(0),
          loop_enabled(0),
          channel_mode(SAMPLE_CH_AS_RECORDED),
          flags(0),
          loop_crossfade_ms(0),
          used_by(0) {
        name[0] = '\0';
    }

    /** Resolves the 0 sentinels against total_frames. Safe on a zeroed record. */
    void Resolve() {
        if (end_frame == 0 || end_frame > total_frames) {
            end_frame = total_frames;
        }
        if (start_frame >= end_frame) {
            start_frame = 0;
        }
        if (loop_end <= start_frame || loop_end > end_frame) {
            loop_end = end_frame;
        }
        if (loop_start < start_frame || loop_start >= loop_end) {
            loop_start = start_frame;
        }
    }
    uint64_t backend_session = 0;  // nonzero boot nonce; never persisted
} __attribute__((packed));

enum SampleMetaFlags : uint8_t {
    SAMPLE_META_RESIDENT = 0x01,  // clear = the record is gone (an unload)
    SAMPLE_META_PINNED = 0x02,    // the user loaded it; only an unload frees it
};

// Recording operates on one owned take. ARM's request ID becomes the take ID;
// later mutations must name that take. GET never replays a mutation.
enum RecordSource : uint8_t { REC_CODEC_STEREO, REC_CODEC_LEFT, REC_CODEC_RIGHT, REC_INTERNAL_MIX };
enum RecordOp : uint8_t {
    REC_GET,
    REC_ARM,
    REC_START,
    REC_STOP,
    REC_SAVE,
    REC_DISCARD,
    REC_AUDITION
};
enum RecordState : uint8_t {
    REC_IDLE,
    REC_ARMED,
    REC_CAPTURING,
    REC_DRAINING,
    REC_READY,
    REC_SAVING
};
enum RecordError : uint8_t {
    REC_OK,
    REC_BUSY,
    REC_STALE,
    REC_BAD_STATE,
    REC_NO_MEMORY,
    REC_OVERFLOW,
    REC_IO,
    REC_EXISTS,
    REC_BAD_NAME
};
struct RecordOpMessage {
    uint32_t request_id = 0, take_id = 0;
    uint32_t max_frames = 48000 * 30;
    uint16_t preroll_ms = 100, threshold = 0;
    uint8_t op = REC_GET, source = REC_CODEC_STEREO, monitor = 0, reserved = 0;
    char name[FILE_NAME_MAX]{};
} __attribute__((packed));
struct RecordStatusMessage {
    uint32_t request_id = 0, active_request_id = 0, completed_request_id = 0, take_id = 0;
    uint32_t frames = 0, max_frames = 0;
    uint16_t sample_id = 0, peak_l = 0, peak_r = 0, threshold = 0, preroll_ms = 0;
    uint16_t rms_l = 0, rms_r = 0;
    uint32_t clip_count = 0;
    uint8_t state = REC_IDLE, source = REC_CODEC_STEREO, error = REC_OK, completed_op = REC_GET;
    uint8_t capture_error = REC_OK, progress = 0, monitor = 0;
    char path[BROWSE_PATH_MAX]{};
} __attribute__((packed));
inline uint8_t RecordChannels(uint8_t source) {
    return source == REC_CODEC_LEFT || source == REC_CODEC_RIGHT ? 1 : 2;
}
inline bool IsValidRecordOp(const RecordOpMessage& m) {
    return m.request_id && m.op <= REC_AUDITION && m.source <= REC_INTERNAL_MIX && m.monitor <= 1 &&
           !m.reserved && m.preroll_ms <= 500 && m.threshold <= 32768 && m.max_frames >= 48000 &&
           m.max_frames <= 48000u * 120u && (m.op == REC_GET || m.op == REC_ARM || m.take_id) &&
           std::memchr(m.name, 0, sizeof(m.name));
}
inline bool IsValidRecordStatus(const RecordStatusMessage& m) {
    return m.request_id && m.state <= REC_SAVING && m.source <= REC_INTERNAL_MIX &&
           m.error <= REC_BAD_NAME && m.capture_error <= REC_BAD_NAME &&
           m.completed_op <= REC_AUDITION && m.frames <= m.max_frames && m.progress <= 100 &&
           m.monitor <= 1 && m.threshold <= 32768 && m.preroll_ms <= 500 &&
           std::memchr(m.path, 0, sizeof(m.path));
}

// Resident PCM edits. One foreground operation and one Undo point; GET never mutates.
enum SampleProcessOp : uint8_t {
    SAMPLE_PROCESS_GET,
    SAMPLE_PROCESS_NORMALIZE,
    SAMPLE_PROCESS_REVERSE,
    SAMPLE_PROCESS_TRIM,
    SAMPLE_PROCESS_GAIN,
    SAMPLE_PROCESS_FADES,
    SAMPLE_PROCESS_EII,
    SAMPLE_PROCESS_UNDO,
    SAMPLE_PROCESS_CANCEL,
    SAMPLE_PROCESS_SAVE,
    SAMPLE_PROCESS_EMAX,
    SAMPLE_PROCESS_DSS1,
    SAMPLE_PROCESS_MIRAGE,
    // DSS-1 capture with the per-patch DAC resolution reduced to N bits.
    SAMPLE_PROCESS_DSS1_10,
    SAMPLE_PROCESS_DSS1_8,
    SAMPLE_PROCESS_DSS1_7,
    SAMPLE_PROCESS_DSS1_6,
    // A/B: bind the other version of the last process (original or processed
    // copy). Both stay resident until Undo, a new process or a binding change.
    SAMPLE_PROCESS_SWAP,
    // Emax captures at the other 8 MHz/N rates (SAMPLE_PROCESS_EMAX is 27,778 Hz).
    SAMPLE_PROCESS_EMAX_10K,
    SAMPLE_PROCESS_EMAX_15K,
    SAMPLE_PROCESS_EMAX_20K,
    SAMPLE_PROCESS_EMAX_31K,
    SAMPLE_PROCESS_EMAX_42K,
    // DSS-1 captures at its other rates (SAMPLE_PROCESS_DSS1 is 32 kHz).
    SAMPLE_PROCESS_DSS1_48K,
    SAMPLE_PROCESS_DSS1_24K,
    SAMPLE_PROCESS_DSS1_16K
};
constexpr uint8_t SAMPLE_PROCESS_LAST = SAMPLE_PROCESS_DSS1_16K;
constexpr bool IsSampleProcessCapture(uint8_t op) {
    return op == SAMPLE_PROCESS_EII || (op >= SAMPLE_PROCESS_EMAX && op <= SAMPLE_PROCESS_DSS1_6) ||
           (op >= SAMPLE_PROCESS_EMAX_10K && op <= SAMPLE_PROCESS_DSS1_16K);
}
constexpr bool IsSampleProcessRender(uint8_t op) {
    return (op >= SAMPLE_PROCESS_NORMALIZE && op <= SAMPLE_PROCESS_EII) ||
           IsSampleProcessCapture(op);
}
enum SampleProcessAb : uint8_t {
    SAMPLE_PROCESS_AB_NONE,
    SAMPLE_PROCESS_AB_ORIGINAL,
    SAMPLE_PROCESS_AB_PROCESSED
};
enum SampleProcessError : uint8_t {
    SAMPLE_PROCESS_OK,
    SAMPLE_PROCESS_BUSY,
    SAMPLE_PROCESS_STALE,
    SAMPLE_PROCESS_NO_MEMORY,
    SAMPLE_PROCESS_INVALID,
    SAMPLE_PROCESS_CANCELLED,
    SAMPLE_PROCESS_IO,
    SAMPLE_PROCESS_EXISTS
};
// The zone is addressed by Voice slot + boot-scoped Voice id (protocol 24).
struct __attribute__((packed)) SampleProcessOpMessage {
    uint32_t request_id = 0, revision = 0, voice_id = 0;
    uint16_t sample_id = 0;
    uint8_t voice = 0, zone = 0, op = SAMPLE_PROCESS_GET;
    char name[FILE_NAME_MAX]{};
};
struct __attribute__((packed)) SampleProcessStatusMessage {
    uint32_t request_id = 0, active_request_id = 0, completed_request_id = 0, revision = 0;
    uint32_t voice_id = 0;
    uint16_t sample_id = 0;
    uint8_t voice = 0, zone = 0;
    uint8_t busy = 0, progress = 0, undo = 0, unsaved = 0;
    uint8_t completed_op = SAMPLE_PROCESS_GET, error = SAMPLE_PROCESS_OK;
    uint8_t ab = SAMPLE_PROCESS_AB_NONE;  // which version of an A/B pair is bound
};
inline bool IsValidSampleProcessOp(const SampleProcessOpMessage& m) {
    return m.request_id && IsValidVoiceAddress(m.voice, m.voice_id) && m.zone < 32 &&
           m.op <= SAMPLE_PROCESS_LAST &&
           (m.op == SAMPLE_PROCESS_GET || m.op == SAMPLE_PROCESS_CANCEL ||
            (m.revision && m.sample_id)) &&
           std::memchr(m.name, 0, sizeof(m.name));
}
inline bool IsValidSampleProcessStatus(const SampleProcessStatusMessage& m) {
    return m.request_id && m.voice < kVoicePoolCapacity && m.zone < 32 && m.busy <= 1 &&
           m.progress <= 100 && m.undo <= 1 && m.unsaved <= 1 &&
           m.completed_op <= SAMPLE_PROCESS_LAST && m.error <= SAMPLE_PROCESS_EXISTS &&
           m.ab <= SAMPLE_PROCESS_AB_PROCESSED;
}

enum SampleFileOp : uint8_t {
    SAMPLE_FILE_GET,
    SAMPLE_FILE_SAVE,
    SAMPLE_FILE_COPY,
    SAMPLE_FILE_RENDER_TRIM,
    SAMPLE_FILE_RENDER_GAIN,
    SAMPLE_FILE_RENDER_TRIM_GAIN,
    SAMPLE_FILE_RENDER_NORMALIZE,
    SAMPLE_FILE_RENDER_TRIM_NORMALIZE,
    SAMPLE_FILE_CANCEL,
    SAMPLE_FILE_RENDER_LOOP
};
constexpr uint8_t SAMPLE_FILE_FLAG_PRINT_FADES = 1u << 0;
constexpr uint8_t SAMPLE_FILE_FLAG_REVERSE = 1u << 1;
enum SampleFileError : uint8_t {
    SAMPLE_FILE_OK,
    SAMPLE_FILE_BUSY,
    SAMPLE_FILE_BAD_SAMPLE,
    SAMPLE_FILE_BAD_NAME,
    SAMPLE_FILE_EXISTS,
    SAMPLE_FILE_NO_SPACE,
    SAMPLE_FILE_IO,
    SAMPLE_FILE_CHANGED,
    SAMPLE_FILE_CANCELLED
};
struct SampleFileOpMessage {
    uint32_t request_id = 0;
    uint16_t sample_id = 0;
    uint8_t op = SAMPLE_FILE_GET;
    uint8_t reserved = 0;        // SAMPLE_FILE_FLAG_* for COPY/RENDER operations
    char name[FILE_NAME_MAX]{};  // COPY/RENDER: new basename beside source, no extension
    SampleFileOpMessage() = default;
    SampleFileOpMessage(uint32_t request, uint16_t sample, uint8_t operation, const char* basename)
        : request_id(request), sample_id(sample), op(operation) {
        if (basename)
            std::strncpy(name, basename, sizeof(name) - 1);
    }
} __attribute__((packed));
struct SampleFileStatusMessage {
    uint32_t request_id = 0, active_request_id = 0, completed_request_id = 0;
    uint16_t sample_id = 0;
    uint8_t busy = 0, completed_op = SAMPLE_FILE_GET, error = SAMPLE_FILE_OK, progress = 0;
    char path[BROWSE_PATH_MAX]{};  // completed destination; never a runtime binding
    SampleFileStatusMessage() = default;
    SampleFileStatusMessage(uint32_t request,
                            uint32_t active,
                            uint32_t completed,
                            uint16_t sample,
                            uint8_t in_progress,
                            uint8_t operation,
                            uint8_t failure,
                            uint8_t percent,
                            const char* destination)
        : request_id(request),
          active_request_id(active),
          completed_request_id(completed),
          sample_id(sample),
          busy(in_progress),
          completed_op(operation),
          error(failure),
          progress(percent) {
        if (destination)
            std::strncpy(path, destination, sizeof(path) - 1);
    }
} __attribute__((packed));
inline bool IsValidSampleFileOp(const SampleFileOpMessage& m) {
    return m.request_id && m.op <= SAMPLE_FILE_RENDER_LOOP &&
           !(m.reserved & ~(SAMPLE_FILE_FLAG_PRINT_FADES | SAMPLE_FILE_FLAG_REVERSE)) &&
           (!m.reserved || (m.op >= SAMPLE_FILE_COPY && m.op < SAMPLE_FILE_CANCEL)) &&
           (m.op == SAMPLE_FILE_GET || m.sample_id) && std::memchr(m.name, 0, sizeof(m.name));
}
inline bool IsValidSampleFileStatus(const SampleFileStatusMessage& m) {
    return m.request_id && m.busy <= 1 && bool(m.busy) == bool(m.active_request_id) &&
           m.completed_op <= SAMPLE_FILE_RENDER_LOOP && m.error <= SAMPLE_FILE_CANCELLED &&
           m.progress <= 100 && std::memchr(m.path, 0, sizeof(m.path));
}

// One window of the Sample Pool, in registry order. `first` counts resident
// records (not registry slots); `count` is capped at MAX_SAMPLE_META_PAGE so
// the reply fits one UART frame.
static const size_t MAX_SAMPLE_META_PAGE = 20;

struct SampleMetaPageReqMessage {
    uint16_t first;
    uint8_t count;
    uint8_t reserved;

    SampleMetaPageReqMessage() : first(0), count(0), reserved(0) {}
    SampleMetaPageReqMessage(uint16_t first_, uint8_t count_)
        : first(first_), count(count_), reserved(0) {}
} __attribute__((packed));

// Followed in the same payload by `n` packed SampleMetadata records.
struct SampleMetaPageHeader {
    uint16_t total;  // resident records in the Pool right now
    uint16_t first;  // index of the first record that follows
    uint8_t n;       // records that follow (0 when `first` is past the end)
    uint8_t reserved[3];

    SampleMetaPageHeader() : total(0), first(0), n(0), reserved{0, 0, 0} {}
    uint64_t backend_session = 0;  // nonzero boot nonce; never persisted
} __attribute__((packed));

// Request a metadata resend. sample_id 0 means "every loaded sample", which
// is how the frontend repopulates after its own restart without the backend
// having to track who has seen what.
struct SampleMetaReqMessage {
    uint16_t sample_id;
    uint8_t reserved[2];

    SampleMetaReqMessage() : sample_id(0), reserved{0, 0} {}
    explicit SampleMetaReqMessage(uint16_t sample_id_) : sample_id(sample_id_), reserved{0, 0} {}
} __attribute__((packed));

// Non-destructive playback edit (frontend -> backend).
//
// All positions are FRAMES, absolute within the file, at the file's own rate.
// The backend clamps and is the authority: it applies start <= loop_start <
// loop_end <= end, and its reply is a full SampleMetadata (MSG_SAMPLE_META)
// carrying what it actually applied - the frontend must not assume its
// values were taken verbatim.
//
// Sentinels rather than a separate "valid" flag: end_frame 0 means "to the
// end of the file" and loop_end 0 means "to end_frame". A frontend that does
// not know the file length can still send a meaningful region.
//
// sample_id is the Pool id from SampleMetadata, 16 bits wide. It was a
// one-byte `slot` until protocol 3, which truncated every Pool id (they
// start at 1024) to 0 - and 0 meant "the newest sample", so every edit from
// the Edit page landed on whichever sample had loaded last. There is no
// "newest" sentinel any more: an id the backend cannot find is dropped.
struct SampleEditMessage {
    uint16_t sample_id;
    uint8_t loop_enabled;
    uint8_t loop_crossfade_ms;
    int16_t gain_db_x10;  // -240..+120 (-24.0 .. +12.0 dB)
    uint32_t start_frame;
    uint32_t end_frame;  // 0 = end of file
    uint32_t loop_start;
    uint32_t loop_end;  // 0 = end_frame
    // Region fades, milliseconds. 0 means no fade, which is a real choice -
    // there is no sentinel for "leave as is", because a command that silently
    // preserves half its fields is how a UI and a backend drift apart.
    uint16_t fade_in_ms;
    uint16_t fade_out_ms;
    uint8_t channel_mode;  // SampleChannelMode; complete edit snapshot

    SampleEditMessage()
        : sample_id(0),
          loop_enabled(0),
          loop_crossfade_ms(0),
          gain_db_x10(0),
          start_frame(0),
          end_frame(0),
          loop_start(0),
          loop_end(0),
          fade_in_ms(kDefaultDeclickMs),
          fade_out_ms(kDefaultDeclickMs),
          channel_mode(SAMPLE_CH_AS_RECORDED) {}
    SampleEditMessage(uint16_t sample_id_,
                      uint8_t loop_enabled_,
                      int16_t gain_db_x10_,
                      uint32_t start_frame_,
                      uint32_t end_frame_,
                      uint32_t loop_start_,
                      uint32_t loop_end_,
                      uint16_t fade_in_ms_ = kDefaultDeclickMs,
                      uint16_t fade_out_ms_ = kDefaultDeclickMs)
        : sample_id(sample_id_),
          loop_enabled(loop_enabled_),
          loop_crossfade_ms(0),
          gain_db_x10(gain_db_x10_),
          start_frame(start_frame_),
          end_frame(end_frame_),
          loop_start(loop_start_),
          loop_end(loop_end_),
          fade_in_ms(fade_in_ms_),
          fade_out_ms(fade_out_ms_),
          channel_mode(SAMPLE_CH_AS_RECORDED) {}
    uint64_t backend_session = 0;  // nonzero boot nonce; never persisted
} __attribute__((packed));

// Optimistic concurrency: compare the complete expected edit and content
// generation before moving a marker. Never replay a mutation on timeout.
enum SampleSeamAction : uint8_t { SAMPLE_SEAM_CHECK, SAMPLE_SEAM_SNAP };
enum SampleMarker : uint8_t {
    SAMPLE_MARK_START,
    SAMPLE_MARK_END,
    SAMPLE_MARK_LOOP_START,
    SAMPLE_MARK_LOOP_END
};
enum SampleSeamError : uint8_t {
    SAMPLE_SEAM_OK,
    SAMPLE_SEAM_MISSING,
    SAMPLE_SEAM_STALE,
    SAMPLE_SEAM_NO_CROSSING,
    SAMPLE_SEAM_BUSY
};
struct SampleSeamRequest {
    uint32_t request_id = 0;
    uint16_t generation = 0;
    uint16_t radius = 512;  // source frames, bounded to 2048 either side
    uint8_t action = SAMPLE_SEAM_CHECK;
    uint8_t marker = SAMPLE_MARK_LOOP_END;
    SampleEditMessage expected;
} __attribute__((packed));
struct SampleSeamStatus {
    uint32_t request_id = 0;
    uint16_t sample_id = 0, generation = 0;
    uint8_t error = SAMPLE_SEAM_OK, moved = 0;
    uint32_t frame = 0;
    // Signed PCM16 jump (head minus tail), separate native channels. Raw
    // markers and effective crossfade seam are both reported; not a click verdict.
    int32_t raw_left = 0, raw_right = 0, left = 0, right = 0;
    uint64_t backend_session = 0;  // nonzero boot nonce; never persisted
} __attribute__((packed));
inline bool IsValidSampleSeamRequest(const SampleSeamRequest& r) {
    return r.request_id && r.expected.sample_id && r.radius <= 2048 &&
           r.action <= SAMPLE_SEAM_SNAP && r.marker <= SAMPLE_MARK_LOOP_END &&
           r.expected.loop_enabled <= 1 && r.expected.loop_crossfade_ms <= kMaxLoopCrossfadeMs &&
           r.expected.channel_mode <= SAMPLE_CH_MONO_SUM;
}
inline bool IsValidSampleSeamStatus(const SampleSeamStatus& s) {
    return s.request_id && s.sample_id && s.error <= SAMPLE_SEAM_BUSY && s.moved <= 1 &&
           s.raw_left >= -65535 && s.raw_left <= 65535 && s.raw_right >= -65535 &&
           s.raw_right <= 65535 && s.left >= -65535 && s.left <= 65535 && s.right >= -65535 &&
           s.right <= 65535;
}
static_assert(sizeof(SampleEditMessage) == 35 && sizeof(SampleSeamRequest) == 45 &&
                  sizeof(SampleSeamStatus) == 38,
              "sample seam wire contract");

// ---------------------------------------------------------------------------
// Waveform envelope (roadmap 1.5.5 item 2)
//
// The preview this replaced (MSG_PREVIEW_REQ / MSG_WAVE_CHUNK, retired in
// protocol 3) sent every n-th sample. That aliases: on bright material a
// one-sample-per-column decimation draws a trace that does not resemble the
// audio, and transients vanish entirely because the single sample kept is
// almost never the peak.
//
// An envelope sends the MIN and MAX of every sample falling in a display
// column instead. The payload is a function of the display width, not of the
// file length: 1256 columns x 2 channels x 2 int8 is ~5 KB for a whole file
// at full panel width, whatever its duration.
//
// Per channel, not summed (roadmap 1.5.7 item 2): an out-of-phase stereo
// sample sums to near silence and would draw as a flat line for audio that is
// perfectly fine, and a loop seam has to be judged on both channels. The
// frontend decides what to draw; the wire carries what was measured.
// ---------------------------------------------------------------------------

// Widest run a single request may ask for; bounds frontend run staging.
// Cache-tier resolution can require more columns than display pixels and
// therefore multiple requests for one view.
static const uint16_t MAX_ENVELOPE_COLUMNS = 1280;

// Internal display column, on the signed 16-bit amplitude scale. The UI
// cache and renderer use this; the wire uses EnvelopeColumn8 below.
struct EnvelopeColumn {
    int16_t min_sample;
    int16_t max_sample;

    EnvelopeColumn() : min_sample(0), max_sample(0) {}
    EnvelopeColumn(int16_t min_, int16_t max_) : min_sample(min_), max_sample(max_) {}
} __attribute__((packed));

// Compact wire column. Zero and both full-scale endpoints are exact.
// Negative codes map to code * 256; nonnegative codes to code * 32767 / 127.
// This gives 256 levels with a maximum step of 259 source units. Quantization
// rounds the minimum down and maximum up, so peaks are never rounded inward.
// Convert only after scanning a column, never per PCM value in the audio path.
struct EnvelopeColumn8 {
    int8_t min_sample = 0;
    int8_t max_sample = 0;

    static constexpr int16_t DecodeSample(int8_t code) {
        return static_cast<int16_t>(code < 0 ? static_cast<int32_t>(code) * 256
                                             : static_cast<int32_t>(code) * 32767 / 127);
    }
    static constexpr EnvelopeColumn8 FromExtrema(int16_t lo, int16_t hi) {
        // +126 inverts the floored positive decode grid without widening a
        // value that is already representable (ceil(127 * (lo + 1) / 32767) - 1).
        const int32_t minimum = lo < 0 ? (static_cast<int32_t>(lo) - 255) / 256
                                       : (static_cast<int32_t>(lo) * 127 + 126) / 32767;
        const int32_t maximum = hi < 0 ? static_cast<int32_t>(hi) / 256
                                       : (static_cast<int32_t>(hi) * 127 + 32766) / 32767;
        return {static_cast<int8_t>(minimum), static_cast<int8_t>(maximum)};
    }
    EnvelopeColumn Expand() const { return {DecodeSample(min_sample), DecodeSample(max_sample)}; }
} __attribute__((packed));
static_assert(sizeof(EnvelopeColumn8) == 2, "Preview extrema must occupy two wire bytes");

static constexpr uint8_t ENVELOPE_ENCODING_S8 = 1;
// Per-packet values, not columns: 128 mono columns or 64 stereo columns.
// The 256 data bytes keep one non-preemptible UART frame to 1.43 ms at 2 Mbaud.
static constexpr size_t MAX_ENVELOPE_CHUNK_VALUES = 128;

// Envelope request (frontend -> backend).
//
// sample_id 0 means "the most recently loaded sample", matching how
// MSG_SAMPLE_EDIT_SET addresses a sample the edit page did not load itself.
// end_frame 0 means "to the end", the same sentinel SampleMetadata uses.
// Cache-tier requests may round end_frame up past EOF by less than one bin:
// preserve that grid and clip only the final bin, reporting actual EOF in
// the response. Other out-of-range windows are clamped before subdivision.
struct EnvelopeReqMessage {
    uint16_t sample_id;
    uint16_t columns;      // 1..MAX_ENVELOPE_COLUMNS; the backend clamps
    uint32_t start_frame;  // window start, absolute, at the file's own rate
    uint32_t end_frame;    // exclusive; 0 = the sample's total_frames

    EnvelopeReqMessage() : sample_id(0), columns(0), start_frame(0), end_frame(0) {}
    EnvelopeReqMessage(uint16_t sample_id_,
                       uint16_t columns_,
                       uint32_t start_frame_,
                       uint32_t end_frame_)
        : sample_id(sample_id_),
          columns(columns_),
          start_frame(start_frame_),
          end_frame(end_frame_) {}
    uint64_t backend_session = 0;  // nonzero boot nonce; never persisted
} __attribute__((packed));

// Envelope chunk (backend -> frontend). Header, then
// `columns * channels` EnvelopeColumn8 values, channel-interleaved per column
// (col0 ch0, col0 ch1, col1 ch0, ...).
//
// Every chunk repeats the whole window and the generation, so a chunk is
// self-describing: a frontend that missed the first chunk of a run, or that
// has since moved the view, can tell without keeping request state. That is
// also what makes the cache safe to key (roadmap 1.5.5 item 4) - a chunk
// built from generation N can never be filed under generation N+1.
struct EnvelopeChunkMessage {
    uint16_t sample_id;
    uint16_t generation;     // SampleMetadata::generation this was measured from
    uint32_t start_frame;    // window this envelope run covers
    uint32_t end_frame;      // exclusive
    uint16_t total_columns;  // columns in the whole run
    uint16_t first_column;   // index of this chunk's first column within the run
    uint16_t columns;        // columns in THIS chunk
    uint8_t channels;        // EnvelopeColumn8 values per column: 1 or 2
    uint8_t encoding;        // ENVELOPE_ENCODING_S8; protocol 3 used reserved=0

    EnvelopeChunkMessage()
        : sample_id(0),
          generation(0),
          start_frame(0),
          end_frame(0),
          total_columns(0),
          first_column(0),
          columns(0),
          channels(1),
          encoding(ENVELOPE_ENCODING_S8) {}
    uint64_t backend_session = 0;  // nonzero boot nonce; never persisted
} __attribute__((packed));

inline bool IsValidEnvelopeChunk(const EnvelopeChunkMessage& msg) {
    return msg.encoding == ENVELOPE_ENCODING_S8 && msg.channels >= 1 && msg.channels <= 2 &&
           msg.columns > 0 && msg.total_columns > 0 && msg.total_columns <= MAX_ENVELOPE_COLUMNS &&
           static_cast<uint32_t>(msg.first_column) + msg.columns <= msg.total_columns &&
           static_cast<size_t>(msg.columns) * msg.channels <= MAX_ENVELOPE_CHUNK_VALUES;
}

// Diagnostics subscription (frontend -> backend).
struct DiagSubscribeMessage {
    uint8_t enable;       // 1 = push while subscribed, 0 = stop
    uint8_t interval_hz;  // pushes per second, clamped 1..10 by the backend
    uint8_t reserved[2];

    DiagSubscribeMessage() : enable(0), interval_hz(2), reserved{0, 0} {}
    DiagSubscribeMessage(uint8_t enable_, uint8_t interval_hz_)
        : enable(enable_), interval_hz(interval_hz_), reserved{0, 0} {}
} __attribute__((packed));

// Diagnostics telemetry (backend -> frontend, unsolicited while subscribed).
//
// Counters are DELTAS over interval_ms and reset on read, matching the
// convention the Daisy's SD PERF / UART PERF telemetry already uses. A
// since-boot total hides a fault that started thirty seconds ago - during the
// August 2026 audition debugging a frozen read count was misread as "idle"
// when in fact every read was failing. Absolute values are used only for
// levels and states, where a delta would be meaningless.
struct DiagPushMessage {
    // --- audio ---
    uint16_t callback_hz_x10;   // 10000 = 1000.0 Hz; separates "engine
                                // stopped" from "ring starved", which is
                                // otherwise undetectable: if the callback
                                // stops, the ring stays full and no
                                // underrun is ever logged
    uint16_t ring_low_water;    // frames, of RB_CAP_FRAMES
    uint16_t underruns;         // episodes this interval
    uint16_t prebuffer_filled;  // frames, of PREBUFFER_FRAMES
    uint16_t engine_cpu_x10;    // average over the interval
    uint16_t engine_cpu_max_x10;
    uint32_t wav_sample_rate;
    uint8_t wav_channels;
    uint8_t wav_bits;
    uint8_t playing;
    uint8_t resampling;  // ratio != 1.0
    uint32_t ring_pushes;
    uint32_t ring_discards;  // skip-without-consume; invisible in every other
                             // figure, and how two playback stalls began

    // --- storage ---
    uint8_t sd_mounted;
    uint8_t sd_speed_index;  // 0..4; the speed names live on the frontend
    uint16_t sd_reads;
    uint32_t sd_bytes;
    uint16_t sd_lat_avg_us;
    uint16_t sd_lat_max_us;  // latency creeping before errors appear is the
                             // marginal-timing tell
    uint16_t sd_errors;
    uint16_t sd_recoveries;
    uint8_t sd_last_fatfs;  // FRESULT
    uint8_t reserved0;
    uint32_t sd_hal_err;  // HAL_SD_GetError(); carried alongside the FRESULT
                          // because FR_DISK_ERR alone says only "the read
                          // failed", where SDMMC_ERROR_DATA_CRC_FAIL with the
                          // card in TRANSFER state says "card healthy,
                          // wiring marginal" - a different action entirely
    uint32_t sample_ram_free;
    uint32_t sample_ram_largest;
    uint16_t sample_failed_allocs;
    uint16_t sample_count;

    // --- link (the backend's own view; the frontend keeps its own) ---
    uint32_t link_total_us;  // time spent in UartLinkProcess this interval
    uint16_t link_max_us;
    uint16_t link_rx_frames;
    uint16_t link_tx_frames;
    uint16_t link_errors;
    uint16_t link_seq_drops;
    uint16_t link_queue_overflows;

    // --- midi / transport ---
    uint16_t midi_notes;
    uint16_t midi_ccs;
    uint16_t midi_clock_ticks;
    uint16_t measured_bpm_x100;
    uint8_t sync_state;  // 0=internal 1=acquiring 2=locked 3=freewheel
    uint8_t transport_playing;
    uint8_t pattern;
    uint8_t step;

    uint32_t interval_ms;  // the window these deltas cover

    // --- backend runtime -------------------------------------------------
    //
    // The backend's SYSTEM heap (newlib, in D1 AXI SRAM), not the SDRAM
    // sample pools - those are already reported by sample_ram_free /
    // sample_ram_largest and by SampleMemStatusMessage. The two are separate
    // allocators with separate failure modes, so one number cannot stand for
    // both.
    //
    // Absolute levels, not deltas: a heap figure only means anything against
    // its total.
    //
    // Appended after interval_ms rather than filed next to the memory fields
    // on purpose. The two MCUs are flashed independently, and a packet's
    // payload region is zero-padded up to its size class, so a backend still
    // running the 94-byte layout parses here with both fields reading zero
    // instead of shifting every field after the insertion point. That is why
    // PROTOCOL_VERSION does not move for this change.
    //
    // heap_total == 0 therefore means "this backend does not report it",
    // which is the same thing the frontend must render as unknown - a live
    // backend can never have a zero-byte heap region.
    uint32_t heap_total;  // bytes in the linker-reserved heap region
    uint32_t heap_free;   // headroom: bytes between the allocator's break and
                          // the top of that region. A block taken and later
                          // freed still counts as used, because the break
                          // never retreats - so this under-reports free
                          // rather than over-reporting it, which is the
                          // direction a headroom figure should err in.

    // Uptime is deliberately NOT here. HeartbeatMessage::uptime_ms already
    // carries it, unconditionally and without a diagnostics subscription, and
    // the frontend already stores it. A second copy on a second cadence would
    // be two places to read one number and two places for them to disagree.

    // Zeroing default constructor only. The named-argument constructor the
    // other wire structs carry exists to force call sites to be re-checked
    // when a field moves; with ~40 fields filled one at a time by a collector
    // that would be unreadable and would not achieve that. Fields are assigned
    // by name instead, which fails loudly on a rename and ignores reordering.
    DiagPushMessage() { detail::ZeroWire(this, sizeof(*this)); }
} __attribute__((packed));

// Error message (short)
struct ErrorMessage {
    uint16_t code;
    char msg[48] = {};

    ErrorMessage() : code(0) { msg[0] = '\0'; }
    ErrorMessage(uint16_t code_, const char* msg_) : code(code_) {
        detail::CopyWireString(msg, sizeof(msg), msg_);
    }
} __attribute__((packed));

// Acknowledgment message
struct AckMessage {
    uint16_t serial_id;  // Serial ID of the message being acknowledged

    AckMessage() : serial_id(0) {}
    explicit AckMessage(uint16_t serial_id_) : serial_id(serial_id_) {}
} __attribute__((packed));

// Sync message (simple keepalive)
struct SyncMessage {
    uint32_t timestamp_ms;  // Timestamp for sync
    uint8_t reserved[4];    // Reserved for future use

    SyncMessage() : timestamp_ms(0), reserved{0, 0, 0, 0} {}
    explicit SyncMessage(uint32_t timestamp_ms_)
        : timestamp_ms(timestamp_ms_), reserved{0, 0, 0, 0} {}
} __attribute__((packed));

// Heartbeat (bidirectional) - extended with CPU usage
struct HeartbeatMessage {
    uint32_t uptime_ms;
    uint32_t rx_total;
    uint32_t loop_counter;
    uint16_t cpu_avg_percent;  // Average CPU usage as percentage * 10 (e.g., 25.6% = 256)
    uint16_t cpu_min_percent;  // Minimum CPU usage as percentage * 10
    uint16_t cpu_max_percent;  // Maximum CPU usage as percentage * 10

    HeartbeatMessage()
        : uptime_ms(0),
          rx_total(0),
          loop_counter(0),
          cpu_avg_percent(0),
          cpu_min_percent(0),
          cpu_max_percent(0) {}
    HeartbeatMessage(uint32_t uptime_ms_,
                     uint32_t rx_total_,
                     uint32_t loop_counter_,
                     uint16_t cpu_avg_percent_ = 0,
                     uint16_t cpu_min_percent_ = 0,
                     uint16_t cpu_max_percent_ = 0)
        : uptime_ms(uptime_ms_),
          rx_total(rx_total_),
          loop_counter(loop_counter_),
          cpu_avg_percent(cpu_avg_percent_),
          cpu_min_percent(cpu_min_percent_),
          cpu_max_percent(cpu_max_percent_) {}
    uint64_t backend_session = 0;  // nonzero boot nonce; never persisted
    // Sample memory (SDRAM pool), always on so the frontend can warn when it
    // runs low without subscribing to diagnostics. retired: PCM that sample
    // edits replaced, freed once nothing plays (audio_engine.cpp collector).
    uint32_t sample_total_bytes = 0;
    uint32_t sample_free_bytes = 0;
    uint32_t sample_largest_free_bytes = 0;
    uint32_t sample_retired_bytes = 0;
} __attribute__((packed));

// Index-based file selection messages
struct SamplePlayIndexMessage {
    uint32_t index;  // File index in current directory
    // Silence inserted between loop passes, in milliseconds.
    //
    // A property of THIS audition, not of the sample - which is why it rides
    // on the play request rather than on SampleMetadata. The browser asks for
    // a gap so a short file does not sound like a drone and you can hear
    // where it ends; the editor asks for none, because the whole point there
    // is hearing the seam exactly as it will play.
    uint16_t loop_gap_ms;
    uint8_t reserved[2];

    SamplePlayIndexMessage() : index(0), loop_gap_ms(0), reserved{0, 0} {}
    explicit SamplePlayIndexMessage(uint32_t index_, uint16_t loop_gap_ms_ = 0)
        : index(index_), loop_gap_ms(loop_gap_ms_), reserved{0, 0} {}
} __attribute__((packed));

struct SampleGetPathMessage {
    uint32_t index;  // File index in current directory

    SampleGetPathMessage() : index(0) {}
    explicit SampleGetPathMessage(uint32_t index_) : index(index_) {}
} __attribute__((packed));

struct SamplePathResponseMessage {
    uint32_t index;       // File index that was requested
    char path[200] = {};  // Full file path (null-terminated)

    SamplePathResponseMessage() : index(0) { path[0] = '\0'; }
    SamplePathResponseMessage(uint32_t index_, const char* path_) : index(index_) {
        detail::CopyWireString(path, sizeof(path), path_);
    }
} __attribute__((packed));

// Sample memory status entry (Daisy -> ESP32)
struct SampleMemEntryMessage {
    uint16_t sample_id;        // Logical sample identifier
    uint32_t allocated_bytes;  // Bytes reserved in sample RAM
    uint32_t loaded_bytes;     // Bytes written so far
    uint8_t cls;               // Allocation class (0-5 small, 0xFF large)
    uint16_t page;             // Page index (class-relative or extent start)
    uint16_t slot;             // Slot index (small) or page_count (large)
    uint16_t sample_rate;      // Hz
    uint8_t channels;          // 1 or 2
    uint8_t bit_depth;         // e.g., 16

    SampleMemEntryMessage()
        : sample_id(0),
          allocated_bytes(0),
          loaded_bytes(0),
          cls(0),
          page(0),
          slot(0),
          sample_rate(0),
          channels(0),
          bit_depth(0) {}
    SampleMemEntryMessage(uint16_t sample_id_,
                          uint32_t allocated_bytes_,
                          uint32_t loaded_bytes_,
                          uint8_t cls_,
                          uint16_t page_,
                          uint16_t slot_,
                          uint16_t sample_rate_,
                          uint8_t channels_,
                          uint8_t bit_depth_)
        : sample_id(sample_id_),
          allocated_bytes(allocated_bytes_),
          loaded_bytes(loaded_bytes_),
          cls(cls_),
          page(page_),
          slot(slot_),
          sample_rate(sample_rate_),
          channels(channels_),
          bit_depth(bit_depth_) {}
} __attribute__((packed));

// Sample memory status payload (Daisy -> ESP32)
struct SampleMemStatusMessage {
    uint8_t category;      // STATUS_CATEGORY_SAMPLE_MEM
    uint8_t sample_count;  // Number of valid entries
    uint8_t reserved[2];
    uint32_t small_total_bytes;
    uint32_t small_free_bytes;
    uint32_t large_total_bytes;
    uint32_t large_free_bytes;
    uint32_t largest_free_bytes;
    uint32_t in_use_bytes;
    uint32_t failed_allocs;
    SampleMemEntryMessage entries[WAVEX_SAMPLE_STATUS_MAX_ENTRIES];

    // Default-constructs with sample_count=0; fill `entries[0..sample_count)`
    // and call SetSampleCount() before sending.
    SampleMemStatusMessage()
        : category(STATUS_CATEGORY_SAMPLE_MEM),
          sample_count(0),
          reserved{0, 0},
          small_total_bytes(0),
          small_free_bytes(0),
          large_total_bytes(0),
          large_free_bytes(0),
          largest_free_bytes(0),
          in_use_bytes(0),
          failed_allocs(0) {}
    SampleMemStatusMessage(uint32_t small_total_bytes_,
                           uint32_t small_free_bytes_,
                           uint32_t large_total_bytes_,
                           uint32_t large_free_bytes_,
                           uint32_t largest_free_bytes_,
                           uint32_t in_use_bytes_,
                           uint32_t failed_allocs_)
        : category(STATUS_CATEGORY_SAMPLE_MEM),
          sample_count(0),
          reserved{0, 0},
          small_total_bytes(small_total_bytes_),
          small_free_bytes(small_free_bytes_),
          large_total_bytes(large_total_bytes_),
          large_free_bytes(large_free_bytes_),
          largest_free_bytes(largest_free_bytes_),
          in_use_bytes(in_use_bytes_),
          failed_allocs(failed_allocs_) {}

    // Bounds-checked append; returns false (no-op) if entries[] is already full.
    bool AddEntry(const SampleMemEntryMessage& entry) {
        if (sample_count >= WAVEX_SAMPLE_STATUS_MAX_ENTRIES)
            return false;
        entries[sample_count++] = entry;
        return true;
    }
} __attribute__((packed));

// CV calibration for one analog group (Stage A/B - mirrors CvCal in
// firmware/daisy/src/cv/cv_cal.hpp; see analog-voice-board.md §3).
// Used by MSG_CV_CAL_SET (E->D) and MSG_CV_CAL_RESP (D->E).
// MSG_CV_CAL_RESP's `persist` byte: what the reply reports besides the
// group's current table. The Daisy answers a persisting SET at once with
// kCvCalRespValues, then again with the save's outcome once storage is idle.
constexpr uint8_t kCvCalRespValues = 0;
constexpr uint8_t kCvCalRespSaved = 1;
constexpr uint8_t kCvCalRespSaveFailed = 2;

struct CvCalMessage {
    uint8_t group;        // 0..WAVEX_ANALOG_CV_GROUPS_MAX-1
    uint8_t persist;      // SET: 1 = also write the table to SD; RESP: kCvCalResp*
    uint8_t reserved[2];  // alignment/future
    float vcf_cut_gain;
    float vcf_cut_off;
    float vcf_q_gain;
    float vcf_q_off;
    float vca_gain;
    float vca_off;
    float cutoff_k;  // exponential cutoff-shaping curvature

    CvCalMessage()
        : group(0),
          persist(0),
          reserved{0, 0},
          vcf_cut_gain(1.0f),
          vcf_cut_off(0.0f),
          vcf_q_gain(1.0f),
          vcf_q_off(0.0f),
          vca_gain(1.0f),
          vca_off(0.0f),
          cutoff_k(3.0f) {}
    CvCalMessage(uint8_t group_,
                 uint8_t persist_,
                 float vcf_cut_gain_,
                 float vcf_cut_off_,
                 float vcf_q_gain_,
                 float vcf_q_off_,
                 float vca_gain_,
                 float vca_off_,
                 float cutoff_k_)
        : group(group_),
          persist(persist_),
          reserved{0, 0},
          vcf_cut_gain(vcf_cut_gain_),
          vcf_cut_off(vcf_cut_off_),
          vcf_q_gain(vcf_q_gain_),
          vcf_q_off(vcf_q_off_),
          vca_gain(vca_gain_),
          vca_off(vca_off_),
          cutoff_k(cutoff_k_) {}
} __attribute__((packed));

// Request one group's calibration (MSG_CV_CAL_GET, E->D).
struct CvCalGetMessage {
    uint8_t group;
    uint8_t reserved[3];

    CvCalGetMessage() : group(0), reserved{0, 0, 0} {}
    explicit CvCalGetMessage(uint8_t group_) : group(group_), reserved{0, 0, 0} {}
} __attribute__((packed));

// Calibration-procedure CV override (MSG_CV_TEST, E->D): while enabled the
// control tick stages these fixed values instead of the paraphonic law, so
// the user can measure corner frequencies / verify VCA silence with a
// steady CV. Disable returns control to the envelope.
struct CvTestMessage {
    uint8_t group;
    uint8_t enable;  // 1 = override active, 0 = back to the paraphonic law
    uint8_t reserved[2];
    float cutoff;     // 0..1 pre-calibration control values
    float resonance;  // 0..1
    float vca;        // 0..1

    CvTestMessage()
        : group(0), enable(0), reserved{0, 0}, cutoff(0.0f), resonance(0.0f), vca(0.0f) {}
    CvTestMessage(uint8_t group_, uint8_t enable_, float cutoff_, float resonance_, float vca_)
        : group(group_),
          enable(enable_),
          reserved{0, 0},
          cutoff(cutoff_),
          resonance(resonance_),
          vca(vca_) {}
} __attribute__((packed));

// ---- Sequencer / transport / MIDI clock (Phase 2) ----
// See docs/features/sequencer.md §4, midi-sync-tempo-follower.md §3,
// melodic-sequencing.md §4. The engine-internal Pattern model lives on the
// Daisy (firmware/daisy/src/sequencer/pattern.hpp) and is NOT sent verbatim;
// these are the small idempotent edit/feedback ops that drive it.

enum SeqTransportCmd : uint8_t {
    SEQ_TRANSPORT_CONFIGURE = 3,  // update settings without changing play position
    SEQ_TRANSPORT_STOP = 0,
    SEQ_TRANSPORT_PLAY = 1,      // start from the top (resets playhead)
    SEQ_TRANSPORT_CONTINUE = 2,  // resume from song_position (SPP-style)
};
enum SeqClockSource : uint8_t {
    SEQ_CLOCK_INTERNAL = 0,
    SEQ_CLOCK_MIDI = 1,
};
enum SeqInputMode : uint8_t {
    SEQ_INPUT_PLAY = 0,
    SEQ_INPUT_STEP_RECORD = 1,
    SEQ_INPUT_LIVE_RECORD = 2,
    SEQ_INPUT_LIVE_ERASE = 3,
};

// MSG_SEQ_TRANSPORT (E->D): transport + global sequencer mode. tempo_bpm_x100
// is BPM*100 (12000 = 120.00 BPM); song_position is in MIDI beats (16th notes)
// and is only consulted for SEQ_TRANSPORT_CONTINUE.
// STOP preserves backend session settings; its other fields are ignored.
struct SeqTransportMessage {
    uint8_t command;       // SeqTransportCmd
    uint8_t clock_source;  // SeqClockSource
    uint8_t input_mode;    // SeqInputMode
    uint8_t quantize;      // 0=off, 1=step, 2=half-step (live-record capture)
    uint16_t tempo_bpm_x100;
    uint16_t song_position;

    SeqTransportMessage()
        : command(0),
          clock_source(0),
          input_mode(0),
          quantize(0),
          tempo_bpm_x100(12000),
          song_position(0) {}
    SeqTransportMessage(uint8_t command_,
                        uint8_t clock_source_,
                        uint8_t input_mode_,
                        uint8_t quantize_,
                        uint16_t tempo_bpm_x100_,
                        uint16_t song_position_)
        : command(command_),
          clock_source(clock_source_),
          input_mode(input_mode_),
          quantize(quantize_),
          tempo_bpm_x100(tempo_bpm_x100_),
          song_position(song_position_) {}
} __attribute__((packed));

// MSG_SEQ_PATTERN_OP (E->D): one small idempotent pattern edit. The op field
// selects which of track/step/arg_* are meaningful:
//   op                     | track | step | arg_u8            | arg_u16          | arg_s16
//   SEQ_OP_SET_STEP        |  yes  | yes  | on(0/1)           | velocity(0..127) | -
//   SEQ_OP_TOGGLE_STEP     |  yes  | yes  | -                 | -                | -
//   SEQ_OP_SET_STEP_PROB   |  yes  | yes  | probability(0..100)| -               | -
//   SEQ_OP_SET_STEP_MICRO  |  yes  | yes  | retrig_count      | retrig_rate_ticks| micro_offset
//   SEQ_OP_TRACK_MUTE      |  yes  |  -   | enabled(0/1)      | -                | -
//   SEQ_OP_PATTERN_LENGTH  |   -   |  -   | -                 | length(1..64)    | -
//   SEQ_OP_PATTERN_SCALE   |   -   |  -   | scale(StepScale)  | -                | -
//   SEQ_OP_PATTERN_SWING   |   -   |  -   | swing(50..75)     | -                | -
//   SEQ_OP_SET_PARAM_LOCK  |  yes  | yes  | param_id(slot key)| value            | -
//   SEQ_OP_CLEAR_PARAM_LOCKS| yes  | yes  | -                 | -                | -

// Card maintenance is foreground-only. PREPARE issues a one-use token; CONFIRM
// consumes it. GET recovers the result without repeating a destructive command.
enum CardOp : uint8_t { CARD_GET, CARD_PREPARE_FORMAT, CARD_CONFIRM_FORMAT, CARD_CANCEL };
enum CardState : uint8_t { CARD_IDLE, CARD_CONFIRMATION, CARD_FORMATTING, CARD_DONE, CARD_FAILED };
enum CardError : uint8_t {
    CARD_OK,
    CARD_BUSY,
    CARD_NOT_READY,
    CARD_BAD_CONFIRMATION,
    CARD_IO,
    CARD_AUDIO_BUSY
};
struct CardOpMessage {
    uint32_t request_id = 0;
    uint32_t token = 0;
    uint8_t op = CARD_GET;
    uint8_t reserved[3]{};
} __attribute__((packed));
struct CardStateMessage {
    uint32_t request_id = 0;
    uint32_t token = 0;
    uint32_t completed_request_id = 0;
    uint8_t state = CARD_IDLE;
    uint8_t error = CARD_OK;
    uint8_t mounted = 0;
    uint8_t reserved = 0;
} __attribute__((packed));
static_assert(sizeof(CardOpMessage) == 12 && sizeof(CardStateMessage) == 16,
              "card maintenance wire sizes");
inline bool IsValidCardOp(const CardOpMessage& m) {
    return m.request_id && m.op <= CARD_CANCEL && !m.reserved[0] && !m.reserved[1] &&
           !m.reserved[2] && (m.op == CARD_CONFIRM_FORMAT ? m.token != 0 : m.token == 0);
}
inline bool IsValidCardState(const CardStateMessage& m) {
    return m.request_id && m.state <= CARD_FAILED && m.error <= CARD_AUDIO_BUSY && m.mounted <= 1 &&
           !m.reserved;
}

// Clean up card: SCAN counts the save temporaries and partial WAVs interrupted
// saves left on the card and arms a one-use token (the SCAN's request id);
// CONFIRM walks the card again under the same rules and deletes. Errors are
// CardError values. GET reads the retained result and never repeats a walk.
enum CardCleanupOp : uint8_t { CLEANUP_GET, CLEANUP_SCAN, CLEANUP_CONFIRM, CLEANUP_CANCEL };
enum CardCleanupState : uint8_t {
    CLEANUP_IDLE,
    CLEANUP_SCANNING,
    CLEANUP_CONFIRMATION,  // something to delete: counts below, token armed
    CLEANUP_CLEANING,
    CLEANUP_DONE,  // after a SCAN that found nothing, or a finished CONFIRM
    CLEANUP_FAILED
};
struct CardCleanupOpMessage {
    uint32_t request_id = 0;
    uint32_t token = 0;
    uint8_t op = CLEANUP_GET;
    uint8_t reserved[3]{};
} __attribute__((packed));
struct CardCleanupStateMessage {
    uint32_t request_id = 0;
    uint32_t token = 0;
    uint32_t completed_request_id = 0;
    uint8_t state = CLEANUP_IDLE;
    uint8_t error = CARD_OK;
    uint8_t mounted = 0;
    uint8_t reserved = 0;
    uint16_t temporaries = 0;  // what the last walk found
    uint16_t partial_wavs = 0;
    uint32_t bytes = 0;    // their total size, saturating
    uint16_t deleted = 0;  // CONFIRM only
    uint16_t failed = 0;   // entries the walk could not read, open or delete
} __attribute__((packed));
static_assert(sizeof(CardCleanupOpMessage) == 12 && sizeof(CardCleanupStateMessage) == 28,
              "card cleanup wire sizes");
inline bool IsValidCardCleanupOp(const CardCleanupOpMessage& m) {
    return m.request_id && m.op <= CLEANUP_CANCEL && !m.reserved[0] && !m.reserved[1] &&
           !m.reserved[2] && (m.op == CLEANUP_CONFIRM ? m.token != 0 : m.token == 0);
}
inline bool IsValidCardCleanupState(const CardCleanupStateMessage& m) {
    return m.request_id && m.state <= CLEANUP_FAILED && m.error <= CARD_IO && m.mounted <= 1 &&
           !m.reserved;
}

// Project persistence owns the complete session while busy. A GET only reads
// retained state; it never repeats a mutation after a lost completion frame.
enum ProjectOpCode : uint8_t {
    PROJECT_GET = 0,
    PROJECT_SAVE_COPY = 1,
    PROJECT_LOAD = 2,
    PROJECT_NEW = 3,
    PROJECT_SAVE = 4,  // overwrite the current Project (its own name) atomically
    // Empty the Voice Pool and the Preset Pool and unbind every Track (Stage 8a). The
    // name is ignored. Synchronous; samples stay loaded. Needs PROJECT_DISCARD_CHANGES
    // when the sounds are unsaved (otherwise PROJECT_UNSAVED).
    PROJECT_CLEAR_SOUNDS = 5
};
enum ProjectError : uint8_t {
    PROJECT_OK = 0,
    PROJECT_BUSY,
    PROJECT_BAD_NAME,
    PROJECT_NOT_FOUND,
    PROJECT_EXISTS,
    PROJECT_IO,
    PROJECT_BAD_FILE,
    PROJECT_CAPTURE_BUSY,
    PROJECT_NO_SPACE,
    PROJECT_NO_MEMORY,
    PROJECT_DEPENDENCY,
    PROJECT_AUDIO_BUSY,
    PROJECT_UNSAVED,         // Load / New / Clear sounds would lose unsaved work, not confirmed
    PROJECT_SOUNDS_MISSING,  // the Project folder has no sounds Bank
    PROJECT_SOUNDS_REFUSED,  // the sounds Bank is invalid or from an older WaveX version
    PROJECT_PARTIAL          // sounds were replaced but some Voices or sample edits failed
};
constexpr uint8_t PROJECT_DISCARD_CHANGES = 1;  // ProjectOpMessage::flags
constexpr uint8_t PROJECT_DIRTY_SOUNDS = 1;     // ProjectStatusMessage::dirty bits
constexpr uint8_t PROJECT_DIRTY_SEQUENCE = 2;
constexpr size_t PROJECT_NAME_BYTES = 24;
struct ProjectOpMessage {
    uint32_t request_id = 0;
    uint8_t op = PROJECT_GET;
    uint8_t flags = 0;  // PROJECT_DISCARD_CHANGES on Load / New / Clear sounds
    uint8_t reserved[2]{};
    char name[PROJECT_NAME_BYTES]{};
} __attribute__((packed));
struct ProjectStatusMessage {
    uint32_t request_id = 0;
    uint32_t active_request_id = 0;
    uint32_t completed_request_id = 0;
    uint8_t busy = 0;
    uint8_t error = PROJECT_OK;
    uint8_t active_op = PROJECT_GET;
    uint8_t completed_op = PROJECT_GET;
    uint8_t progress = 0;  // 0..100; 100 only after complete save/runtime installation
    uint8_t failed_track = 0xff;
    uint8_t dirty = 0;  // PROJECT_DIRTY_* bits: sounds or sequence differ from the last save / load
    uint8_t reserved = 0;
    char name[PROJECT_NAME_BYTES]{};  // last successful save/load; empty after New
} __attribute__((packed));
static_assert(sizeof(ProjectOpMessage) == 32 && sizeof(ProjectStatusMessage) == 44,
              "Project wire sizes");
inline bool IsValidProjectOp(const ProjectOpMessage& m) {
    return m.request_id && m.op <= PROJECT_CLEAR_SOUNDS && !(m.flags & ~PROJECT_DISCARD_CHANGES) &&
           !m.reserved[0] &&
           !m.reserved[1];  // file-name rules are checked by the transaction owner
}
inline bool IsValidProjectStatus(const ProjectStatusMessage& m) {
    bool terminated = false;
    for (char c: m.name)
        terminated |= c == 0;
    return m.request_id && m.busy <= 1 && m.error <= PROJECT_PARTIAL &&
           m.active_op <= PROJECT_CLEAR_SOUNDS && m.completed_op <= PROJECT_CLEAR_SOUNDS &&
           m.progress <= 100 && (m.failed_track == 0xff || m.failed_track < 16) &&
           !(m.dirty & ~(PROJECT_DIRTY_SOUNDS | PROJECT_DIRTY_SEQUENCE)) && !m.reserved &&
           terminated &&
           (m.busy ? m.active_request_id != 0 && m.active_op != PROJECT_GET
                   : m.active_request_id == 0);
}

// Bank commands operate on one foreground-owned, immutable named file at a
// time. GET reads one stable Preset slot and the retained completion; it never
// replays a mutation after a lost reply. A Bank holds up to 128 numbered Preset
// slots plus the Voices those Presets reference, each stored once (Bank 3.0).
enum BankOpCode : uint8_t {
    BANK_GET = 0,
    BANK_NEW,
    BANK_OPEN,
    BANK_SAVE_COPY,
    BANK_RETIRED_STORE_COPY,  // 4: Track -> Bank slot, retired by Bank 3.0; value reserved
    BANK_RETIRED_CLEAR_COPY,  // 5: retired by Bank 3.0; value reserved
    BANK_RETIRED_RECALL,      // 6: selected-Track recall, retired 2026-10-07; value reserved
    BANK_RETIRED_PRELOAD,     // 7: sample preload, retired 2026-10-07; value reserved
    BANK_PROGRAM_RECALL,      // status only; initiated by MSG_MIDI_PROGRAM
    BANK_RETIRED_COPY_SLOT,   // 9: retired by Bank 3.0; value reserved
    BANK_RETIRED_MOVE_SLOT,   // 10: retired by Bank 3.0; value reserved
    BANK_IMPORT_ADD,          // MSG_BANK_IMPORT only: own Preset slot if free, else first free
    BANK_IMPORT_REPLACE,      // MSG_BANK_IMPORT only: same Preset slots; needs BANK_CONFIRM_REPLACE
    BANK_IMPORT_ALL,          // MSG_BANK_IMPORT only: both pools become the Bank; needs confirm
    BANK_EXPORT               // MSG_BANK_EXPORT only: Save as Bank
};
enum BankError : uint8_t {
    BANK_OK = 0,
    BANK_BUSY,
    BANK_BAD_NAME,
    BANK_NOT_FOUND,
    BANK_EXISTS,
    BANK_IO,
    BANK_BAD_FILE,
    BANK_NO_SPACE,
    BANK_NO_MEMORY,
    BANK_DEPENDENCY,
    BANK_AUDIO_BUSY,
    BANK_NO_BANK,
    BANK_EMPTY_SLOT,
    BANK_STALE,
    BANK_CONFIRM_REQUIRED,
    BANK_BAD_SLOT,
    BANK_POOL_FULL,    // too few free Voice Pool slots for an import
    BANK_PARTIAL,      // BANK_IMPORT_ALL: the outgoing set was released, some entries failed
    BANK_PRESET_FULL,  // too few free Preset Pool slots for an Add import
};
constexpr uint8_t BANK_CONFIRM_REPLACE = 1;
constexpr uint8_t BANK_WITH_SAMPLES = 2;       // BANK_SAVE_COPY only
constexpr uint8_t BANK_IMPORT_ALL_VOICES = 2;  // MSG_BANK_IMPORT Add / Replace only
struct BankOpMessage {
    uint32_t request_id = 0;
    uint32_t revision = 0;
    uint8_t op = BANK_GET;
    uint8_t slot = 0;  // stable Preset slot 0..127, shown as 1..128
    uint8_t reserved = 0;
    uint8_t flags = 0;
    char name[24]{};  // Open source or new destination; never a path
} __attribute__((packed));
// Selected Preset slots of the open Bank, copied with the Voices they reference
// into the Project's Preset Pool and Voice Pool (architecture.md §5.3, roadmap
// decision 11). Bit n of selection[n / 32] selects Bank Preset slot n.
// Add and Replace stage the whole selection privately and commit all or
// nothing. BANK_IMPORT_ALL ignores the selection (send it empty): after a
// preflight it replaces the whole Preset Pool and Voice Pool with the Bank,
// loading Voice by Voice; late failures are listed.
// Add places a Preset at its own slot number when free, else the first free
// slot; Replace overwrites the same slot numbers (Tracks keep their slot
// numbers) and needs BANK_CONFIRM_REPLACE. Voices always land in free Voice Pool
// slots; none is reused. Add with `destination` set copies exactly one selected
// Bank Preset into that Preset Pool slot, which must be empty (BANK_STALE
// otherwise); BANK_IMPORT_NONE keeps the own-number-else-first-free placement.
constexpr uint8_t BANK_IMPORT_NONE = 0xFF;
struct BankImportMessage {
    uint32_t request_id = 0;
    uint32_t revision = 0;  // Bank revision the selection was made against
    uint8_t op = BANK_IMPORT_ADD;
    uint8_t flags = 0;                       // BANK_CONFIRM_REPLACE, BANK_IMPORT_ALL_VOICES
    uint8_t destination = BANK_IMPORT_NONE;  // BANK_IMPORT_ADD of one Preset only
    uint8_t reserved = 0;
    uint32_t selection[4]{};
} __attribute__((packed));
static_assert(sizeof(BankImportMessage) == 28, "Bank import wire size");
inline bool IsValidBankImport(const BankImportMessage& m) {
    const bool any = m.selection[0] | m.selection[1] | m.selection[2] | m.selection[3];
    unsigned count = 0;
    for (const uint32_t word: m.selection)
        for (uint32_t bits = word; bits; bits &= bits - 1)
            ++count;
    // Replace complete set always brings every Voice, so the flag is for Add / Replace;
    // an Add may select no Preset when it imports only the Bank's Voices.
    const bool voices_only = m.op == BANK_IMPORT_ADD && (m.flags & BANK_IMPORT_ALL_VOICES);
    return m.request_id &&
           (m.op == BANK_IMPORT_ADD || m.op == BANK_IMPORT_REPLACE || m.op == BANK_IMPORT_ALL) &&
           !(m.flags & ~(BANK_CONFIRM_REPLACE | BANK_IMPORT_ALL_VOICES)) &&
           !(m.op == BANK_IMPORT_ALL && (m.flags & BANK_IMPORT_ALL_VOICES)) && !m.reserved &&
           (m.op == BANK_IMPORT_ALL ? !any : (any || voices_only)) &&
           (m.destination == BANK_IMPORT_NONE ||
            (m.op == BANK_IMPORT_ADD && m.destination < 128 && count == 1));
}
// Save as Bank (Bank 4.0): an empty selection saves the whole set, every Preset
// and every Voice of the Pools, referenced or not, each at its own slot number.
// A selection (Export selected) saves those Preset slots and only the Voices they
// reference, at their Voice Pool slot numbers; the status reports how many Voices
// were left out. Existing files are never replaced. On success the new Bank
// becomes the open Bank. Bit n of selection[n / 32] selects Preset slot n.
struct BankExportMessage {
    uint32_t request_id = 0;
    uint32_t revision = 0;
    uint8_t flags = 0;
    uint8_t reserved[3]{};
    uint32_t selection[4]{};
    char name[24]{};
} __attribute__((packed));
static_assert(sizeof(BankExportMessage) == 52, "Bank export wire size");
inline bool IsValidBankExport(const BankExportMessage& m) {
    return m.request_id && !m.flags && !m.reserved[0] && !m.reserved[1] && !m.reserved[2] &&
           m.name[0] && std::memchr(m.name, 0, sizeof(m.name));
}
// Sent once when an accepted import completes, after its MSG_BANK_STATUS.
// destination[n] is the Preset Pool slot that received Bank Preset slot n, or
// 0xFF when slot n was not imported (not selected, or the import failed).
// Informational: the Pools themselves remain the authority after a lost reply.
// The preflight fields estimate the selection's new sample audio (bytes and
// distinct files not already resident) against what was free when it began;
// all four are zero if the preflight did not complete. voices_needed and
// presets_needed count what the selection adds (BANK_POOL_FULL and
// BANK_PRESET_FULL report them against voices_free and presets_free); `voices`
// is how many Voices the import copied into the Voice Pool.
struct BankImportResultMessage {
    uint32_t request_id = 0;
    uint8_t op = BANK_IMPORT_ADD;
    uint8_t error = BANK_OK;
    uint8_t moved = 0;   // imported Presets whose destination differs from their Bank slot
    uint8_t voices = 0;  // Voices copied into the Voice Pool
    uint32_t needed_bytes = 0;
    uint32_t available_bytes = 0;
    uint16_t new_samples = 0;
    uint16_t free_samples = 0;
    uint8_t voices_needed = 0;
    uint8_t voices_free = 0;
    uint8_t presets_needed = 0;
    uint8_t presets_free = 0;
    uint8_t voices_skipped = 0;  // Bank Voices this import did not bring (none selected them)
    uint8_t reserved[3]{};
    uint8_t destination[128];
    BankImportResultMessage() { std::memset(destination, BANK_IMPORT_NONE, sizeof(destination)); }
} __attribute__((packed));
static_assert(sizeof(BankImportResultMessage) == 156, "Bank import result wire size");
inline bool IsValidBankImportResult(const BankImportResultMessage& m) {
    if (!m.request_id ||
        (m.op != BANK_IMPORT_ADD && m.op != BANK_IMPORT_REPLACE && m.op != BANK_IMPORT_ALL) ||
        m.error > BANK_PRESET_FULL || m.voices > 128 || m.voices_needed > 128 ||
        m.voices_free > 128 || m.presets_needed > 128 || m.presets_free > 128 ||
        m.voices_skipped > 128 || m.reserved[0] || m.reserved[1] || m.reserved[2])
        return false;
    const bool placed = m.error == BANK_OK || (m.error == BANK_PARTIAL && m.op == BANK_IMPORT_ALL);
    unsigned moved = 0;
    for (unsigned slot = 0; slot < 128; ++slot) {
        const uint8_t d = m.destination[slot];
        if (d == BANK_IMPORT_NONE)
            continue;
        if (d >= 128 || !placed || (m.op != BANK_IMPORT_ADD && d != slot))
            return false;
        moved += d != slot;
    }
    return moved == m.moved;
}
struct BankStatusMessage {
    uint32_t request_id = 0;
    uint32_t active_request_id = 0;
    uint32_t completed_request_id = 0;
    uint32_t revision = 1;
    uint8_t busy = 0;
    uint8_t error = BANK_OK;
    uint8_t active_op = BANK_GET;
    uint8_t completed_op = BANK_GET;
    uint8_t slot = 0;      // the Preset slot this readback describes
    uint8_t occupied = 0;  // that slot holds a Preset
    uint8_t loaded = 0;
    uint8_t blocked = 0;  // another storage owner; readback remains available
    char name[24]{};
    char preset[24]{};        // name of the Preset at `slot`
    uint8_t preset_type = 0;  // PresetTypeWire of that Preset
    uint8_t preset_refs = 0;  // Voice references in its stack
    uint8_t presets = 0;      // Presets in the open Bank
    uint8_t voices = 0;       // Voices in the open Bank's table
    uint8_t omitted = 0;      // the last Save as Bank: Voices left out (no saved Preset names them)
    uint8_t reserved[3]{};
} __attribute__((packed));
static_assert(sizeof(BankOpMessage) == 36 && sizeof(BankStatusMessage) == 80, "Bank wire sizes");
inline bool IsValidBankOp(const BankOpMessage& m) {
    return m.request_id &&
           (m.op == BANK_GET || m.op == BANK_NEW || m.op == BANK_OPEN || m.op == BANK_SAVE_COPY) &&
           m.slot < 128 && !m.reserved && !(m.flags & ~BANK_WITH_SAMPLES) &&
           (!(m.flags & BANK_WITH_SAMPLES) || m.op == BANK_SAVE_COPY);
}
inline bool IsValidBankStatus(const BankStatusMessage& m) {
    bool name_end = false, preset_end = false;
    for (char c: m.name)
        name_end |= c == 0;
    for (char c: m.preset)
        preset_end |= c == 0;
    return m.request_id && m.revision && m.busy <= 1 && m.blocked <= 1 && m.loaded <= 1 &&
           m.occupied <= m.loaded && m.slot < 128 && m.error <= BANK_PRESET_FULL &&
           m.active_op <= BANK_EXPORT && m.completed_op <= BANK_EXPORT && name_end && preset_end &&
           m.preset_type <= 1 && m.preset_refs <= kMaxPresetRefs && m.presets <= 128 &&
           m.voices <= 128 && m.omitted <= 128 && !m.reserved[0] && !m.reserved[1] &&
           !m.reserved[2] &&
           (m.busy ? m.active_request_id != 0 && m.active_op != BANK_GET
                   : m.active_request_id == 0);
}

// 0x97/0x98 (MSG_BANK_MAP_OP/STATUS, the Project Bank Select map) were retired
// in protocol 14: Program Change selects resident Pool slots and CC0/CC32 are
// ignored. Keep the IDs reserved for a future resident-bank address.

// Song arrangement commands address stable Project slots. Structural edits are
// stopped-only; playback borrows the frozen Project until callback release.
enum SeqSongOp : uint8_t {
    SEQ_SONG_GET,
    SEQ_SONG_CREATE,
    SEQ_SONG_RENAME,
    SEQ_SONG_INSERT,
    SEQ_SONG_REMOVE,
    SEQ_SONG_MOVE,
    SEQ_SONG_SET_ENTRY,
    SEQ_SONG_TEMPO,
    SEQ_SONG_PLAY,
    SEQ_SONG_STOP
};
enum SeqSongError : uint8_t {
    SEQ_SONG_OK,
    SEQ_SONG_BUSY,
    SEQ_SONG_BAD_NAME,
    SEQ_SONG_EMPTY,
    SEQ_SONG_EXISTS,
    SEQ_SONG_STOP_FIRST,
    SEQ_SONG_NO_MEMORY,
    SEQ_SONG_BAD_ENTRY,
    SEQ_SONG_CAPTURE_BUSY
};
struct SeqSongOpMessage {
    uint32_t request_id = 0;
    uint8_t op = SEQ_SONG_GET, song = 0, entry = 0, destination = 0;
    uint8_t pattern = 0, repeats = 1, loop = 0, reserved = 0;
    uint16_t tempo_bpm_x100 = 12000;
    char name[24]{};
} __attribute__((packed));
struct SeqSongEntry {
    uint8_t pattern = 0, repeats = 1;
} __attribute__((packed));
struct SeqSongStatusMessage {
    uint32_t request_id = 0, active_request_id = 0, completed_request_id = 0;
    uint8_t busy = 0, error = SEQ_SONG_OK, completed_op = SEQ_SONG_GET;
    uint8_t song = 0, used = 0, selected_song = 0xff;
    uint8_t playing_song = 0xff, playing_entry = 0, playing_repeat = 0, loop = 0;
    uint8_t active_pattern = 0, length = 0;
    uint16_t tempo_bpm_x100 = 12000;
    char name[24]{};
    SeqSongEntry entries[128]{};
} __attribute__((packed));
inline bool IsValidSeqSongOp(const SeqSongOpMessage& m) {
    return m.request_id && m.op <= SEQ_SONG_STOP && m.song < 16 && m.entry < 128 &&
           m.destination < 128 && m.pattern < 128 && m.repeats && m.loop <= 1 && !m.reserved &&
           m.tempo_bpm_x100 >= 2000 && m.tempo_bpm_x100 <= 30000;
}
inline bool IsValidSeqSongStatus(const SeqSongStatusMessage& m) {
    bool terminated = false;
    for (char c: m.name)
        terminated |= c == 0;
    if (!m.request_id || m.busy > 1 || m.error > SEQ_SONG_CAPTURE_BUSY ||
        m.completed_op > SEQ_SONG_STOP || m.song >= 16 || m.used > 1 ||
        (m.selected_song != 0xff && m.selected_song >= 16) ||
        (m.playing_song != 0xff && m.playing_song >= 16) || m.playing_entry >= 128 || m.loop > 1 ||
        m.active_pattern >= 128 || m.length > 128 || (m.used && !m.length) || !terminated ||
        m.tempo_bpm_x100 < 2000 || m.tempo_bpm_x100 > 30000 ||
        (m.busy ? !m.active_request_id : m.active_request_id != 0))
        return false;
    for (uint8_t i = 0; i < m.length; ++i)
        if (m.entries[i].pattern >= 128 || !m.entries[i].repeats)
            return false;
    return true;
}
static_assert(sizeof(SeqSongOpMessage) == 38 && sizeof(SeqSongStatusMessage) == 306,
              "Song wire sizes");

// Project Pattern slots are stable zero-based identities, independent of files.
enum SeqSlotOp : uint8_t {
    SEQ_SLOT_GET,
    SEQ_SLOT_CREATE,
    SEQ_SLOT_COPY,
    SEQ_SLOT_RENAME,
    SEQ_SLOT_SELECT,
    SEQ_SLOT_LAUNCH
};
enum SeqSlotError : uint8_t {
    SEQ_SLOT_OK,
    SEQ_SLOT_BUSY,
    SEQ_SLOT_BAD_NAME,
    SEQ_SLOT_EMPTY,
    SEQ_SLOT_EXISTS,
    SEQ_SLOT_STOP_FIRST,
    SEQ_SLOT_NO_MEMORY,
    SEQ_SLOT_CAPTURE_BUSY,
    SEQ_SLOT_CANCELLED
};
struct SeqSlotOpMessage {
    uint32_t request_id = 0;
    uint8_t op = SEQ_SLOT_GET;
    uint8_t slot = 0;  // destination / inspected slot; COPY copies the active Pattern
    uint16_t reserved = 0;
    char name[24]{};
} __attribute__((packed));
struct SeqSlotStatusMessage {
    uint32_t request_id = 0, active_request_id = 0, completed_request_id = 0;
    uint8_t busy = 0, error = SEQ_SLOT_OK, completed_op = SEQ_SLOT_GET;
    uint8_t slot = 0, used = 0, active_pattern = 0;
    uint8_t queued_pattern = 0xff;
    uint8_t reserved = 0;
    char name[24]{};  // inspected slot name, not a file path
} __attribute__((packed));
static_assert(sizeof(SeqSlotOpMessage) == 32 && sizeof(SeqSlotStatusMessage) == 44,
              "Pattern slot wire sizes");
inline bool IsValidSeqSlotOp(const SeqSlotOpMessage& m) {
    return m.request_id && m.op <= SEQ_SLOT_LAUNCH && m.slot < 128 && !m.reserved;
}
inline bool IsValidSeqSlotStatus(const SeqSlotStatusMessage& m) {
    bool terminated = false;
    for (char c: m.name)
        terminated |= c == 0;
    return m.request_id && m.busy <= 1 && m.error <= SEQ_SLOT_CANCELLED &&
           m.completed_op <= SEQ_SLOT_LAUNCH && m.slot < 128 && m.used <= 1 &&
           m.active_pattern < 128 && (m.queued_pattern == 0xff || m.queued_pattern < 128) &&
           !m.reserved && terminated &&
           (m.busy ? m.active_request_id != 0 : m.active_request_id == 0);
}

// Pattern persistence is a foreground job. GET polls retained completion;
// reads never replay a mutation whose outcome was lost on the link.
enum SeqFileOp : uint8_t {
    SEQ_FILE_GET = 0,
    SEQ_FILE_SAVE_COPY = 1,
    SEQ_FILE_LOAD = 2,
    SEQ_FILE_NEW = 3
};
enum SeqFileError : uint8_t {
    SEQ_FILE_OK = 0,
    SEQ_FILE_BUSY = 1,
    SEQ_FILE_BAD_NAME = 2,
    SEQ_FILE_NOT_FOUND = 3,
    SEQ_FILE_EXISTS = 4,
    SEQ_FILE_IO = 5,
    SEQ_FILE_BAD_FILE = 6,
    SEQ_FILE_CAPTURE_BUSY = 7,
    SEQ_FILE_NO_SPACE = 8
};
constexpr size_t SEQ_FILE_NAME_BYTES = 24;
struct SeqFileOpMessage {
    uint32_t request_id = 0;
    uint8_t op = SEQ_FILE_GET;
    uint8_t reserved[3]{};
    char name[SEQ_FILE_NAME_BYTES]{};
} __attribute__((packed));
struct SeqFileStatusMessage {
    uint32_t request_id = 0;
    uint32_t active_request_id = 0;
    uint32_t completed_request_id = 0;
    uint8_t busy = 0;
    uint8_t error = SEQ_FILE_OK;
    uint8_t completed_op = SEQ_FILE_GET;
    uint8_t reserved = 0;
    char name[SEQ_FILE_NAME_BYTES]{};  // last successful save/load; empty after New
} __attribute__((packed));
static_assert(sizeof(SeqFileOpMessage) == 32, "pattern file request wire size");
static_assert(sizeof(SeqFileStatusMessage) == 40, "pattern file status wire size");
inline bool IsValidSeqFileOp(const SeqFileOpMessage& m) {
    return m.request_id && m.op <= SEQ_FILE_NEW && !m.reserved[0] && !m.reserved[1] &&
           !m.reserved[2];
}

enum SeqPatternOpCode : uint8_t {
    SEQ_OP_SET_STEP = 0,
    SEQ_OP_TOGGLE_STEP = 1,
    SEQ_OP_SET_STEP_PROB = 2,
    SEQ_OP_SET_STEP_MICRO = 3,
    SEQ_OP_TRACK_MUTE = 4,
    SEQ_OP_PATTERN_LENGTH = 5,
    SEQ_OP_PATTERN_SCALE = 6,
    SEQ_OP_PATTERN_SWING = 7,
    SEQ_OP_SET_PARAM_LOCK = 8,
    SEQ_OP_CLEAR_PARAM_LOCKS = 9,
    SEQ_OP_CLEAR_TRACK = 10,  // clear all steps and their locks; retain track mute
    // Kit step: arg_u8 pad 0..15, arg_u16 velocity 1..127 sets the pad at that
    // velocity, 0 clears it. Other pads are untouched.
    SEQ_OP_SET_PAD = 11,
    SEQ_OP_CLEAR_PARAM_LOCK = 12,  // arg_u8: ControlParameter to remove
    // Atomic replacement: arg_s16 slot 0..3, arg_u8 parameter (0 clears),
    // arg_u16 value. Duplicate parameters in another slot are rejected.
    SEQ_OP_SET_PARAM_LOCK_SLOT = 13,
    SEQ_OP_SET_NOTE_LANE = 14,  // arg_u8 lane; arg_u16 note | velocity<<8; arg_s16 gate ticks
    // 15 was SEQ_OP_SET_MELODIC (retired in protocol 20; the bound Voice decides).
    SEQ_OP_RECORD_TARGET = 16,  // arm the selected track and step; not Pattern data
};
struct SeqPatternOpMessage {
    uint8_t op;      // SeqPatternOpCode
    uint8_t track;   // 0..15 (ignored for pattern-scoped ops)
    uint8_t step;    // 0..63 (ignored for track/pattern-scoped ops)
    uint8_t arg_u8;  // op-dependent (see table above)
    uint16_t arg_u16;
    int16_t arg_s16;

    SeqPatternOpMessage() : op(0), track(0), step(0), arg_u8(0), arg_u16(0), arg_s16(0) {}
    SeqPatternOpMessage(uint8_t op_,
                        uint8_t track_,
                        uint8_t step_,
                        uint8_t arg_u8_,
                        uint16_t arg_u16_,
                        int16_t arg_s16_)
        : op(op_),
          track(track_),
          step(step_),
          arg_u8(arg_u8_),
          arg_u16(arg_u16_),
          arg_s16(arg_s16_) {}
} __attribute__((packed));

// MSG_SEQ_PATTERN_SYNC is directional: a small read request E->D and a
// complete 16-step page D->E. The callback's pending pattern is authoritative;
// readback includes accepted edits even before the next active-pattern swap.
// Clients allow one outstanding page and discard replies with another id.
// Kit pads occupy the General MIDI drum range: pad i (0-based) is note
// VOICE_PAD_FIRST_NOTE + i. Defined here, ahead of the sequencer messages whose
// drum-step default uses it; the pad index stays a plain 0..15 so a later pad
// bank bit does not collide with the note mapping.
static constexpr uint8_t VOICE_PAD_COUNT = 16;
static constexpr uint8_t VOICE_PAD_FIRST_NOTE = 36;
static constexpr uint8_t SEQ_PAGE_STEPS = 16;
static constexpr uint8_t SEQ_MAX_STEPS = 64;
static constexpr uint8_t SEQ_TRACK_COUNT = 16;
static constexpr uint8_t SEQ_STEP_LOCKS = 4;

struct SeqPatternRequestMessage {
    uint32_t request_id = 0;
    uint8_t track = 0;
    uint8_t first_step = 0;  // aligned to SEQ_PAGE_STEPS
    uint16_t reserved = 0;
} __attribute__((packed));

inline bool IsValidSeqPatternRequest(const SeqPatternRequestMessage& m) {
    return m.request_id != 0 && m.track < SEQ_TRACK_COUNT && m.first_step < SEQ_MAX_STEPS &&
           m.first_step % SEQ_PAGE_STEPS == 0;
}

struct SeqLockState {
    uint8_t parameter = 0;
    uint16_t value = 0;
} __attribute__((packed));

struct SeqStepState {
    uint8_t on = 0;
    uint8_t velocity = 100;
    uint8_t probability = 100;
    uint8_t retrig_count = 0;
    uint8_t retrig_rate_ticks = 0;
    int16_t micro_offset = 0;
    uint16_t pad_mask = 0;  // kit pads that fire on this step (bit p = pad p)
    SeqLockState locks[SEQ_STEP_LOCKS]{};
} __attribute__((packed));

struct SeqPatternSyncMessage {
    uint32_t request_id = 0;
    uint8_t track = 0;
    uint8_t first_step = 0;
    uint8_t length = 0;
    uint8_t scale = 0;
    uint8_t swing = 50;
    uint8_t enabled = 0;
    uint8_t clock_source = SEQ_CLOCK_INTERNAL;
    uint8_t input_mode = SEQ_INPUT_PLAY;
    uint8_t quantize = 0;
    uint8_t valid = 0;  // 0: invalid request; no step data may be used
    uint16_t tempo_bpm_x100 = 12000;
    SeqStepState steps[SEQ_PAGE_STEPS]{};
} __attribute__((packed));

static_assert(sizeof(SeqPatternRequestMessage) == 8, "sequencer request wire size");
static_assert(sizeof(SeqStepState) == 21, "sequencer step wire size");
static_assert(sizeof(SeqPatternSyncMessage) == 352, "sequencer page wire size");
static_assert(sizeof(SeqPatternSyncMessage) <= 506, "page fits a 512-byte packet");

// Scoped UI commands cannot edit a new Pattern using an outgoing grid image.
// Epoch changes on every whole-Pattern replacement, even a return to the same slot.
struct SeqSlotEditMessage {
    uint32_t epoch = 0;
    uint8_t pattern = 0;
    SeqPatternOpMessage edit;
} __attribute__((packed));
struct SeqSlotPageMessage {
    uint32_t epoch = 0;
    uint8_t pattern = 0;
    SeqPatternSyncMessage page;
    uint8_t read_only = 0;  // frozen Song playback
} __attribute__((packed));
// Op 15 is retired (protocol 20) and SET_PAD carries a pad and a velocity.
inline bool IsValidSeqPatternOp(const SeqPatternOpMessage& m) {
    if (m.op > SEQ_OP_RECORD_TARGET || m.op == 15 || m.track >= SEQ_TRACK_COUNT ||
        m.step >= SEQ_MAX_STEPS)
        return false;
    return m.op != SEQ_OP_SET_PAD || (m.arg_u8 < VOICE_PAD_COUNT && m.arg_u16 <= 127);
}
inline bool IsValidSeqSlotEdit(const SeqSlotEditMessage& m) {
    return m.epoch && m.pattern < 128 && IsValidSeqPatternOp(m.edit);
}
inline bool IsValidSeqSlotPage(const SeqSlotPageMessage& m) {
    return m.read_only <= 1 && m.epoch && m.pattern < 128 && m.page.request_id &&
           m.page.valid <= 1 && m.page.track < SEQ_TRACK_COUNT &&
           m.page.first_step < SEQ_MAX_STEPS && m.page.first_step % SEQ_PAGE_STEPS == 0;
}
static_assert(sizeof(SeqSlotEditMessage) == 13 && sizeof(SeqSlotPageMessage) == 358,
              "Scoped Pattern wire sizes");

// Single-step read avoids enlarging the 342-byte grid page beyond UART capacity.
// Requests reuse SeqPatternRequestMessage; first_step is unaligned here.
struct SeqNoteLaneState {
    uint8_t note = 60, velocity = 0;
    uint16_t gate_ticks = 24;
} __attribute__((packed));
struct SeqNotesMessage {
    uint32_t request_id = 0, epoch = 0, revision = 0;
    uint8_t pattern = 0, track = 0, step = 0;
    uint8_t read_only = 0, input_mode = 0, quantize = 0;
    uint8_t clock_source = 0, playing = 0, record_step = 0;
    uint16_t tempo_bpm_x100 = 12000;
    SeqNoteLaneState notes[4]{};
    // Kit pads of this step: bit p set exactly when pad_velocity[p] is 1..127.
    uint16_t pad_mask = 0;
    uint8_t pad_velocity[VOICE_PAD_COUNT]{};
} __attribute__((packed));
inline bool IsValidSeqNotesRequest(const SeqPatternRequestMessage& m) {
    return m.request_id && m.track < 16 && m.first_step < 64 && !m.reserved;
}
inline bool IsValidSeqNotes(const SeqNotesMessage& m) {
    if (!m.request_id || !m.epoch || m.pattern >= 128 || m.track >= 16 || m.step >= 64 ||
        m.read_only > 1 || m.input_mode > SEQ_INPUT_LIVE_ERASE || m.quantize > 2 ||
        m.clock_source > 1 || m.playing > 1 || m.record_step >= 64 || m.tempo_bpm_x100 < 2000 ||
        m.tempo_bpm_x100 > 30000)
        return false;
    for (const auto& n: m.notes)
        if (n.note > 127 || n.velocity > 127 || n.gate_ticks > 32767)
            return false;
    for (uint8_t p = 0; p < VOICE_PAD_COUNT; ++p)
        if (m.pad_velocity[p] > 127 || ((m.pad_mask >> p) & 1u) != (m.pad_velocity[p] != 0))
            return false;
    return true;
}
static_assert(sizeof(SeqNotesMessage) == 57, "single step wire size");

// MSG_SEQ_PLAYHEAD (D->E): coalesced playhead + sync feedback for the UI.
// measured_bpm_x100 mirrors SeqTransportMessage's tempo encoding.
struct SeqPlayheadMessage {
    uint8_t pattern;     // active pattern index
    uint8_t step;        // current step 0..63
    uint8_t playing;     // 0=stopped, 1=playing
    uint8_t sync_state;  // 0=internal,1=acquiring,2=locked,3=freewheel
    uint16_t measured_bpm_x100;
    uint32_t loop_count;  // patterns elapsed since transport start

    SeqPlayheadMessage()
        : pattern(0), step(0), playing(0), sync_state(0), measured_bpm_x100(12000), loop_count(0) {}
    SeqPlayheadMessage(uint8_t pattern_,
                       uint8_t step_,
                       uint8_t playing_,
                       uint8_t sync_state_,
                       uint16_t measured_bpm_x100_,
                       uint32_t loop_count_)
        : pattern(pattern_),
          step(step_),
          playing(playing_),
          sync_state(sync_state_),
          measured_bpm_x100(measured_bpm_x100_),
          loop_count(loop_count_) {}
} __attribute__((packed));

enum MidiClockEventType : uint8_t {
    MIDI_CLK_TICK = 0,      // 0xF8
    MIDI_CLK_START = 1,     // 0xFA
    MIDI_CLK_CONTINUE = 2,  // 0xFB
    MIDI_CLK_STOP = 3,      // 0xFC
    MIDI_CLK_SPP = 4,       // 0xF2 (song position pointer)
};
// MSG_MIDI_CLOCK_EVENT (E->D): a forwarded MIDI real-time/transport byte. Per
// midi-sync-tempo-follower.md §2/§3 the ESP32 sends the DELTA since the
// previous distinct CLOCK timestamp from this source, divided by its clock count
// when USB groups clocks (never an absolute foreign timestamp), so
// the Daisy's tempo follower cannot mix clock domains.
struct MidiClockEventMessage {
    uint8_t event;          // MidiClockEventType
    uint8_t source;         // 0=DIN, 1=USB
    uint16_t tick_seq;      // wraps; gap detection for dropped ticks
    uint32_t esp_delta_us;  // per-clock us (batch mean); 0 without a distinct timestamp
    uint16_t spp_beats16;   // SPP payload in MIDI beats (16th notes); event==MIDI_CLK_SPP only
    uint16_t reserved;

    MidiClockEventMessage()
        : event(0), source(0), tick_seq(0), esp_delta_us(0), spp_beats16(0), reserved(0) {}
    MidiClockEventMessage(uint8_t event_,
                          uint8_t source_,
                          uint16_t tick_seq_,
                          uint32_t esp_delta_us_,
                          uint16_t spp_beats16_)
        : event(event_),
          source(source_),
          tick_seq(tick_seq_),
          esp_delta_us(esp_delta_us_),
          spp_beats16(spp_beats16_),
          reserved(0) {}
} __attribute__((packed));

inline bool IsValidMidiClockEvent(const MidiClockEventMessage& m) {
    return m.source <= 1 && m.event <= MIDI_CLK_SPP && !m.reserved && m.spp_beats16 <= 0x3fff &&
           (m.event == MIDI_CLK_SPP || !m.spp_beats16) &&
           (m.event == MIDI_CLK_TICK || !m.esp_delta_us);
}

// MIDI Program Change: raw zero-based channel and program (Bank slot).
struct MidiProgramMessage {
    uint8_t program, channel;
    uint16_t reserved;
    MidiProgramMessage() : program(0), channel(0), reserved(0) {}
    MidiProgramMessage(uint8_t program_, uint8_t channel_)
        : program(program_), channel(channel_), reserved(0) {}
} __attribute__((packed));
static_assert(sizeof(MidiProgramMessage) == 4, "MIDI Program wire size");
inline bool IsValidMidiProgram(const MidiProgramMessage& m) {
    return m.program < 128 && m.channel < 16 && !m.reserved;
}

// MSG_MIDI_CC (E->D): a forwarded MIDI control change. The Daisy owns the
// CC->modulation-source mapping (param-locks-and-modulation.md §6).
struct MidiCcMessage {
    uint8_t cc;
    uint8_t value;
    uint8_t channel;
    uint8_t reserved;

    MidiCcMessage() : cc(0), value(0), channel(0), reserved(0) {}
    MidiCcMessage(uint8_t cc_, uint8_t value_, uint8_t channel_)
        : cc(cc_), value(value_), channel(channel_), reserved(0) {}
} __attribute__((packed));

inline bool IsValidMidiCc(const MidiCcMessage& m) {
    return m.cc <= 127 && m.value <= 127 && m.channel < 16 && m.reserved == 0;
}

struct MidiPressureMessage {
    uint8_t value = 0;
    uint8_t channel = 0;
};
static_assert(sizeof(MidiPressureMessage) == 2);
inline bool IsValidMidiPressure(const MidiPressureMessage& m) {
    return m.value <= 127 && m.channel < 16;
}

// MSG_SEQ_CLOCK_OUT (D->E): the Daisy is the timing master; the ESP32 turns
// these into 0xF8/0xFA/... bytes on DIN + USB immediately (no TX coalescing).
struct SeqClockOutMessage {
    uint8_t event;  // MidiClockEventType
    uint8_t reserved;
    uint16_t tick_seq;
    uint16_t spp_beats16;  // event==MIDI_CLK_SPP only
    uint16_t reserved2;

    SeqClockOutMessage() : event(0), reserved(0), tick_seq(0), spp_beats16(0), reserved2(0) {}
    SeqClockOutMessage(uint8_t event_, uint16_t tick_seq_, uint16_t spp_beats16_)
        : event(event_),
          reserved(0),
          tick_seq(tick_seq_),
          spp_beats16(spp_beats16_),
          reserved2(0) {}
} __attribute__((packed));

enum VoiceOpCode : uint8_t {
    VOICE_OP_SFZ_PROBE = 1,
    VOICE_OP_SFZ_LOAD = 2,
    // Modulation matrix (param-locks-and-modulation.md §3/§9 stage 4):
    // writes one of a voice's 8 mod-matrix slots. `slot` above still
    // means the VOICE slot (0..15) an SFZ load also targets;
    // VoiceOpMessage::mod_slot_index below is which of THAT voice's 8
    // matrix slots this particular write targets. `path` is unused for
    // this op.
    VOICE_OP_SET_MOD_SLOT = 3,
    VOICE_OP_SET_TAGS = 10,       // tags bitmask; metadata only, no voice changes
    VOICE_OP_NEW_KEYBOARD = 9,    // new empty keyboard Voice; path carries name
    VOICE_OP_NEW = 4,             // new empty drum Voice; path carries its name
    VOICE_OP_SAVE = 5,            // save a new .wxv copy; path carries the filename stem
    VOICE_OP_SET_NAME = 6,        // rename in RAM; path carries the display name
    VOICE_OP_SET_PAD_SAMPLE = 7,  // pad_index/sample_id/choke; zero sample clears the pad
    VOICE_OP_GET_PAD_MAP = 8,     // reply is MSG_VOICE_ZONE_SYNC
    VOICE_OP_SET_MAP_MODE = 11,   // revision guards conversion; reserved = 0 Keys / 1 Pads

};

// VoiceOpMessage::flags. Each flag belongs to one op; any other bit, or a
// flag on another op, is refused as a bad request.
enum VoiceOpFlags : uint8_t {
    // VOICE_OP_SAVE: copy every referenced WAV into voices/<name>/ and write
    // the zones' paths relative to the .wxv, so the file and its folder move as a unit.
    VOICE_OP_FLAG_WITH_SAMPLES = 1u << 0,
    // VOICE_OP_SFZ_LOAD: `slot` is a Voice Pool slot (0..127, or
    // POOL_FIRST_FREE), not a Track. The sound is created there unassigned and
    // no Track stops; an occupied slot is refused with VOICE_ERROR_EXISTS.
    // Status replies echo the requested slot; LOAD_COMPLETE carries the slot used.
    VOICE_OP_FLAG_POOL_SLOT = 1u << 1,
};

enum VoiceStatusState : uint8_t {
    VOICE_STATUS_PROBING = 1,
    VOICE_STATUS_PROBE_COMPLETE = 2,
    VOICE_STATUS_LOAD_BEGIN = 3,
    VOICE_STATUS_LOAD_PROGRESS = 4,
    VOICE_STATUS_LOAD_COMPLETE = 5,
    VOICE_STATUS_FAILED = 6,
};

enum VoiceStatusFlags : uint8_t {
    VOICE_STATUS_MISSING_FILES = 1u << 0,
    VOICE_STATUS_EXCEEDS_MEMORY = 1u << 1,
    VOICE_STATUS_INVALID_FILES = 1u << 2,
};

enum VoiceError : uint8_t {
    VOICE_ERROR_NONE = 0,
    VOICE_ERROR_BAD_FILE = 1,
    VOICE_ERROR_TOO_MANY_REGIONS = 2,
    VOICE_ERROR_MISSING_SAMPLES = 3,
    VOICE_ERROR_UNSUPPORTED_SAMPLE = 4,
    VOICE_ERROR_TOO_LARGE = 5,
    VOICE_ERROR_NO_MEMORY = 6,
    VOICE_ERROR_BUSY = 7,
    VOICE_ERROR_IO = 8,
    VOICE_ERROR_EXISTS = 9,
    VOICE_ERROR_NO_SPACE = 10,
    // A zone/pad/key-map edit would push a Preset that references the Voice past
    // kMaxPresetKeys flattened keys; the edit is refused and rolled back.
    VOICE_ERROR_PRESET_TOO_MANY_KEYS = 11,
};

// MSG_VOICE_OP (E->D). request_id lets the browser discard a probe response
// that belongs to a selection the user has already moved away from.
//
// mod_slot_index/mod_source/mod_dest/mod_depth/mod_curve/mod_flags are used
// only by VOICE_OP_SET_MOD_SLOT and mirror mod_matrix.hpp's ModSlot
// field-for-field (mod_source/mod_dest/mod_curve are that Daisy-only
// header's ModSource/ModDest/ModCurve enums, carried here as raw bytes so
// this shared protocol header does not depend on Daisy audio-engine code -
// the same reasoning MidiCcMessage's `cc` byte already follows). `path` is
// unused/empty for this op, the same way `path` is unused for a pure probe
// vs. a load in the other direction.
struct VoiceOpMessage {
    uint32_t request_id;
    uint8_t slot;
    uint8_t op;     // VoiceOpCode
    uint8_t flags;  // VoiceOpFlags; zero from every frontend that predates them
    // SET_MAP_MODE: mode 0/1; every other operation leaves zero.
    uint8_t reserved;
    char path[BROWSE_PATH_MAX] = {};
    uint8_t mod_slot_index;  // 0..kMaxModSlots-1 (mod_matrix.hpp)
    uint8_t mod_source;      // ModSource
    uint8_t mod_dest;        // ModDest
    int16_t mod_depth;       // +-32767 -> +-100%
    uint8_t mod_curve;       // ModCurve
    uint8_t mod_flags;       // ModSlotFlags
    uint8_t pad_index = 0;
    uint8_t pad_choke = 0;
    uint16_t pad_sample_id = 0;
    uint8_t tags = 0;
    uint32_t revision = 0;  // expected Voice revision (Voice-addressed mutations)
    // Protocol 24: the boot-scoped id of the Voice at `slot` for the
    // Voice-addressed ops (SET_MOD_SLOT, SAVE, SET_NAME, SET_PAD_SAMPLE,
    // GET_PAD_MAP, SET_TAGS, SET_MAP_MODE). Zero for probe/load/new, whose
    // `slot` is a Track (or a Pool slot with VOICE_OP_FLAG_POOL_SLOT).
    uint32_t voice_id = 0;

    VoiceOpMessage()
        : request_id(0),
          slot(0),
          op(0),
          flags(0),
          reserved(0),
          mod_slot_index(0),
          mod_source(0),
          mod_dest(0),
          mod_depth(0),
          mod_curve(0),
          mod_flags(0) {
        path[0] = '\0';
    }
    VoiceOpMessage(uint32_t request_id_, uint8_t slot_, uint8_t op_, const char* path_)
        : request_id(request_id_),
          slot(slot_),
          op(op_),
          flags(0),
          reserved(0),
          mod_slot_index(0),
          mod_source(0),
          mod_dest(0),
          mod_depth(0),
          mod_curve(0),
          mod_flags(0) {
        detail::CopyWireString(path, sizeof(path), path_);
    }
    // VOICE_OP_SET_MOD_SLOT.
    VoiceOpMessage(uint32_t request_id_,
                   uint8_t slot_,
                   uint8_t mod_slot_index_,
                   uint8_t mod_source_,
                   uint8_t mod_dest_,
                   int16_t mod_depth_,
                   uint8_t mod_curve_,
                   uint8_t mod_flags_)
        : request_id(request_id_),
          slot(slot_),
          op(VOICE_OP_SET_MOD_SLOT),
          flags(0),
          reserved(0),
          mod_slot_index(mod_slot_index_),
          mod_source(mod_source_),
          mod_dest(mod_dest_),
          mod_depth(mod_depth_),
          mod_curve(mod_curve_),
          mod_flags(mod_flags_) {
        path[0] = '\0';
    }
} __attribute__((packed));

static constexpr size_t VOICE_NAME_BYTES = 24;

struct VoicePadState {
    uint16_t sample_id = 0;
    uint8_t choke_group = 0;
    uint8_t note = 0;
} __attribute__((packed));

// Main-loop snapshot; completed_request_id/error retain the last mutation's
// outcome across read retries. A read does not acknowledge a lost mutation.
struct VoiceZoneSyncMessage {
    uint32_t request_id = 0;
    uint32_t completed_request_id = 0;
    uint8_t voice = 0;  // Voice Pool slot (protocol 24; was the Track)
    uint8_t loaded = 0;
    uint8_t mode = 0;
    uint8_t editable = 0;
    uint8_t busy = 0;
    uint8_t error = 0;
    char name[VOICE_NAME_BYTES] = {};
    VoicePadState pads[VOICE_PAD_COUNT] = {};
    uint8_t tags = 0;
    uint32_t revision = 0;
    uint32_t voice_id = 0;  // boot-scoped id of the Voice at `voice`; a New reply names the new one
} __attribute__((packed));
static_assert(sizeof(VoiceZoneSyncMessage) <= 122, "pad map fits a 128-byte packet");

enum VoiceOscOp : uint8_t { VOICE_OSC_GET = 0, VOICE_OSC_SET = 1, VOICE_OSC_SET_PLAYBACK = 2 };
struct VoiceOscSettings {
    float level = 1.0f;
    int8_t coarse = 0, fine = 0;
    uint8_t keytrack = 1, mono = 0;  // mono: explicit stereo downmix; next-note setting
} __attribute__((packed));
struct VoiceOscOpMessage {
    uint32_t request_id = 0, revision = 0, voice_id = 0;
    uint8_t voice = 0, op = VOICE_OSC_GET;  // `voice`: Voice Pool slot
    uint8_t playback = 0;                   // VOICE_OSC_SET_PLAYBACK only; zero otherwise
    VoiceOscSettings value{};
} __attribute__((packed));
struct VoiceOscSyncMessage {
    uint32_t request_id = 0, completed_request_id = 0, revision = 0, voice_id = 0;
    uint8_t voice = 0, valid = 0, busy = 0;
    uint8_t error = 0, zones = 0, playback = 0;  // Audio::Playback choice (next note)
    VoiceOscSettings value{};
} __attribute__((packed));
static_assert(sizeof(VoiceOscOpMessage) == 23, "oscillator request wire size");
static_assert(sizeof(VoiceOscSyncMessage) == 30, "oscillator snapshot wire size");
inline bool IsValidVoiceOscOp(const VoiceOscOpMessage& m) {
    if (!m.request_id || !IsValidVoiceAddress(m.voice, m.voice_id) ||
        (m.op == VOICE_OSC_SET_PLAYBACK ? !Audio::Playback::Valid(m.playback) : m.playback != 0) ||
        m.op > VOICE_OSC_SET_PLAYBACK || m.value.mono > 1)
        return false;
    if (m.op == VOICE_OSC_GET)
        return true;
    if (!m.revision)
        return false;
    if (m.op == VOICE_OSC_SET_PLAYBACK)
        return true;  // playback carries a validated Audio::Playback choice
    // Inclusive comparisons reject infinities and NaNs without a libm dependency.
    return m.value.level >= 0 && m.value.level <= 64 && m.value.keytrack <= 1;
}

// Latest lock eviction, with a cumulative count so a burst is not hidden.
struct SeqLockNoticeMessage {
    uint32_t count = 0, epoch = 0;
    uint8_t pattern = 0, track = 0, step = 0, removed = 0, added = 0;
} __attribute__((packed));
static_assert(sizeof(SeqLockNoticeMessage) == 13);
inline bool IsValidSeqLockNotice(const SeqLockNoticeMessage& m) {
    return m.count && m.epoch && m.pattern < 16 && m.track < 16 && m.step < 64 && m.removed &&
           m.added;
}

// Project-owned global LFO. Voice/Bank saves do not own this state.
struct GlobalLfoSettings {
    float rate_hz = 1;
    uint8_t wave = 0, sync_div = 0, restart = 0, reserved = 0;
} __attribute__((packed));
enum GlobalLfoOp : uint8_t { GLOBAL_LFO_GET, GLOBAL_LFO_SET, GLOBAL_LFO_RESET };
struct GlobalLfoOpMessage {
    uint32_t request_id = 0, revision = 0;
    uint8_t op = GLOBAL_LFO_GET;
    GlobalLfoSettings value;
} __attribute__((packed));
struct GlobalLfoSyncMessage {
    uint32_t request_id = 0, completed_request_id = 0, revision = 1;
    uint8_t error = 0;  // 0 accepted, 1 stale revision, 2 Project busy
    GlobalLfoSettings value;
} __attribute__((packed));
inline bool IsValidGlobalLfoSettings(const GlobalLfoSettings& v) {
    return v.rate_hz >= LfoControl::kMinRateHz && v.rate_hz <= LfoControl::kMaxRateHz &&
           v.wave <= 4 && LfoControl::ValidDivision(v.sync_div) && v.restart <= 2 && !v.reserved;
}
inline bool IsValidGlobalLfoOp(const GlobalLfoOpMessage& m) {
    return m.request_id && m.op <= GLOBAL_LFO_RESET &&
           (m.op == GLOBAL_LFO_GET || (m.revision && IsValidGlobalLfoSettings(m.value)));
}
static_assert(sizeof(GlobalLfoOpMessage) == 17);
static_assert(sizeof(GlobalLfoSyncMessage) == 21);

// Voice-owned arpeggiator; revisions and Apply/Revert follow sound edits.
// Legacy VOICE names retain wire IDs; revision and config are Track-performance owned.
enum VoiceArpOp : uint8_t { VOICE_ARP_GET, VOICE_ARP_SET };
struct VoiceArpOpMessage {
    uint32_t request_id = 0, revision = 0;
    uint8_t track = 0, op = VOICE_ARP_GET;
    Arp::Config value;
} __attribute__((packed));
struct VoiceArpSyncMessage {
    uint32_t request_id = 0, completed_request_id = 0, revision = 0;
    uint8_t track = 0, valid = 0, busy = 0, error = 0;
    Arp::Config value;
} __attribute__((packed));
static_assert(sizeof(VoiceArpOpMessage) == 18);
static_assert(sizeof(VoiceArpSyncMessage) == 24);
inline bool IsValidVoiceArpOp(const VoiceArpOpMessage& m) {
    return m.request_id && m.track < 16 && m.op <= VOICE_ARP_SET &&
           (m.op == VOICE_ARP_GET || (m.revision && Arp::Valid(m.value)));
}

// Two per-voice LFOs; append-only sync identities are in audio/lfo_config.hpp.
// Pitch follow applies to Hz mode: one octave of rate per octave above C4.
// Runtime Hz clamps to 0.01..100; the storage domain retains 0..1000.
static constexpr uint8_t VOICE_LFO_COUNT = 2;
struct VoiceLfoSettings {
    uint8_t wave = 0, sync_div = 0, retrigger = 1, pitch_follow = 0;
    float rate_hz = 1.0f, delay_s = 0.0f, fade_s = 0.0f;
} __attribute__((packed));
enum VoiceLfoOp : uint8_t { VOICE_LFO_GET = 0, VOICE_LFO_SET = 1 };
struct VoiceLfoOpMessage {
    uint32_t request_id = 0, revision = 0, voice_id = 0;
    uint8_t voice = 0, index = 0, op = VOICE_LFO_GET;
    VoiceLfoSettings value;
} __attribute__((packed));
struct VoiceLfoSyncMessage {
    uint32_t request_id = 0, completed_request_id = 0, revision = 0, voice_id = 0;
    uint8_t voice = 0, valid = 0, busy = 0, error = 0;
    VoiceLfoSettings values[VOICE_LFO_COUNT];
} __attribute__((packed));
static_assert(sizeof(VoiceLfoSettings) == 16, "LFO settings wire size");
static_assert(sizeof(VoiceLfoOpMessage) == 31, "LFO operation wire size");
static_assert(sizeof(VoiceLfoSyncMessage) == 52, "LFO snapshot wire size");
inline bool IsValidVoiceLfoSettings(const VoiceLfoSettings& s) {
    return s.wave <= 4 && LfoControl::ValidDivision(s.sync_div) && s.retrigger <= 1 &&
           s.pitch_follow <= 1 && s.rate_hz >= 0 && s.rate_hz <= 1000 && s.delay_s >= 0 &&
           s.delay_s <= 600 && s.fade_s >= 0 && s.fade_s <= 600;
}
inline bool IsValidVoiceLfoOp(const VoiceLfoOpMessage& m) {
    return m.request_id && IsValidVoiceAddress(m.voice, m.voice_id) && m.index < VOICE_LFO_COUNT &&
           m.op <= VOICE_LFO_SET &&
           (m.op == VOICE_LFO_GET || (m.revision && IsValidVoiceLfoSettings(m.value)));
}

// Voice-owned modulators. Edits carry one typed envelope or route;
// replies carry a complete snapshot. Sources 15/16 append Env 1/3 without
// moving the existing Env 2 (3), global LFOs (4/5) or reserved source ids.
static constexpr uint8_t VOICE_ENV_COUNT = 3;
static constexpr uint8_t VOICE_MOD_SLOT_COUNT = 8;
static constexpr uint8_t VOICE_MOD_SOURCE_COUNT = 18;
static constexpr uint8_t VOICE_MOD_RESONANCE = 5;
static constexpr uint8_t VOICE_MOD_OSC1_PITCH = 6;
// Ids 7 and 8 (Osc 2 pitch, Osc mix) are retired; the ids below keep their values.
static constexpr uint8_t VOICE_MOD_LFO1_RATE = 9;
static constexpr uint8_t VOICE_MOD_LFO2_RATE = 10;
static constexpr uint8_t VOICE_MOD_DEST_COUNT = 11;
struct VoiceEnvelopeSettings {
    float attack_s = 0.001f, decay_s = 0.05f, sustain = 0.8f, release_s = 0.1f;
} __attribute__((packed));
struct VoiceModSlotSettings {
    uint8_t source = 0, destination = 0;
    int16_t depth = 0;
    uint8_t curve = 0, flags = 0;
} __attribute__((packed));
enum VoiceModOp : uint8_t { VOICE_MOD_GET = 0, VOICE_MOD_SET_ENV = 1, VOICE_MOD_SET_SLOT = 2 };
struct VoiceModOpMessage {
    uint32_t request_id = 0, revision = 0, voice_id = 0;
    uint8_t voice = 0, index = 0, op = VOICE_MOD_GET;
    VoiceEnvelopeSettings envelope;
    VoiceModSlotSettings slot;
} __attribute__((packed));
struct VoiceModSyncMessage {
    uint32_t request_id = 0, completed_request_id = 0, revision = 0, voice_id = 0;
    uint8_t voice = 0, valid = 0, busy = 0, error = 0;
    VoiceEnvelopeSettings envelopes[VOICE_ENV_COUNT];
    VoiceModSlotSettings slots[VOICE_MOD_SLOT_COUNT];
} __attribute__((packed));
static_assert(sizeof(VoiceModOpMessage) == 37, "modulator request wire size");
static_assert(sizeof(VoiceModSyncMessage) == 116, "modulator snapshot wire size");
inline bool IsValidVoiceEnvelope(const VoiceEnvelopeSettings& e) {
    return e.attack_s >= 0 && e.attack_s <= 600 && e.decay_s >= 0 && e.decay_s <= 600 &&
           e.sustain >= 0 && e.sustain <= 1 && e.release_s >= 0 && e.release_s <= 600;
}
inline bool IsValidVoiceModDestination(uint8_t destination) {
    return destination < VOICE_MOD_DEST_COUNT && destination != 7 && destination != 8;
}
inline bool IsValidVoiceModSlot(const VoiceModSlotSettings& s) {
    return s.source < VOICE_MOD_SOURCE_COUNT && IsValidVoiceModDestination(s.destination) &&
           s.depth >= -32767 && s.curve <= 2 && !(s.flags & ~uint8_t{1});
}
inline bool IsValidVoiceModOp(const VoiceModOpMessage& m) {
    if (!m.request_id || !IsValidVoiceAddress(m.voice, m.voice_id) || m.op > VOICE_MOD_SET_SLOT)
        return false;
    if (m.op == VOICE_MOD_GET)
        return true;
    if (!m.revision)
        return false;
    return m.op == VOICE_MOD_SET_ENV
               ? m.index < VOICE_ENV_COUNT && IsValidVoiceEnvelope(m.envelope)
               : m.index < VOICE_MOD_SLOT_COUNT && IsValidVoiceModSlot(m.slot);
}

// Policy settings use the Voice edit revision and sound undo point.
// Track overrides have an independent undo point; GET never mutates either.
// ALLOC_SOUND addresses a Voice (voice slot + voice_id; track must be 0);
// ALLOC_TRACK addresses a Track (voice and voice_id must be 0).
enum AllocationOp : uint8_t { ALLOC_GET, ALLOC_SET, ALLOC_APPLY, ALLOC_REVERT };
enum AllocationScope : uint8_t { ALLOC_SOUND, ALLOC_TRACK };
struct AllocationOpMessage {
    uint32_t request_id = 0, revision = 0, voice_id = 0;
    uint8_t track = 0, op = ALLOC_GET, scope = ALLOC_SOUND, inherit = 0;
    Allocation::Policy policy;
    uint8_t voice = 0;  // Sound scope: Voice Pool slot; 0 for Track scope
} __attribute__((packed));
struct AllocationSyncMessage {
    uint32_t request_id = 0, completed_request_id = 0, revision = 0, voice_id = 0;
    uint8_t track = 0, valid = 0, busy = 0, error = 0;
    uint8_t scope = ALLOC_SOUND, dirty = 0, inherited = 1, loaded = 0;
    Allocation::Policy sound, track_policy;
    uint8_t voice = 0;
} __attribute__((packed));
static_assert(sizeof(AllocationOpMessage) == 20, "Allocation operation wire size");
static_assert(sizeof(AllocationSyncMessage) == 31, "Allocation snapshot wire size");
// The address half of both messages: a Voice for the Sound scope, a Track for the Track scope.
inline bool IsValidAllocationAddress(uint8_t scope, uint8_t track, uint8_t voice, uint32_t id) {
    return scope == ALLOC_SOUND ? !track && IsValidVoiceAddress(voice, id)
                                : track < 16 && !voice && !id;
}
inline bool IsValidAllocationOp(const AllocationOpMessage& m) {
    return m.request_id && m.op <= ALLOC_REVERT && m.scope <= ALLOC_TRACK && m.inherit <= 1 &&
           (m.scope == ALLOC_TRACK || !m.inherit) &&
           IsValidAllocationAddress(m.scope, m.track, m.voice, m.voice_id) &&
           Allocation::Valid(m.policy) && (m.op == ALLOC_GET || m.revision);
}
inline bool IsValidAllocationSync(const AllocationSyncMessage& m) {
    return m.request_id && m.scope <= ALLOC_TRACK && m.valid <= 1 && m.busy <= 1 && m.dirty <= 1 &&
           m.inherited <= 1 && m.loaded <= 1 &&
           IsValidAllocationAddress(m.scope, m.track, m.voice, m.voice_id) &&
           Allocation::Valid(m.sound) && Allocation::Valid(m.track_policy);
}

// Voice sound edits retain a backend undo point. 0x80/81 extend the
// exhausted Voice block; recording/mix and offline-render ids stay separate.
enum VoiceEditOp : uint8_t {
    VOICE_EDIT_GET = 0,
    VOICE_EDIT_APPLY = 1,
    VOICE_EDIT_REVERT = 2,
    VOICE_EDIT_FILTER = 3,
    VOICE_EDIT_AMP = 4,
    VOICE_EDIT_FILTER_SETTINGS = 5  // cutoff/resonance plus filter_type/topology
};
enum VoiceFilterType : uint8_t {
    VOICE_FILTER_LP = 0,
    VOICE_FILTER_HP = 1,
    VOICE_FILTER_BP = 2,
    VOICE_FILTER_NOTCH = 3
};
// Which per-voice filter implementation renders the mode above. Owned by the
// Voice exactly like the mode; zones never override it. SVF is the
// first-party 12/24 dB TPT state-variable filter; LADDER the first-party
// zero-delay-feedback 4-pole Moog ladder (Daisy: audio/voice_filter.hpp).
// Values 2 and 3 carried two Huovilainen ladders for one day (2026-09-14)
// and are retired, not reused; new values append at 4.
enum VoiceFilterTopology : uint8_t {
    VOICE_FILTER_TOPOLOGY_SVF = 0,
    VOICE_FILTER_TOPOLOGY_LADDER = 1
};
static constexpr uint8_t VOICE_FILTER_TOPOLOGY_COUNT = 2;
// Slope of the Voice's filter, applied by whichever topology renders
// it (SVF: one or two TPT stages; ladder: the 12 or 24 dB tap).
enum VoiceFilterSlope : uint8_t { VOICE_FILTER_SLOPE_12 = 0, VOICE_FILTER_SLOPE_24 = 1 };
struct VoiceSoundSettings {
    float cutoff_hz = 20000, resonance = 0, gain = 1, pan = .5f;
} __attribute__((packed));
struct VoiceEditOpMessage {
    uint32_t request_id = 0, revision = 0, voice_id = 0;
    uint8_t voice = 0, op = VOICE_EDIT_GET;  // `voice`: Voice Pool slot
    // These four are carried only by VOICE_EDIT_FILTER_SETTINGS; zero for
    // every other op, so a legacy filter edit preserves them.
    uint8_t filter_type = VOICE_FILTER_LP, filter_topology = VOICE_FILTER_TOPOLOGY_SVF;
    VoiceSoundSettings sound;
    uint8_t filter_slope = VOICE_FILTER_SLOPE_12;
    uint8_t reserved[3] = {};
    float filter_drive = 0;  // 0..1: SVF soft-clip amount, ladder input drive
    VoiceEditOpMessage() {}
    VoiceEditOpMessage(uint32_t id,
                       uint32_t rev,
                       uint8_t target,
                       uint8_t operation,
                       const VoiceSoundSettings& value)
        : request_id(id), revision(rev), voice(target), op(operation), sound(value) {}
} __attribute__((packed));
struct VoiceEditSyncMessage {
    uint32_t request_id = 0, completed_request_id = 0, revision = 0, voice_id = 0;
    uint8_t voice = 0, valid = 0, busy = 0, error = 0;
    uint8_t dirty = 0, filter_type = VOICE_FILTER_LP;
    uint8_t filter_topology = VOICE_FILTER_TOPOLOGY_SVF, reserved = 0;
    VoiceSoundSettings sound;
    uint8_t filter_slope = VOICE_FILTER_SLOPE_12;
    uint8_t reserved_tail[3] = {};
    float filter_drive = 0;
    VoiceEditSyncMessage() {}
    VoiceEditSyncMessage(uint32_t id,
                         uint32_t completed,
                         uint32_t rev,
                         uint8_t target,
                         uint8_t loaded,
                         uint8_t loading,
                         uint8_t failure,
                         uint8_t edited,
                         const VoiceSoundSettings& value)
        : request_id(id),
          completed_request_id(completed),
          revision(rev),
          voice(target),
          valid(loaded),
          busy(loading),
          error(failure),
          dirty(edited),
          sound(value) {}
} __attribute__((packed));
static_assert(sizeof(VoiceEditOpMessage) == 40, "Voice edit operation wire size");
static_assert(sizeof(VoiceEditSyncMessage) == 48, "Voice edit snapshot wire size");
inline bool IsValidVoiceFilterDrive(float drive) {
    return drive >= 0 && drive <= 1;  // rejects NaN by comparison
}
inline bool IsValidVoiceSound(const VoiceSoundSettings& s) {
    return s.cutoff_hz >= 0 && s.cutoff_hz <= 96000 && s.resonance >= 0 && s.resonance <= 1 &&
           s.gain >= 0 && s.gain <= 64 && s.pan >= 0 && s.pan <= 1;
}
inline bool IsValidVoiceEditOp(const VoiceEditOpMessage& m) {
    if (!m.request_id || !IsValidVoiceAddress(m.voice, m.voice_id) ||
        m.op > VOICE_EDIT_FILTER_SETTINGS || m.reserved[0] || m.reserved[1] || m.reserved[2] ||
        (m.op == VOICE_EDIT_FILTER_SETTINGS
             ? m.filter_type > VOICE_FILTER_NOTCH ||
                   m.filter_topology >= VOICE_FILTER_TOPOLOGY_COUNT ||
                   m.filter_slope > VOICE_FILTER_SLOPE_24 ||
                   !IsValidVoiceFilterDrive(m.filter_drive)
             : m.filter_type != 0 || m.filter_topology != 0 || m.filter_slope != 0 ||
                   m.filter_drive != 0))
        return false;
    if (m.op == VOICE_EDIT_GET)
        return true;
    if (!m.revision)
        return false;
    if (m.op == VOICE_EDIT_FILTER || m.op == VOICE_EDIT_FILTER_SETTINGS)
        return m.sound.cutoff_hz >= 0 && m.sound.cutoff_hz <= 96000 && m.sound.resonance >= 0 &&
               m.sound.resonance <= 1;
    if (m.op == VOICE_EDIT_AMP)
        return m.sound.gain >= 0 && m.sound.gain <= 64 && m.sound.pan >= 0 && m.sound.pan <= 1;
    return true;
}

// Key Map edits target stable slots, never a packed/sorted view. Revisions
// invalidate stale edits after replacement even when a sample id is reused.
static constexpr uint8_t VOICE_KEY_ZONE_COUNT = 32;
enum VoiceKeyMapOp : uint8_t {
    KEY_MAP_GET = 0,
    KEY_MAP_SET_RANGE = 1,
    KEY_MAP_ASSIGN = 2,
    KEY_MAP_ASSIGN_RANGE = 3,  // assign sample and explicit range in one publication
};
struct VoiceKeyZone {
    uint16_t sample_id = 0;
    uint8_t key_lo = 0, key_hi = 127, vel_lo = 1, vel_hi = 127, root_note = 60;
} __attribute__((packed));
struct VoiceKeyMapOpMessage {
    uint32_t request_id = 0, revision = 0, voice_id = 0;
    uint8_t voice = 0, zone = 0, op = KEY_MAP_GET;  // `voice`: Voice Pool slot
    uint16_t expected_sample = 0;
    VoiceKeyZone value{};
} __attribute__((packed));
struct VoiceKeyMapSyncMessage {
    uint32_t request_id = 0, completed_request_id = 0, revision = 0, voice_id = 0;
    uint8_t voice = 0, loaded = 0, mode = 0, busy = 0, error = 0;
    char name[VOICE_NAME_BYTES]{};
    VoiceKeyZone zones[VOICE_KEY_ZONE_COUNT]{};
} __attribute__((packed));
static_assert(sizeof(VoiceKeyZone) == 7, "key zone wire size");
static_assert(sizeof(VoiceKeyMapOpMessage) == 24, "key map request wire size");
static_assert(sizeof(VoiceKeyMapSyncMessage) == 269, "key map snapshot wire size");
inline bool IsValidKeyZoneRange(const VoiceKeyZone& z) {
    return z.key_lo <= z.key_hi && z.key_hi <= 127 && z.vel_lo >= 1 && z.vel_lo <= z.vel_hi &&
           z.vel_hi <= 127 && z.root_note <= 127;
}
inline bool IsValidKeyMapOp(const VoiceKeyMapOpMessage& m) {
    if (!m.request_id || !IsValidVoiceAddress(m.voice, m.voice_id) ||
        m.zone >= VOICE_KEY_ZONE_COUNT || m.op > KEY_MAP_ASSIGN_RANGE)
        return false;
    if (m.op == KEY_MAP_GET)
        return true;
    if (!m.revision)
        return false;
    if (m.op == KEY_MAP_ASSIGN_RANGE)
        return m.value.sample_id && IsValidKeyZoneRange(m.value);
    return m.op == KEY_MAP_ASSIGN || (m.expected_sample && m.value.sample_id == m.expected_sample &&
                                      IsValidKeyZoneRange(m.value));
}

// Per-pad sound edits target a populated fixed drum pad. sample_id guards
// mutations against a stale selection; GET ignores it. All fields are LE.
enum VoicePadSoundOp : uint8_t {
    PAD_SOUND_GET = 0,
    PAD_SOUND_INHERIT = 1,
    PAD_SOUND_CUTOFF = 2,   // Hz, 20..20000
    PAD_SOUND_ATTACK = 3,   // milliseconds, 0..10000
    PAD_SOUND_DECAY = 4,    // milliseconds, 0..10000
    PAD_SOUND_SUSTAIN = 5,  // thousandths, 0..1000
    // Allocation settings are stored on the zone and are not sound overrides:
    // they neither set nor clear the own-envelope flag, and INHERIT keeps them.
    PAD_SOUND_LIMIT = 6,    // note groups for this pad, 0 = Inherit (no cap), 1..8
    PAD_SOUND_STEAL = 7,    // steal group, 0 = the pad alone, 1..8
    PAD_SOUND_PROTECT = 8,  // 0 or 1: never a victim of other pads or Tracks
};
static constexpr uint8_t PAD_ALLOC_GROUP_MAX = 8;  // limit and steal group ceiling
// `voice` is the Voice Pool slot and `voice_id` its boot-scoped id (protocol 24);
// `revision` is the expected Voice revision for every mutation (GET ignores it).
struct VoicePadSoundOpMessage {
    uint32_t request_id = 0;
    uint32_t revision = 0;
    uint32_t voice_id = 0;
    uint8_t voice = 0;
    uint8_t pad = 0;
    uint8_t op = PAD_SOUND_GET;
    uint8_t reserved = 0;
    uint16_t sample_id = 0;
    uint16_t value = 0;
    VoicePadSoundOpMessage() = default;
    VoicePadSoundOpMessage(uint32_t id,
                           uint8_t voice_,
                           uint32_t voice_id_,
                           uint32_t revision_,
                           uint8_t pad_,
                           uint8_t op_,
                           uint16_t sample,
                           uint16_t value_)
        : request_id(id),
          revision(revision_),
          voice_id(voice_id_),
          voice(voice_),
          pad(pad_),
          op(op_),
          sample_id(sample),
          value(value_) {}
} __attribute__((packed));
struct VoicePadSoundSyncMessage {
    uint32_t request_id = 0;
    uint32_t completed_request_id = 0;
    uint32_t revision = 0;
    uint32_t voice_id = 0;
    uint8_t voice = 0;
    uint8_t pad = 0;
    uint8_t valid = 0;  // populated, editable drum pad
    uint8_t busy = 0;
    uint8_t error = 0;  // VoiceError
    uint8_t own = 0;    // cutoff and amp envelope override Voice defaults
    uint16_t sample_id = 0;
    uint16_t cutoff_hz = 20000;
    uint16_t attack_ms = 1;
    uint16_t decay_ms = 50;
    uint16_t sustain = 800;
    uint8_t pad_limit = 0;    // 0 = Inherit (no pad cap), 1..8
    uint8_t steal_group = 0;  // 0 = the pad alone, 1..8
    uint8_t protect = 0;      // 0 or 1
    VoicePadSoundSyncMessage() = default;
    VoicePadSoundSyncMessage(uint32_t id,
                             uint32_t completed,
                             uint8_t voice_,
                             uint32_t voice_id_,
                             uint32_t revision_,
                             uint8_t pad_,
                             uint8_t valid_,
                             uint8_t busy_,
                             uint8_t error_,
                             uint8_t own_,
                             uint16_t sample,
                             uint16_t cutoff,
                             uint16_t attack,
                             uint16_t decay,
                             uint16_t sustain_,
                             uint8_t limit = 0,
                             uint8_t steal = 0,
                             uint8_t protect_ = 0)
        : request_id(id),
          completed_request_id(completed),
          revision(revision_),
          voice_id(voice_id_),
          voice(voice_),
          pad(pad_),
          valid(valid_),
          busy(busy_),
          error(error_),
          own(own_),
          sample_id(sample),
          cutoff_hz(cutoff),
          attack_ms(attack),
          decay_ms(decay),
          sustain(sustain_),
          pad_limit(limit),
          steal_group(steal),
          protect(protect_) {}
} __attribute__((packed));
static_assert(sizeof(VoicePadSoundOpMessage) == 20, "pad sound request wire size");
static_assert(sizeof(VoicePadSoundSyncMessage) == 35, "pad sound reply wire size");
inline bool IsValidPadSoundOp(const VoicePadSoundOpMessage& m) {
    if (!m.request_id || !IsValidVoiceAddress(m.voice, m.voice_id) || m.pad >= VOICE_PAD_COUNT ||
        m.reserved || m.op > PAD_SOUND_PROTECT)
        return false;
    if (m.op == PAD_SOUND_GET)
        return true;
    if (!m.revision || !m.sample_id)
        return false;
    if (m.op == PAD_SOUND_INHERIT)
        return m.value == 0;
    if (m.op == PAD_SOUND_CUTOFF)
        return m.value >= 20 && m.value <= 20000;
    if (m.op == PAD_SOUND_LIMIT || m.op == PAD_SOUND_STEAL)
        return m.value <= PAD_ALLOC_GROUP_MAX;
    if (m.op == PAD_SOUND_PROTECT)
        return m.value <= 1;
    return m.value <= (m.op == PAD_SOUND_SUSTAIN ? 1000 : 10000);
}

inline bool IsValidVoiceName(const char* name) {
    if (!name || !name[0] || name[0] == ' ')
        return false;
    for (size_t i = 0; i < VOICE_NAME_BYTES; ++i) {
        const char c = name[i];
        if (!c)
            return i > 0 && name[i - 1] != ' ';
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == ' ' || c == '-' || c == '_'))
            return false;
    }
    return false;
}

// ---- Voice Pool slots (architecture.md §5.3) ----
// The Pool's 128 numbered slots are the user-visible address of working
// sounds. The Pool view reads them a page of 16 at a time. Every command names
// the sound it expects at a slot by boot-scoped id and revision, so a stale
// view is refused instead of acting on whatever now occupies that slot.
constexpr uint8_t POOL_PAGE_SLOTS = 16;
constexpr uint8_t POOL_PAGES = 8;
constexpr uint8_t POOL_FIRST_FREE = 0xFF;  // PoolOpMessage::dest: lowest empty slot
struct PoolPageReqMessage {
    uint32_t request_id = 0;
    uint8_t page = 0;  // slots page*16 .. page*16+15
    uint8_t reserved[3]{};
} __attribute__((packed));
static_assert(sizeof(PoolPageReqMessage) == 8, "Pool page request wire size");
inline bool IsValidPoolPageReq(const PoolPageReqMessage& m) {
    return m.request_id && m.page < POOL_PAGES && !m.reserved[0] && !m.reserved[1] &&
           !m.reserved[2];
}
enum PoolSoundMode : uint8_t { POOL_MODE_KEYS = 0, POOL_MODE_KIT = 1 };
// One slot. id 0 is an empty slot and every other field is then zero.
struct PoolPageEntry {
    uint32_t id = 0;
    uint32_t revision = 0;
    uint16_t tracks = 0;  // bit t: Track t plays this sound
    uint8_t mode = 0;     // PoolSoundMode
    uint8_t zones = 0;    // zones in use
    char name[24]{};
} __attribute__((packed));
static_assert(sizeof(PoolPageEntry) == 36, "Pool page entry wire size");
// `generation` digests every slot's identity and revision and every Track's
// sound: equal generations mean cached pages are still current. `count` is
// the number of occupied slots in the whole Pool.
struct PoolPageMessage {
    uint32_t request_id = 0;
    uint32_t generation = 0;
    uint8_t page = 0;
    uint8_t count = 0;
    uint8_t reserved[2]{};
    PoolPageEntry entries[POOL_PAGE_SLOTS];
} __attribute__((packed));
static_assert(sizeof(PoolPageMessage) == 588, "Pool page wire size");
inline bool IsValidPoolPage(const PoolPageMessage& m) {
    if (!m.request_id || m.page >= POOL_PAGES || m.count > POOL_PAGES * POOL_PAGE_SLOTS ||
        m.reserved[0] || m.reserved[1])
        return false;
    for (const auto& e: m.entries) {
        if (!std::memchr(e.name, 0, sizeof(e.name)) || e.mode > POOL_MODE_KIT || e.zones > 64)
            return false;
        if (!e.id && (e.revision || e.tracks || e.mode || e.zones || e.name[0]))
            return false;
    }
    return true;
}
enum PoolOpCode : uint8_t {
    POOL_ASSIGN = 1,  // retired in protocol 21: a Voice reaches a Track only through a Preset
    POOL_UNASSIGN,    // retired in protocol 21 (ids reserved; the backend rejects both)
    POOL_DUPLICATE,   // copy of `slot` named `name` at `dest`; replaces an occupied dest
    POOL_MOVE,        // `slot` moves to `dest`; swaps with an occupied dest
    POOL_RENAME,      // the sound at `slot` becomes `name`
    POOL_REMOVE,      // removes the sound at `slot`; Tracks playing it become empty
    POOL_NEW,         // new empty `mode` sound named `name` at an empty `dest`
};
enum PoolOpFlags : uint8_t {
    // Required by Remove, by Assign over a Track playing another sound and by
    // Duplicate over an occupied dest; the UI asks first (rule §1.3).
    POOL_CONFIRM = 1u << 0,
};
enum PoolError : uint8_t {
    POOL_OK = 0,
    POOL_BUSY,              // a Bank, Project, card, load or edit job owns the Pool
    POOL_STALE,             // a named sound or slot no longer matches
    POOL_EMPTY_SLOT,        // `slot` holds no sound
    POOL_FULL,              // no empty slot for Duplicate/New
    POOL_CONFIRM_REQUIRED,  // the command replaces or removes something
    POOL_AUDIO_BUSY,        // a Track did not stop; nothing changed
    POOL_NO_MEMORY,         // no SDRAM: the Pool does not exist on this boot
};
// `id`/`revision` name the sound at `slot` (zero for New). `dest_id` names
// what the command expects at its destination: the sound now at `dest`
// (Duplicate, Move, New), or the Track's current sound (Assign); 0 = empty.
// Fields a command does not use must be zero.
struct PoolOpMessage {
    uint32_t request_id = 0;
    uint32_t id = 0;
    uint32_t revision = 0;
    uint32_t dest_id = 0;
    uint8_t op = 0;     // PoolOpCode
    uint8_t slot = 0;   // source Pool slot 0..127
    uint8_t dest = 0;   // destination Pool slot, or POOL_FIRST_FREE
    uint8_t track = 0;  // Assign/Unassign: Track 0..15
    uint8_t flags = 0;  // PoolOpFlags
    uint8_t mode = 0;   // New: PoolSoundMode
    uint8_t reserved[2]{};
    char name[24]{};
} __attribute__((packed));
static_assert(sizeof(PoolOpMessage) == 48, "Pool op wire size");
inline bool IsValidPoolOp(const PoolOpMessage& m) {
    if (!m.request_id || m.op < POOL_ASSIGN || m.op > POOL_NEW || (m.flags & ~POOL_CONFIRM) ||
        m.reserved[0] || m.reserved[1] || !std::memchr(m.name, 0, sizeof(m.name)))
        return false;
    const bool named = IsValidVoiceName(m.name);
    const bool unnamed = !m.name[0];
    const bool source = m.slot < 128 && m.id && m.revision;
    const bool any_dest = m.dest < 128 || (m.dest == POOL_FIRST_FREE && !m.dest_id);
    switch (m.op) {
        case POOL_ASSIGN:
        case POOL_UNASSIGN:
            return false;  // retired: PresetOp New/Assign bind Tracks (protocol 21)
        case POOL_DUPLICATE:
            return source && any_dest && m.dest != m.slot && !m.track && !m.mode && named;
        case POOL_MOVE:
            return source && m.dest < 128 && m.dest != m.slot && !m.track && !m.mode && unnamed;
        case POOL_RENAME:
            return source && !m.dest && !m.dest_id && !m.track && !m.mode && named;
        case POOL_REMOVE:
            return source && !m.dest && !m.dest_id && !m.track && !m.mode && unnamed;
        default:  // POOL_NEW
            return !m.slot && !m.id && !m.revision && !m.dest_id && any_dest && !m.track &&
                   m.mode <= POOL_MODE_KIT && named;
    }
}
// Retained outcome of the last accepted command; a repeated request_id is
// answered from it, never run again. `id`/`slot` locate the resulting sound
// (the copy or the new sound for Duplicate/New; 0/0xFF after Remove).
// `tracks` lists the Tracks whose sound changed.
struct PoolStatusMessage {
    uint32_t request_id = 0;
    uint32_t id = 0;
    uint32_t generation = 0;
    uint8_t op = 0;
    uint8_t error = 0;  // PoolError
    uint8_t slot = 0xFF;
    uint8_t reserved = 0;
    uint16_t tracks = 0;
    uint8_t reserved2[2]{};
} __attribute__((packed));
static_assert(sizeof(PoolStatusMessage) == 20, "Pool status wire size");
inline bool IsValidPoolStatus(const PoolStatusMessage& m) {
    return m.request_id && m.op >= POOL_ASSIGN && m.op <= POOL_NEW && m.error <= POOL_NO_MEMORY &&
           (m.slot < 128 || m.slot == 0xFF) && !m.reserved && !m.reserved2[0] && !m.reserved2[1];
}

// ---- Preset Pool slots (Voice/Preset roadmap Stage 6a) ----
// 128 numbered slots like the Voice Pool; Program Change n selects slot n+1.
// A Preset names Voices by Voice Pool slot. Every command names the Preset it
// expects at a slot by boot-scoped id and revision, so a stale view is refused.
constexpr uint8_t PRESET_PAGE_SLOTS = 16;
constexpr uint8_t PRESET_PAGES = 8;
constexpr uint8_t PRESET_FIRST_FREE = 0xFF;  // PresetOpMessage::dest: lowest empty slot
constexpr uint8_t PRESET_NONE = 0xFF;        // no Track / no Voice / no Preset slot
constexpr size_t PRESET_NAME_BYTES = kPresetNameBytes;
static_assert(PRESET_NAME_BYTES == VOICE_NAME_BYTES, "Preset names share the Voice charset/size");
enum PresetTypeWire : uint8_t { PRESET_TYPE_MELODIC = 0, PRESET_TYPE_DRUM = 1 };
struct PresetPageReqMessage {
    uint32_t request_id = 0;
    uint8_t page = 0;  // slots page*16 .. page*16+15
    uint8_t reserved[3]{};
} __attribute__((packed));
static_assert(sizeof(PresetPageReqMessage) == 8, "Preset page request wire size");
inline bool IsValidPresetPageReq(const PresetPageReqMessage& m) {
    return m.request_id && m.page < PRESET_PAGES && !m.reserved[0] && !m.reserved[1] &&
           !m.reserved[2];
}
// One slot. id 0 is an empty slot and every other field is then zero.
struct PresetPageEntry {
    uint32_t id = 0;
    uint32_t revision = 0;
    uint16_t tracks = 0;  // bit t: Track t plays this Preset
    uint8_t type = 0;     // PresetTypeWire
    uint8_t refs = 0;     // Voice references in use
    char name[PRESET_NAME_BYTES]{};
} __attribute__((packed));
static_assert(sizeof(PresetPageEntry) == 36, "Preset page entry wire size");
// `generation` digests every slot's identity and revision and every Track's
// Preset: equal generations mean cached pages are still current.
struct PresetPageMessage {
    uint32_t request_id = 0;
    uint32_t generation = 0;
    uint8_t page = 0;
    uint8_t count = 0;  // occupied slots in the whole pool
    uint8_t reserved[2]{};
    PresetPageEntry entries[PRESET_PAGE_SLOTS];
} __attribute__((packed));
static_assert(sizeof(PresetPageMessage) == 588, "Preset page wire size");
inline bool IsValidPresetPage(const PresetPageMessage& m) {
    if (!m.request_id || m.page >= PRESET_PAGES || m.count > PRESET_PAGES * PRESET_PAGE_SLOTS ||
        m.reserved[0] || m.reserved[1])
        return false;
    for (const auto& e: m.entries) {
        if (!std::memchr(e.name, 0, sizeof(e.name)) || e.type > PRESET_TYPE_DRUM ||
            e.refs > kMaxPresetRefs)
            return false;
        if (!e.id && (e.revision || e.tracks || e.type || e.refs || e.name[0]))
            return false;
    }
    return true;
}
enum PresetOpCode : uint8_t {
    PRESET_ASSIGN = 1,  // Track `track` plays the Preset at `slot`; track_id is its current one
    PRESET_UNASSIGN,    // Track `track` stops playing the Preset at `slot`
    PRESET_DUPLICATE,   // copy of `slot` named `name` at `dest`; replaces an occupied dest
    PRESET_RENAME,      // the Preset at `slot` becomes `name`
    PRESET_REMOVE,      // removes the Preset at `slot`; Tracks playing it become empty
    PRESET_NEW,         // new Preset named `name` at an empty `dest`
};
enum PresetOpFlags : uint8_t {
    // Required by Remove, by Assign (or New with a Track) over a Track playing
    // another Preset and by Duplicate over an occupied dest; the UI asks first.
    PRESET_CONFIRM = 1u << 0,
};
enum PresetError : uint8_t {
    PRESET_OK = 0,
    PRESET_BUSY,              // a Bank, Project, card, load or edit job owns the pools
    PRESET_STALE,             // a named Preset, slot or Track Preset no longer matches
    PRESET_EMPTY_SLOT,        // `slot` holds no Preset
    PRESET_FULL,              // no empty slot for Duplicate/New
    PRESET_CONFIRM_REQUIRED,  // the command replaces or removes something
    PRESET_AUDIO_BUSY,        // a Track did not stop; nothing changed
    PRESET_NO_MEMORY,         // no SDRAM: the pools do not exist on this boot
    PRESET_TOO_MANY_KEYS,     // the flattened Voice zones exceed kMaxPresetKeys
    PRESET_BAD_REF,           // a ref names an empty Voice slot, a full stack or a bad row
};
// New: `voice` != PRESET_NONE builds a one-ref Preset from that Voice (type from
// the Voice's mode, full key and velocity range, unity gain; an empty `name`
// names it after the Voice), otherwise an empty Preset of `type`. `track` !=
// PRESET_NONE also binds that Track (track_id is the Preset it must still be
// playing; 0 = empty); a Voice bound this way is the Stage 6a bridge's Preset
// (kPresetFlagBridge). Unused fields must be zero.
struct PresetOpMessage {
    uint32_t request_id = 0;
    uint32_t id = 0;
    uint32_t revision = 0;
    uint32_t dest_id = 0;   // what the command expects at `dest` (0 = empty)
    uint32_t track_id = 0;  // what the named Track must be playing now (0 = empty)
    uint8_t op = 0;         // PresetOpCode
    uint8_t slot = 0;       // source Preset slot 0..127
    uint8_t dest = 0;       // destination slot, or PRESET_FIRST_FREE
    uint8_t track = 0;      // Assign/Unassign/New: Track 0..15, or PRESET_NONE for New
    uint8_t flags = 0;      // PresetOpFlags
    uint8_t voice = 0;      // New: Voice Pool slot, or PRESET_NONE
    uint8_t type = 0;       // New: PresetTypeWire when no voice
    uint8_t reserved = 0;
    char name[PRESET_NAME_BYTES]{};
} __attribute__((packed));
static_assert(sizeof(PresetOpMessage) == 52, "Preset op wire size");
inline bool IsValidPresetName(const char* name) {
    return IsValidVoiceName(name);
}
inline bool IsValidPresetOp(const PresetOpMessage& m) {
    if (!m.request_id || m.op < PRESET_ASSIGN || m.op > PRESET_NEW || (m.flags & ~PRESET_CONFIRM) ||
        m.reserved || !std::memchr(m.name, 0, sizeof(m.name)))
        return false;
    const bool named = IsValidPresetName(m.name);
    const bool unnamed = !m.name[0];
    const bool source = m.slot < 128 && m.id && m.revision;
    const bool any_dest = m.dest < 128 || (m.dest == PRESET_FIRST_FREE && !m.dest_id);
    const bool no_new = m.voice == 0 && m.type == 0;
    switch (m.op) {
        case PRESET_ASSIGN:
            return source && m.track < 16 && !m.dest && !m.dest_id && no_new && unnamed;
        case PRESET_UNASSIGN:
            return source && m.track < 16 && !m.dest && !m.dest_id && !m.track_id && no_new &&
                   unnamed;
        case PRESET_DUPLICATE:
            return source && any_dest && m.dest != m.slot && !m.track && !m.track_id && no_new &&
                   named;
        case PRESET_RENAME:
            return source && !m.dest && !m.dest_id && !m.track && !m.track_id && no_new && named;
        case PRESET_REMOVE:
            return source && !m.dest && !m.dest_id && !m.track && !m.track_id && no_new && unnamed;
        default:  // PRESET_NEW
            return !m.slot && !m.id && !m.revision && !m.dest_id && any_dest &&
                   (m.track < 16 || m.track == PRESET_NONE) &&
                   (m.track != PRESET_NONE || !m.track_id) &&
                   (m.voice < kVoicePoolCapacity || m.voice == PRESET_NONE) &&
                   (m.voice == PRESET_NONE ? m.type <= PRESET_TYPE_DRUM : !m.type) &&
                   (named || (m.voice != PRESET_NONE && unnamed));
    }
}
// Retained outcome of the last accepted command; a repeated request_id is
// answered from it, never run again. `id`/`slot` locate the resulting Preset
// (the copy or the new one for Duplicate/New; 0/0xFF after Remove).
struct PresetStatusMessage {
    uint32_t request_id = 0;
    uint32_t id = 0;
    uint32_t generation = 0;
    uint8_t op = 0;
    uint8_t error = 0;  // PresetError
    uint8_t slot = 0xFF;
    uint8_t reserved = 0;
    uint16_t tracks = 0;  // Tracks whose Preset changed
    uint8_t reserved2[2]{};
} __attribute__((packed));
static_assert(sizeof(PresetStatusMessage) == 20, "Preset status wire size");
inline bool IsValidPresetStatus(const PresetStatusMessage& m) {
    return m.request_id && m.op >= PRESET_ASSIGN && m.op <= PRESET_NEW &&
           m.error <= PRESET_BAD_REF && (m.slot < 128 || m.slot == 0xFF) && !m.reserved &&
           !m.reserved2[0] && !m.reserved2[1];
}

// One Voice reference row on the wire; mirrors WaveX::VoiceRef.
struct PresetRefWire {
    uint8_t voice = PRESET_NONE;  // Voice Pool slot
    uint8_t key_lo = 0, key_hi = 127;
    uint8_t vel_lo = 1, vel_hi = 127;
    int8_t coarse_tune = 0, fine_tune = 0;
    uint8_t reserved = 0;
    float volume = 1.0f;
    float pan = 0.0f;
} __attribute__((packed));
static_assert(sizeof(PresetRefWire) == 16, "Preset ref wire size");
inline bool IsValidPresetRefWire(const PresetRefWire& r) {
    VoiceRef ref;
    ref.voice = r.voice;
    ref.key_lo = r.key_lo;
    ref.key_hi = r.key_hi;
    ref.vel_lo = r.vel_lo;
    ref.vel_hi = r.vel_hi;
    ref.volume = r.volume;
    ref.pan = r.pan;
    ref.coarse_tune = r.coarse_tune;
    ref.fine_tune = r.fine_tune;
    return !r.reserved && PresetCheck::Ref(ref);
}
inline PresetRefWire ToWire(const VoiceRef& ref) {
    PresetRefWire w;
    w.voice = ref.voice;
    w.key_lo = ref.key_lo;
    w.key_hi = ref.key_hi;
    w.vel_lo = ref.vel_lo;
    w.vel_hi = ref.vel_hi;
    w.coarse_tune = ref.coarse_tune;
    w.fine_tune = ref.fine_tune;
    w.volume = ref.volume;
    w.pan = ref.pan;
    return w;
}
inline VoiceRef FromWire(const PresetRefWire& w) {
    VoiceRef ref;
    ref.voice = w.voice;
    ref.key_lo = w.key_lo;
    ref.key_hi = w.key_hi;
    ref.vel_lo = w.vel_lo;
    ref.vel_hi = w.vel_hi;
    ref.coarse_tune = w.coarse_tune;
    ref.fine_tune = w.fine_tune;
    ref.volume = w.volume;
    ref.pan = w.pan;
    return ref;
}

enum PresetEditOpCode : uint8_t {
    PRESET_EDIT_GET = 1,      // reply with the whole Preset at `slot`
    PRESET_EDIT_SET_REF,      // replace row `index`, or append when index == count
    PRESET_EDIT_REMOVE_REF,   // remove row `index` and close the gap
    PRESET_EDIT_SET_GLOBALS,  // master volume, transpose, effect send
    PRESET_EDIT_SET_TYPE,     // drum or melodic
};
// `id`/`revision` name the Preset at `slot`. Fields an op does not use must be
// zero (the unused ref is the default ref row).
struct PresetEditOpMessage {
    uint32_t request_id = 0;
    uint32_t id = 0;
    uint32_t revision = 0;
    uint8_t op = 0;  // PresetEditOpCode
    uint8_t slot = 0;
    uint8_t index = 0;
    uint8_t type = 0;  // SET_TYPE: PresetTypeWire
    PresetRefWire ref;
    float master_volume = 0.0f;
    float effect_send = 0.0f;
    int8_t transpose = 0;
    uint8_t reserved[3]{};
} __attribute__((packed));
static_assert(sizeof(PresetEditOpMessage) == 44, "Preset edit op wire size");
inline bool IsValidPresetEditOp(const PresetEditOpMessage& m) {
    if (!m.request_id || m.op < PRESET_EDIT_GET || m.op > PRESET_EDIT_SET_TYPE || m.slot >= 128 ||
        m.reserved[0] || m.reserved[1] || m.reserved[2])
        return false;
    const PresetRefWire none;
    const bool no_ref = std::memcmp(&m.ref, &none, sizeof(none)) == 0;
    const bool no_globals = m.master_volume == 0.0f && m.effect_send == 0.0f && !m.transpose;
    if (m.op != PRESET_EDIT_GET && (!m.id || !m.revision))
        return false;
    switch (m.op) {
        case PRESET_EDIT_GET:
            return !m.index && !m.type && no_ref && no_globals;
        case PRESET_EDIT_SET_REF:
            return m.index < kMaxPresetRefs && !m.type && IsValidPresetRefWire(m.ref) && no_globals;
        case PRESET_EDIT_REMOVE_REF:
            return m.index < kMaxPresetRefs && !m.type && no_ref && no_globals;
        case PRESET_EDIT_SET_GLOBALS: {
            Preset p;
            p.master_volume = m.master_volume;
            p.effect_send = m.effect_send;
            p.transpose = m.transpose;
            return !m.index && !m.type && no_ref && PresetCheck::Globals(p);
        }
        default:  // PRESET_EDIT_SET_TYPE
            return !m.index && m.type <= PRESET_TYPE_DRUM && no_ref && no_globals;
    }
}
// Authoritative whole Preset plus the outcome of the edit that produced it (or
// the GET). `error` is a PresetError; on an error the body is the unchanged
// Preset, or empty (id 0) when the slot holds none.
struct PresetEditSyncMessage {
    uint32_t request_id = 0;
    uint32_t id = 0;
    uint32_t revision = 0;
    uint8_t slot = 0;
    uint8_t error = 0;
    uint8_t type = 0;  // PresetTypeWire
    uint8_t count = 0;
    uint8_t tags = 0;
    int8_t transpose = 0;
    uint8_t reserved[2]{};
    float master_volume = 1.0f;
    float effect_send = 0.0f;
    char name[PRESET_NAME_BYTES]{};
    PresetRefWire refs[kMaxPresetRefs];
} __attribute__((packed));
static_assert(sizeof(PresetEditSyncMessage) == 180, "Preset edit sync wire size");
inline bool IsValidPresetEditSync(const PresetEditSyncMessage& m) {
    if (!m.request_id || m.slot >= 128 || m.error > PRESET_BAD_REF || m.type > PRESET_TYPE_DRUM ||
        m.count > kMaxPresetRefs || m.reserved[0] || m.reserved[1] ||
        !std::memchr(m.name, 0, sizeof(m.name)))
        return false;
    Preset p;
    p.master_volume = m.master_volume;
    p.effect_send = m.effect_send;
    p.transpose = m.transpose;
    if (!PresetCheck::Globals(p))
        return false;
    for (uint8_t i = 0; i < m.count; ++i)
        if (!IsValidPresetRefWire(m.refs[i]))
            return false;
    return true;
}

// A preview never edits a Voice or binds a Track. SELECT names a resident Voice
// and the Preset row that USE may replace/append. Other commands repeat only
// boot/session identity. A 1500 ms lease expires without KEEP; expiry is Cancel.
enum VoicePreviewOp : uint8_t {
    VOICE_PREVIEW_SELECT = 1,
    VOICE_PREVIEW_KEEP,
    VOICE_PREVIEW_CANCEL,
    VOICE_PREVIEW_USE,
    VOICE_PREVIEW_AUDITION,
};
enum VoicePreviewError : uint8_t {
    VOICE_PREVIEW_OK = 0,
    VOICE_PREVIEW_STALE,
    VOICE_PREVIEW_BUSY,
    VOICE_PREVIEW_UNAVAILABLE,
    VOICE_PREVIEW_AUDIO_BUSY,
};
struct VoicePreviewOpMessage {
    uint64_t boot_id = 0;
    uint32_t request_id = 0, session = 0;
    uint32_t voice_id = 0, voice_revision = 0;
    uint32_t preset_id = 0, preset_revision = 0;
    uint8_t op = 0, voice = 0, preset = 0, index = 0;
    uint8_t track = 0;  // input Track only; preview does not bind or mix through it
    uint8_t reserved[3]{};
} __attribute__((packed));
static_assert(sizeof(VoicePreviewOpMessage) == 40, "Voice preview op wire size");
inline bool IsValidVoicePreviewOp(const VoicePreviewOpMessage& m) {
    if (!m.boot_id || !m.request_id || !m.session || m.op < VOICE_PREVIEW_SELECT ||
        m.op > VOICE_PREVIEW_AUDITION || m.reserved[0] || m.reserved[1] || m.reserved[2])
        return false;
    if (m.op == VOICE_PREVIEW_SELECT)
        return m.voice_id && m.voice_revision && m.preset_id && m.preset_revision &&
               m.voice < 128 && m.preset < 128 && m.index < kMaxPresetRefs && m.track < 16;
    return !m.voice_id && !m.voice_revision && !m.preset_id && !m.preset_revision && !m.voice &&
           !m.preset && !m.index && !m.track;
}
struct VoicePreviewStatusMessage {
    uint64_t boot_id = 0;
    uint32_t request_id = 0, session = 0;
    uint8_t op = 0, error = 0, active = 0, preset_error = 0;
} __attribute__((packed));
static_assert(sizeof(VoicePreviewStatusMessage) == 20, "Voice preview status wire size");
inline bool IsValidVoicePreviewStatus(const VoicePreviewStatusMessage& m) {
    return m.boot_id && m.request_id && m.session && m.op >= VOICE_PREVIEW_SELECT &&
           m.op <= VOICE_PREVIEW_AUDITION && m.error <= VOICE_PREVIEW_AUDIO_BUSY && m.active <= 1 &&
           m.preset_error <= PRESET_BAD_REF;
}

// MSG_VOICE_STATUS (D->E). Byte counts describe resident WAV audio data, not
// the small SFZ text file. During loading current_* identifies the individual
// WAV while loaded_bytes/total_bytes drives the overall progress bar.
struct VoiceStatusMessage {
    uint32_t request_id;
    uint8_t slot;
    uint8_t op;     // VoiceOpCode
    uint8_t state;  // VoiceStatusState
    uint8_t flags;  // VoiceStatusFlags
    uint8_t error;  // VoiceError
    uint8_t zone_count;
    uint8_t sample_count;
    uint8_t current_index;  // zero based
    uint8_t missing_count;
    uint8_t invalid_count;
    uint16_t reserved;
    uint32_t total_bytes;
    uint32_t available_bytes;
    uint32_t loaded_bytes;
    uint32_t current_bytes;
    uint32_t current_loaded_bytes;
    char current_name[FILE_NAME_MAX] = {};

    VoiceStatusMessage()
        : request_id(0),
          slot(0),
          op(0),
          state(0),
          flags(0),
          error(0),
          zone_count(0),
          sample_count(0),
          current_index(0),
          missing_count(0),
          invalid_count(0),
          reserved(0),
          total_bytes(0),
          available_bytes(0),
          loaded_bytes(0),
          current_bytes(0),
          current_loaded_bytes(0) {
        current_name[0] = '\0';
    }
} __attribute__((packed));

// A path-carrying request no longer fits a 128-byte packet and does not need
// to: CreatePacket picks a class by payload size, and the Pool's metadata
// paging already drives far larger frames over this link. The bound is the
// 512-byte class's payload (512 - 4 header - 2 CRC).
static_assert(sizeof(VoiceOpMessage) <= 506, "voice request must fit a 512-byte packet");
static_assert(offsetof(VoiceOpMessage, flags) == 6 && offsetof(VoiceOpMessage, path) == 8,
              "flags took half of the old reserved word; the layout must not move");
static_assert(sizeof(SampleLoadMessage) <= 506, "sample load must fit a 512-byte packet");
static_assert(sizeof(VoiceStatusMessage) <= 122, "voice status must fit a 128-byte packet");

/**
 * Track settings (MSG_TRACK_OP; track-and-patch-model.md §2.1).
 *
 * One small idempotent verb per setting, like MixOp: a project load replays
 * them, and a dropped one is corrected by the next touch of that control
 * rather than desynchronising a table. The Voice bound to a Track is
 * NOT set here - that is MSG_VOICE_OP / MSG_SAMPLE_LOAD.
 */
enum TrackOp : uint8_t {
    TRACK_OP_SET_MIDI_IN = 0x01,         // value: see TrackMidiIn below
    TRACK_OP_SET_POLY_LIMIT = 0x02,      // value: 0 = no limit, else 1..WAVEX_NUM_VOICE_INSTANCES
    TRACK_OP_SET_PRIORITY = 0x03,        // value: steal priority, 0 = lowest
    TRACK_OP_SET_PROGRAM_CHANGE = 0x04,  // value: 0 or 1
};

/**
 * `midi_in` encoding, shared by the wire and the engine's Track field.
 *
 * 0 is Omni rather than "channel 1" so the default-constructed value is not
 * silently a channel, and Off is 0xFF so it cannot collide with a future
 * channel count. 1..16 are MIDI channels as the user names them (1-based),
 * not 0-based, because this value is displayed.
 */
enum TrackMidiIn : uint8_t {
    TRACK_MIDI_IN_OMNI = 0,  // any channel
    TRACK_MIDI_IN_CH1 = 1,   // ..16 = that channel, 1-based as displayed
    TRACK_MIDI_IN_CH16 = 16,
    TRACK_MIDI_IN_OFF = 0xFF,  // MIDI cannot reach this Track; internal only
};

/// True for a value this build accepts as `midi_in`.
inline bool TrackMidiInValid(uint8_t midi_in) {
    return midi_in <= TRACK_MIDI_IN_CH16 || midi_in == TRACK_MIDI_IN_OFF;
}

/**
 * MIDI channel numbering, converted in exactly one place.
 *
 * Three numbering schemes meet at this boundary and only one of them is our
 * choice:
 *   - The **wire** channel is 0..15. The MIDI spec puts channel 1 in the
 *     status byte's low nibble as 0; that is what arrives from the DIN and
 *     USB readers, and NoteMessage::channel carries it unchanged.
 *   - `midi_in` is 1..16 because it is **displayed**. A user reads "Track 1,
 *     MIDI 1", and storing 0-based here would mean every screen and every
 *     log line re-derived the +1 for itself. It also leaves 0 free to mean
 *     Omni without colliding with a real channel.
 *   - Track indices are 0..15 in code and displayed 1-based (stage 1).
 *
 * So Track 1 does listen on MIDI channel 1 - the only off-by-one is MIDI's
 * own, and it is converted here rather than open-coded at each comparison.
 */
inline uint8_t MidiWireToDisplayChannel(uint8_t wire_channel) {
    return static_cast<uint8_t>((wire_channel & 0x0F) + 1);
}

inline uint8_t MidiDisplayToWireChannel(uint8_t display_channel) {
    return static_cast<uint8_t>(display_channel - 1);
}

/// Does a Track listening on `midi_in` receive a note that arrived on
/// `wire_channel` (0-based, as MIDI puts it on the wire)?
inline bool TrackAcceptsMidiChannel(uint8_t midi_in, uint8_t wire_channel) {
    if (midi_in == TRACK_MIDI_IN_OFF)
        return false;
    if (midi_in == TRACK_MIDI_IN_OMNI)
        return true;
    return midi_in == MidiWireToDisplayChannel(wire_channel);
}

/// One Track setting (frontend -> backend). `value` is op-dependent and
/// always unsigned; every encoding is stated where the op is declared.
struct TrackOpMessage {
    uint8_t op;      // TrackOp
    uint8_t track;   // 0..15
    uint16_t value;  // op-dependent; see above

    TrackOpMessage() : op(0), track(0), value(0) {}
    TrackOpMessage(uint8_t op_, uint8_t track_, uint16_t value_)
        : op(op_), track(track_), value(value_) {}
} __attribute__((packed));

// Track pages read the backend after edits; no page-local settings authority.
struct TrackStateRequest {
    uint32_t request_id = 0;
    uint8_t track = 0;
} __attribute__((packed));

struct TrackStateMessage {
    uint32_t request_id = 0;
    uint8_t track = 0;
    uint8_t valid = 0;
    uint8_t busy = 0;
    uint8_t loaded = 0;
    uint8_t mode = 0;
    uint8_t midi_in = TRACK_MIDI_IN_OFF;
    uint8_t poly_limit = 0;
    uint8_t priority = 0;
    uint8_t program_change = 0;
    uint16_t sample_id = 0;
    char name[VOICE_NAME_BYTES] = {};  // `name`/`mode`/`loaded` describe the Track's first Voice
} __attribute__((packed));
static_assert(sizeof(TrackStateRequest) == 5, "Track read request wire layout");
static_assert(sizeof(TrackStateMessage) == 39, "Track state wire layout");

inline bool IsValidTrackOp(const TrackOpMessage& m) {
    if (m.track >= 16 || m.value > 255)
        return false;
    switch (m.op) {
        case TRACK_OP_SET_MIDI_IN:
            return TrackMidiInValid(static_cast<uint8_t>(m.value));
        case TRACK_OP_SET_POLY_LIMIT:
        case TRACK_OP_SET_PRIORITY:
            return true;  // the backend additionally applies its voice-capacity limit
        case TRACK_OP_SET_PROGRAM_CHANGE:
            return m.value <= 1;
        default:
            return false;
    }
}

// Largest PKT_SIZE_* class; sizes staging buffers for packet assembly.
static const size_t MAX_PKT_SIZE = 2048;

// Protocol functions
class ProtocolHandler {
   public:
    // Packet creation
    static size_t CreateControlChangePacket(
        uint8_t* buffer, size_t buffer_size, uint8_t parameter, uint8_t channel, uint16_t value);

    static size_t CreateNoteOnPacket(
        uint8_t* buffer, size_t buffer_size, uint8_t note, uint8_t velocity, uint8_t channel);

    static size_t CreateNoteOffPacket(uint8_t* buffer,
                                      size_t buffer_size,
                                      uint8_t note,
                                      uint8_t channel);

    // Phase I: additional packet creators
    static size_t CreateSampleCtrlPacket(uint8_t* buffer,
                                         size_t buffer_size,
                                         const SampleCtrlMessage& msg);

    static size_t CreateDataRequestPacket(uint8_t* buffer,
                                          size_t buffer_size,
                                          const DataRequestMessage& msg);

    static size_t CreateMeterPushPacket(uint8_t* buffer,
                                        size_t buffer_size,
                                        const MeterPushMessage& msg);

    static size_t CreateSamplePathResponsePacket(uint8_t* buffer,
                                                 size_t buffer_size,
                                                 const SamplePathResponseMessage& msg);

    // Additional flexible packet system functions
    static size_t CreateErrorPacket(uint8_t* buffer, size_t buffer_size, const ErrorMessage& err);
    static size_t CreateSampleStatusPacket(uint8_t* buffer,
                                           size_t buffer_size,
                                           const SampleStatusMessage& msg);
    /** Storage availability notification (backend -> frontend, unsolicited). */
    static size_t CreateStorageStatusPacket(uint8_t* buffer,
                                            size_t buffer_size,
                                            const StorageStatusMessage& status);

    static size_t CreateSampleStopRespPacket(uint8_t* buffer,
                                             size_t buffer_size,
                                             const SampleStopRespMessage& msg);
    static size_t CreateSampleStopReqPacket(uint8_t* buffer,
                                            size_t buffer_size,
                                            const SampleStopReqMessage& msg);
    static size_t CreateBrowseRespPacket(uint8_t* buffer,
                                         size_t buffer_size,
                                         uint32_t total_count,
                                         const FileEntryWire* entries,
                                         uint8_t n);
    static size_t CreateSyncPacket(uint8_t* buffer, size_t buffer_size, const SyncMessage& msg);
    static size_t CreateHeartbeatPacket(uint8_t* buffer,
                                        size_t buffer_size,
                                        const HeartbeatMessage& msg);
    static size_t CreateAckPacket(uint8_t* buffer, size_t buffer_size, const AckMessage& ack);
    static size_t CreateSamplePlayIndexPacket(uint8_t* buffer,
                                              size_t buffer_size,
                                              const SamplePlayIndexMessage& msg);
    static size_t CreateSampleGetPathPacket(uint8_t* buffer,
                                            size_t buffer_size,
                                            const SampleGetPathMessage& msg);
    /** Authoritative per-sample record (backend -> frontend). */
    static size_t CreateSampleMetaPacket(uint8_t* buffer,
                                         size_t buffer_size,
                                         const SampleMetadata& msg);
    /** Metadata resend request (frontend -> backend). */
    static size_t CreateSampleMetaReqPacket(uint8_t* buffer,
                                            size_t buffer_size,
                                            const SampleMetaReqMessage& msg);
    /** Request backend-authoritative state for one Track or every Track. */
    static size_t CreateTrackBindingReqPacket(uint8_t* buffer,
                                              size_t buffer_size,
                                              const TrackBindingReqMessage& msg);
    /** One backend-authoritative Track/Voice binding record. */
    static size_t CreateTrackBindingPacket(uint8_t* buffer,
                                           size_t buffer_size,
                                           const TrackBindingMessage& msg);

    /** Non-destructive playback edit (frontend -> backend). */
    static size_t CreateSampleEditPacket(uint8_t* buffer,
                                         size_t buffer_size,
                                         const SampleEditMessage& msg);

    /** One mixer control change (frontend -> backend). */
    static size_t CreateMixOpPacket(uint8_t* buffer, size_t buffer_size, const MixOpMessage& msg);
    static size_t CreateTrackOpPacket(uint8_t* buffer,
                                      size_t buffer_size,
                                      const TrackOpMessage& msg);
    /** Per-track peak levels (backend -> frontend). */
    static size_t CreateMixMetersPacket(uint8_t* buffer,
                                        size_t buffer_size,
                                        const MixMetersMessage& msg);

    /** Waveform envelope request (frontend -> backend). */
    static size_t CreateEnvelopeReqPacket(uint8_t* buffer,
                                          size_t buffer_size,
                                          const EnvelopeReqMessage& msg);
    /** One run of envelope columns (backend -> frontend). Header + columns. */
    static size_t CreateEnvelopeChunkPacket(uint8_t* buffer,
                                            size_t buffer_size,
                                            const EnvelopeChunkMessage& msg,
                                            const EnvelopeColumn8* columns,
                                            size_t column_count);

    /** Diagnostics subscription (frontend -> backend). */
    static size_t CreateDiagSubscribePacket(uint8_t* buffer,
                                            size_t buffer_size,
                                            const DiagSubscribeMessage& msg);
    /** Diagnostics telemetry (backend -> frontend, unsolicited). */
    static size_t CreateDiagPushPacket(uint8_t* buffer,
                                       size_t buffer_size,
                                       const DiagPushMessage& msg);

    // Packet parsing
    static bool ValidatePacket(const uint8_t* buffer, size_t length);
    static MessageType GetMessageType(const uint8_t* buffer);
    static bool ParseControlChange(const uint8_t* buffer, ControlChangeMessage& msg);
    static bool ParseNoteMessage(const uint8_t* buffer, NoteMessage& msg);
    static bool ParseSampleCtrl(const uint8_t* buffer, SampleCtrlMessage& msg);
    static bool ParseDataRequest(const uint8_t* buffer, DataRequestMessage& msg);
    static bool ParseMessage(const uint8_t* buffer, HeartbeatMessage& msg);
    // Generic payload parser for fixed-size messages
    static bool ParseMessage(const uint8_t* buffer,
                             MessageType expected_type,
                             void* out_payload,
                             size_t out_payload_size);

    // Low-level framing (all Create*Packet helpers above funnel through these)
    static size_t GetPacketSizeFromCode(uint8_t size_code);
    static uint8_t GetOptimalSizeCode(size_t payload_size);
    // Core packet creation with automatic sequence number management
    static size_t CreatePacket(uint8_t* buffer,
                               size_t buffer_size,
                               uint8_t msg_type,
                               const void* payload,
                               size_t payload_size,
                               uint8_t flags = 0);

    static size_t CreateWaveXPacket(uint8_t* buffer,
                                    size_t buffer_size,
                                    uint8_t msg_type,
                                    const void* payload,
                                    size_t payload_size,
                                    uint16_t sequence_number = 0,
                                    uint8_t flags = 0);
    static bool ParseWaveXPacket(const uint8_t* buffer,
                                 size_t buffer_size,
                                 uint8_t& msg_type,
                                 void* payload,
                                 size_t& payload_size,
                                 uint16_t& sequence_number,
                                 uint8_t& flags);
    static uint16_t CalculateWaveXCrc(const uint8_t* data, size_t length);
    static uint16_t CalculateWaveXCrcBitwise(const uint8_t* data, size_t length);
    static uint16_t CalculateSpiCrc(const uint8_t* data, size_t length);  // Legacy compatibility
    static uint16_t CalculatePacketCrc(const uint8_t* packet_data,
                                       size_t packet_size);  // Legacy compatibility
    static bool ValidateWaveXPacket(const uint8_t* buffer, size_t buffer_size);
    static bool ValidatePacketCrc(const uint8_t* packet_data,
                                  size_t packet_size);  // Legacy compatibility
    static void ZeroPadPacket(uint8_t* packet_data,
                              size_t packet_size,
                              size_t used_size);  // Legacy compatibility

    // Utility functions
    static uint8_t CalculateChecksum(const uint8_t* data, size_t length);
    static size_t GetPacketSize(const uint8_t* buffer);
};

// Human-readable message name, for logs on both MCUs.
//
// Logs used to print the raw type byte only ("msg=0x02"), which meant reading
// the wire required keeping this enum in your head - and the one previous
// attempt at a name table had drifted a full type out of step with the enum,
// so it would have mislabelled every line. This is generated from the
// enumerators directly and returns the enumerator's own spelling; add a case
// when you add a type.
inline const char* MessageTypeName(uint8_t type) {
    switch (static_cast<MessageType>(type)) {
        case MSG_SYNC:
            return "SYNC";
        case MSG_CONTROL_CHANGE:
            return "CONTROL_CHANGE";
        case MSG_NOTE_ON:
            return "NOTE_ON";
        case MSG_NOTE_OFF:
            return "NOTE_OFF";
        case MSG_SAMPLE_LOAD:
            return "SAMPLE_LOAD";
        case MSG_SAMPLE_DATA:
            return "SAMPLE_DATA";
        case MSG_PARAMETER_UPDATE:
            return "PARAMETER_UPDATE";
        case MSG_STATUS_REQUEST:
            return "STATUS_REQUEST";
        case MSG_STATUS_RESPONSE:
            return "STATUS_RESPONSE";
        case MSG_SAMPLE_CTRL:
            return "SAMPLE_CTRL";
        case MSG_DATA_REQUEST:
            return "DATA_REQUEST";
        case MSG_METER_PUSH:
            return "METER_PUSH";
        case MSG_HEARTBEAT:
            return "HEARTBEAT";
        case MSG_ACK:
            return "ACK";
        case MSG_SAMPLE_LOAD_REQ:
            return "SAMPLE_LOAD_REQ";
        case MSG_SAMPLE_LOAD_REPLY:
            return "SAMPLE_LOAD_REPLY";
        case MSG_BROWSE_PAGE_REQ:
            return "BROWSE_PAGE_REQ";
        case MSG_BROWSE_PAGE_RESP:
            return "BROWSE_PAGE_RESP";
        case MSG_BROWSE_REQ:
            return "BROWSE_REQ";
        case MSG_BROWSE_RESP:
            return "BROWSE_RESP";
        case MSG_SAMPLE_PLAY_REQ:
            return "SAMPLE_PLAY_REQ";
        case MSG_SAMPLE_STOP_REQ:
            return "SAMPLE_STOP_REQ";
        case MSG_SAMPLE_PLAYHEAD:
            return "SAMPLE_PLAYHEAD";
        case MSG_SAMPLE_STATUS:
            return "SAMPLE_STATUS";
        case MSG_SAMPLE_STOP_RESP:
            return "SAMPLE_STOP_RESP";
        case MSG_SAMPLE_PLAY_INDEX_REQ:
            return "SAMPLE_PLAY_INDEX_REQ";
        case MSG_SAMPLE_GET_PATH_REQ:
            return "SAMPLE_GET_PATH_REQ";
        case MSG_SAMPLE_GET_PATH_RESP:
            return "SAMPLE_GET_PATH_RESP";
        case MSG_STORAGE_STATUS:
            return "STORAGE_STATUS";
        case MSG_SEQ_SLOT_EDIT:
            return "SEQ_SLOT_EDIT";
        case MSG_SEQ_SLOT_PAGE:
            return "SEQ_SLOT_PAGE";
        case MSG_SEQ_SONG_OP:
            return "SEQ_SONG_OP";
        case MSG_SEQ_SONG_STATUS:
            return "SEQ_SONG_STATUS";
        case MSG_SEQ_SLOT_OP:
            return "SEQ_SLOT_OP";
        case MSG_SEQ_SLOT_STATUS:
            return "SEQ_SLOT_STATUS";
        case MSG_BANK_IMPORT:
            return "BANK_IMPORT";
        case MSG_BANK_IMPORT_RESULT:
            return "BANK_IMPORT_RESULT";
        case MSG_BANK_EXPORT:
            return "BANK_EXPORT";
        case MSG_POOL_PAGE_REQ:
            return "POOL_PAGE_REQ";
        case MSG_POOL_PAGE:
            return "POOL_PAGE";
        case MSG_POOL_OP:
            return "POOL_OP";
        case MSG_POOL_STATUS:
            return "POOL_STATUS";
        case MSG_PRESET_PAGE_REQ:
            return "PRESET_PAGE_REQ";
        case MSG_PRESET_PAGE:
            return "PRESET_PAGE";
        case MSG_PRESET_OP:
            return "PRESET_OP";
        case MSG_PRESET_STATUS:
            return "PRESET_STATUS";
        case MSG_PRESET_EDIT_OP:
            return "PRESET_EDIT_OP";
        case MSG_VOICE_PREVIEW_OP:
            return "VOICE_PREVIEW_OP";
        case MSG_VOICE_PREVIEW_STATUS:
            return "VOICE_PREVIEW_STATUS";
        case MSG_PRESET_EDIT_SYNC:
            return "PRESET_EDIT_SYNC";
        case MSG_BANK_OP:
            return "BANK_OP";
        case MSG_BANK_STATUS:
            return "BANK_STATUS";
        case MSG_PROJECT_OP:
            return "PROJECT_OP";
        case MSG_PROJECT_STATUS:
            return "PROJECT_STATUS";
        case MSG_CARD_OP:
            return "CARD_OP";
        case MSG_CARD_STATE:
            return "CARD_STATE";
        case MSG_CARD_CLEANUP_OP:
            return "CARD_CLEANUP_OP";
        case MSG_CARD_CLEANUP_STATE:
            return "CARD_CLEANUP_STATE";
        case MSG_DIAG_SUBSCRIBE:
            return "DIAG_SUBSCRIBE";
        case MSG_DIAG_PUSH:
            return "DIAG_PUSH";
        case MSG_SAMPLE_EDIT_SET:
            return "SAMPLE_EDIT_SET";
        case MSG_SAMPLE_META:
            return "SAMPLE_META";
        case MSG_SAMPLE_META_REQ:
            return "SAMPLE_META_REQ";
        case MSG_ENVELOPE_REQ:
            return "ENVELOPE_REQ";
        case MSG_CV_CAL_SET:
            return "CV_CAL_SET";
        case MSG_CV_CAL_GET:
            return "CV_CAL_GET";
        case MSG_CV_CAL_RESP:
            return "CV_CAL_RESP";
        case MSG_CV_TEST:
            return "CV_TEST";
        case MSG_ENVELOPE_CHUNK:
            return "ENVELOPE_CHUNK";
        case MSG_SAMPLE_SELECT:
            return "SAMPLE_SELECT";
        case MSG_SAMPLE_UNLOAD:
            return "SAMPLE_UNLOAD";
        case MSG_TRACK_BINDING_REQ:
            return "TRACK_BINDING_REQ";
        case MSG_TRACK_BINDING:
            return "TRACK_BINDING";
        case MSG_SAMPLE_META_PAGE_REQ:
            return "SAMPLE_META_PAGE_REQ";
        case MSG_SAMPLE_META_PAGE:
            return "SAMPLE_META_PAGE";
        case MSG_SEQ_TRANSPORT:
            return "SEQ_TRANSPORT";
        case MSG_SEQ_NOTES:
            return "SEQ_NOTES";
        case MSG_SEQ_PATTERN_OP:
            return "SEQ_PATTERN_OP";
        case MSG_SEQ_PATTERN_SYNC:
            return "SEQ_PATTERN_SYNC";
        case MSG_SEQ_PLAYHEAD:
            return "SEQ_PLAYHEAD";
        case MSG_MIDI_CLOCK_EVENT:
            return "MIDI_CLOCK_EVENT";
        case MSG_MIDI_PROGRAM:
            return "MIDI_PROGRAM";
        case MSG_MIDI_CC:
            return "MIDI_CC";
        case MSG_MIDI_PRESSURE:
            return "MIDI_PRESSURE";
        case MSG_SEQ_FILE_OP:
            return "SEQ_FILE_OP";
        case MSG_SEQ_FILE_STATUS:
            return "SEQ_FILE_STATUS";
        case MSG_SEQ_CLOCK_OUT:
            return "SEQ_CLOCK_OUT";
        case MSG_VOICE_OP:
            return "VOICE_OP";
        case MSG_VOICE_STATUS:
            return "VOICE_STATUS";
        case MSG_ALLOC_OP:
            return "ALLOC_OP";
        case MSG_ALLOC_SYNC:
            return "ALLOC_SYNC";
        case MSG_VOICE_EDIT_OP:
            return "VOICE_EDIT_OP";
        case MSG_VOICE_EDIT_SYNC:
            return "VOICE_EDIT_SYNC";
        case MSG_GLOBAL_LFO_OP:
            return "GLOBAL_LFO_OP";
        case MSG_GLOBAL_LFO_SYNC:
            return "GLOBAL_LFO_SYNC";
        case MSG_SEQ_LOCK_NOTICE:
            return "SEQ_LOCK_NOTICE";
        case MSG_VOICE_ARP_OP:
            return "VOICE_ARP_OP";
        case MSG_VOICE_ARP_SYNC:
            return "VOICE_ARP_SYNC";
        case MSG_REC_OP:
            return "REC_OP";
        case MSG_REC_STATUS:
            return "REC_STATUS";
        case MSG_VOICE_LFO_OP:
            return "VOICE_LFO_OP";
        case MSG_VOICE_LFO_SYNC:
            return "VOICE_LFO_SYNC";
        case MSG_VOICE_MOD_OP:
            return "VOICE_MOD_OP";
        case MSG_VOICE_MOD_SYNC:
            return "VOICE_MOD_SYNC";
        case MSG_VOICE_OSC_OP:
            return "VOICE_OSC_OP";
        case MSG_VOICE_OSC_SYNC:
            return "VOICE_OSC_SYNC";
        case MSG_VOICE_KEY_MAP_OP:
            return "VOICE_KEY_MAP_OP";
        case MSG_VOICE_KEY_MAP_SYNC:
            return "VOICE_KEY_MAP_SYNC";
        case MSG_VOICE_PAD_SOUND_OP:
            return "VOICE_PAD_SOUND_OP";
        case MSG_VOICE_PAD_SOUND_SYNC:
            return "VOICE_PAD_SOUND_SYNC";
        case MSG_VOICE_ZONE_SYNC:
            return "VOICE_ZONE_SYNC";
        case MSG_MIX_OP:
            return "MIX_OP";
        case MSG_MIX_METERS:
            return "MIX_METERS";
        case MSG_SCENE_OP:
            return "SCENE_OP";
        case MSG_SCENE_STATUS:
            return "SCENE_STATUS";
        case MSG_ERROR:
            return "ERROR";
        default:
            return "UNKNOWN";
    }
}

}  // namespace Protocol
}  // namespace WaveX

#endif  // WAVEX_PROTOCOL_H
