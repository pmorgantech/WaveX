/**
 * @file inter_mcu.h
 * @brief High-level API for communicating with the Daisy backend over the active link (UART).
 */

#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "backend_session.h"
#include "comm/statistics_types.h"
#include "note_source.h"
#include "sample_mem_summary.h"
#include "spi_protocol/protocol.h"
#ifdef ESP_PLATFORM
#include "esp_err.h"
#else
typedef int esp_err_t;
#ifndef ESP_OK
#define ESP_OK 0
#endif
#endif

class StatisticsManager;

// Immutable snapshot under a short SMP lock; a missing/expired heartbeat
// returns boot 0 and retires the local epoch. No LVGL/cache allocation here.
WaveX::Comm::SampleSessionSnapshot inter_mcu_sample_session();
// Link sends that failed since boot (link not ready or the send refused).
// The log reports them at most once a second; this count is complete.
uint32_t inter_mcu_send_failures();
void inter_mcu_observe_backend_session(uint64_t boot);

esp_err_t inter_mcu_init(StatisticsManager& statistics);
esp_err_t inter_mcu_start(void);

// CV calibration workflow (roadmap item 5 stage 5; analog-voice-board.md §3)
esp_err_t inter_mcu_send_cv_cal_set(const WaveX::Protocol::CvCalMessage& cal);
esp_err_t inter_mcu_send_cv_cal_get(uint8_t group);
esp_err_t inter_mcu_send_cv_test(const WaveX::Protocol::CvTestMessage& test);
// Fired from the UART task when MSG_CV_CAL_RESP arrives - do NOT touch
// LVGL in the callback (deferred-update pattern, ui-architecture.md).
typedef void (*wavex_cv_cal_cb_t)(const WaveX::Protocol::CvCalMessage& cal, void* user_data);
void inter_mcu_set_cv_cal_listener(wavex_cv_cal_cb_t cb, void* user_data);
void inter_mcu_invoke_cv_cal_callback(const WaveX::Protocol::CvCalMessage& cal);

esp_err_t inter_mcu_send_midi_cc(const WaveX::Protocol::MidiCcMessage& message);
esp_err_t inter_mcu_send_midi_pressure(const WaveX::Protocol::MidiPressureMessage& message);
esp_err_t inter_mcu_send_midi_program(const WaveX::Protocol::MidiProgramMessage& message);
esp_err_t inter_mcu_send_midi_clock(const WaveX::Protocol::MidiClockEventMessage& message);

// Synchronized release service; releases persist independently of page lifetime.
void inter_mcu_service_note_releases();

// Basic MIDI message sending
esp_err_t inter_mcu_send_control_change(uint8_t parameter, uint8_t channel, uint16_t value);

/**
 * Note senders, split by how the note is addressed
 * (track-and-patch-model.md §2.2; NOTE_ADDR_TRACK in protocol.h).
 *
 * `_midi_` forwards an event that arrived on a MIDI port with its channel
 * unchanged; the backend routes it to every Track listening on that channel,
 * so one channel can reach several Tracks (a layer). Only the MIDI readers
 * call these.
 *
 * `_track_` addresses one Track directly - the Play grid, the sequencer, an
 * audition. There is no channel involved and no routing to do.
 *
 * Two functions rather than one with a flag argument because the caller
 * always knows which it means, and a bool at the call site is exactly the
 * kind of thing that gets passed the wrong way round.
 */
esp_err_t inter_mcu_send_note_on_midi(
    uint8_t note,
    uint8_t velocity,
    uint8_t channel,
    WaveX::Comm::NoteSource source = WaveX::Comm::NoteSource::Midi);
esp_err_t inter_mcu_send_note_off_midi(
    uint8_t note, uint8_t channel, WaveX::Comm::NoteSource source = WaveX::Comm::NoteSource::Midi);
esp_err_t inter_mcu_send_note_on_track(uint8_t note, uint8_t velocity, uint8_t track);
esp_err_t inter_mcu_send_note_off_track(uint8_t note, uint8_t track);
void inter_mcu_retire_notes(WaveX::Comm::NoteSource source);
esp_err_t inter_mcu_audition_note(uint8_t note,
                                  uint8_t velocity,
                                  uint8_t track,
                                  WaveX::Comm::NoteSource source);

/**
 * One Track setting (MSG_TRACK_OP). `op` is a WaveX::Protocol::TrackOp and
 * `value` is op-dependent - see protocol.h, where each op states its
 * encoding.
 */
esp_err_t inter_mcu_send_track_op(uint8_t op, uint8_t track, uint16_t value);

/**
 * One mixer control change (MSG_MIX_OP). `op` is a WaveX::Protocol::MixOp
 * and `value` is op-dependent - see protocol.h. The Sequencer page's Solo
 * expands to MIX_OP_SET_MUTE_MASK so the whole set moves in one message.
 */
esp_err_t inter_mcu_send_mix_op(uint8_t op, uint8_t track, uint16_t value);

// Phase I helpers
typedef enum {
    WAVEX_SAMPLE_REC_START = 1,
    WAVEX_SAMPLE_REC_STOP = 2,
    WAVEX_SAMPLE_PLAY_START = 3,
    WAVEX_SAMPLE_PLAY_STOP = 4,
} wavex_sample_ctrl_cmd_t;

esp_err_t inter_mcu_send_sample_ctrl(uint8_t slot, wavex_sample_ctrl_cmd_t cmd, float rate);

// Min/max waveform envelope for a frame window (roadmap 1.5.5 item 2). Unlike
// the decimated preview it replaced, the reply's size follows the requested
// column count rather than the file length, and it does not alias.
// sample_id 0 = the most recently loaded sample; end_frame 0 = to the end.
esp_err_t inter_mcu_send_envelope_req(uint16_t sample_id,
                                      uint16_t columns,
                                      uint32_t start_frame,
                                      uint32_t end_frame,
                                      uint64_t backend_session = 0);

// Non-destructive playback edit (MSG_SAMPLE_EDIT_SET) of Pool sample
// @p sample_id. Frames are absolute at the file's own rate; 0 means "to the
// end" for end_frame and loop_end. The backend clamps and is the authority -
// do not assume the values were taken verbatim.
esp_err_t inter_mcu_send_sample_edit(uint16_t sample_id,
                                     bool loop_enabled,
                                     int16_t gain_db_x10,
                                     uint32_t start_frame,
                                     uint32_t end_frame,
                                     uint32_t loop_start,
                                     uint32_t loop_end,
                                     uint16_t fade_in_ms,
                                     uint16_t fade_out_ms,
                                     uint8_t loop_crossfade_ms = 0,
                                     uint8_t channel_mode = WaveX::Protocol::SAMPLE_CH_AS_RECORDED,
                                     uint64_t backend_session = 0);

// Per-sample metadata cache (MSG_SAMPLE_META). The Daisy is authoritative and
// pushes on every change; the frontend never derives these values.
void inter_mcu_store_sample_meta(const WaveX::Protocol::SampleMetadata& msg);

/** Newest record for an id, or the most recent record when sample_id is 0. */
bool inter_mcu_get_sample_meta(uint16_t sample_id, WaveX::Protocol::SampleMetadata* out);
/**
 * Resident record whose name - the load path, as the Pool recorded it - is
 * `path`. How a page finds the id behind a file it did not load itself: one
 * resident since before this boot, or loaded from another page. A name the
 * Pool had to truncate (FILE_NAME_MAX) matches on the part it kept.
 */
bool inter_mcu_find_sample_meta_by_name(const char* path, WaveX::Protocol::SampleMetadata* out);
// Every cached record, in cache order. Returns how many were written.
size_t inter_mcu_sample_meta_snapshot(WaveX::Protocol::SampleMetadata* out, size_t max);

/**
 * Counts changes to what the Pool holds, as the backend reports them: a
 * record pushed (load, edit, unload) or one a memory status proved gone. A
 * page that is a window on the Pool re-asks for its window when this moves,
 * and only then - it used to ask every tick, whether or not anything could
 * have changed.
 */
uint32_t inter_mcu_sample_pool_revision();
// Authoritative total from the latest bounded Pool page, with freshness/link checks.
bool inter_mcu_get_sample_pool_count(uint16_t* total, uint32_t max_age_ms);
/**
 * Counts arrivals of anything the sample pages draw from: a record, a page,
 * a Track binding, a memory status. A page redraws from the caches when this
 * moves, and only then.
 */
uint32_t inter_mcu_sample_cache_revision();

// The Sample Pool is paged, not mirrored: ask for a window of resident
// records in registry order and read the last page that arrived. The page
// is one frame from the Daisy (MSG_SAMPLE_META_PAGE); its records also land
// in the per-id cache above.
esp_err_t inter_mcu_request_sample_meta_page(uint16_t first, uint8_t count);
void inter_mcu_store_sample_meta_page(const WaveX::Protocol::SampleMetaPageHeader& header,
                                      const uint8_t* records);
// Copies the last page: returns records written; `total` and `first` are
// the Pool's count and the page's start as the Daisy reported them.
size_t inter_mcu_get_sample_meta_page(WaveX::Protocol::SampleMetadata* out,
                                      size_t max,
                                      uint16_t* total,
                                      uint16_t* first);

/** Ask the backend to resend. sample_id 0 = every loaded sample. */
esp_err_t inter_mcu_request_sample_meta(uint16_t sample_id);

/// Backend-authoritative binding for one Track (0..15), or all Tracks when
/// `track` is 0xFF. Unlike page-local Select history, this also reports SFZ
/// Patches and selection requests the backend refused.
esp_err_t inter_mcu_request_track_binding(uint8_t track);
void inter_mcu_store_track_binding(const WaveX::Protocol::TrackBindingMessage& msg);
bool inter_mcu_get_track_binding(uint8_t track,
                                 WaveX::Protocol::TrackBindingMessage* out,
                                 uint32_t max_age_ms = UINT32_MAX);

/// Binds `sample_id` for note-on playback on `slot` (0..15, matches
/// inter_mcu_send_note_on's channel). sample_id 0 clears that slot's
/// binding - its note-on then drops rather than falling back to any other
/// slot's sample.
esp_err_t inter_mcu_send_sample_select(uint16_t sample_id, uint8_t slot);

/// Frees a loaded sample's RAM on the backend. Sounding voices are stopped
/// first. sample_id 0 is rejected by the backend rather than treated as "all".
esp_err_t inter_mcu_send_sample_unload(uint16_t sample_id);

// Diagnostics telemetry (MSG_DIAG_SUBSCRIBE / MSG_DIAG_PUSH). Subscribe only
// while the diagnostics page is open; the backend sends nothing otherwise.
esp_err_t inter_mcu_send_diag_subscribe(bool enable, uint8_t interval_hz);

// Called by the packet router on each push. Not for application use.
void inter_mcu_store_diag_push(const WaveX::Protocol::DiagPushMessage& msg);

// Latest telemetry. Returns false if no push has arrived, or if the most
// recent one is older than max_age_ms - a stale figure presented as current is
// how a dead link reads as a healthy one.
bool inter_mcu_get_diag_push(WaveX::Protocol::DiagPushMessage* out, uint32_t max_age_ms);

// Listener registration for backend->frontend messages
typedef void (*wavex_meter_cb_t)(
    float rms_left, float rms_right, float peak_left, float peak_right, void* user_data);
// One run of envelope columns (MSG_ENVELOPE_CHUNK), expanded from wire bytes
// to the renderer's signed 16-bit scale before dispatch. The header carries the
// window, the generation and the channel count, so a listener can decide
// whether a chunk still matters without keeping request state. `columns` is
// valid only for the duration of the call - it points into the RX buffer.
typedef void (*wavex_envelope_chunk_cb_t)(const WaveX::Protocol::EnvelopeChunkMessage& header,
                                          const WaveX::Protocol::EnvelopeColumn* columns,
                                          void* user_data);
typedef void (*wavex_browse_resp_cb_t)(const uint8_t* data, size_t length, void* user_data);
typedef void (*wavex_sample_status_cb_t)(uint16_t sample_id,
                                         uint8_t state,
                                         uint32_t sample_rate,
                                         uint8_t channels,
                                         uint32_t frames_played,
                                         void* user_data);
typedef void (*wavex_voice_status_cb_t)(const WaveX::Protocol::VoiceStatusMessage& status,
                                        void* user_data);

void inter_mcu_set_envelope_chunk_listener(wavex_envelope_chunk_cb_t cb, void* user_data);
void inter_mcu_invoke_envelope_chunk_callback(const WaveX::Protocol::EnvelopeChunkMessage& header,
                                              const WaveX::Protocol::EnvelopeColumn* columns);
void inter_mcu_invoke_browse_resp_callback(const uint8_t* data, size_t length);
void inter_mcu_invoke_storage_status_callback(bool mounted);
typedef void (*wavex_sample_load_cb_t)(const WaveX::Protocol::SampleLoadReply&, void*);
void inter_mcu_set_sample_load_listener(wavex_sample_load_cb_t cb, void* user_data);
void inter_mcu_invoke_sample_load_callback(const WaveX::Protocol::SampleLoadReply& reply);
esp_err_t inter_mcu_send_sample_load(const WaveX::Protocol::SampleLoadRequest& request);
void inter_mcu_set_sample_status_listener(wavex_sample_status_cb_t cb, void* user_data);
void inter_mcu_invoke_sample_status_callback(uint16_t sample_id,
                                             uint8_t state,
                                             uint32_t sample_rate,
                                             uint8_t channels,
                                             uint32_t frames_played);
void inter_mcu_set_voice_status_listener(wavex_voice_status_cb_t cb, void* user_data);
void inter_mcu_invoke_voice_status_callback(const WaveX::Protocol::VoiceStatusMessage& status);

void inter_mcu_handle_sample_stop_response(bool success);

// Request/command functions sent to the backend over the active link (replaces
// the earlier LinkManager abstraction).
esp_err_t inter_mcu_send_browse_req(
    const char* path,
    uint8_t start_index,
    WaveX::Protocol::BrowseFilter filter = WaveX::Protocol::BrowseFilter::All);
// loop_gap_ms: silence between loop passes. The sample browser passes ~300 so
// a short file does not sound like a drone; the editor passes 0 so the loop
// seam is heard exactly as it will play.
esp_err_t inter_mcu_send_sample_play_index_req(uint32_t file_index, uint16_t loop_gap_ms = 0);
esp_err_t inter_mcu_send_sample_stop_req();
// Preview an SD-backed Pool sample without changing a Track binding.
esp_err_t inter_mcu_send_sample_audition(uint16_t sample_id);
esp_err_t inter_mcu_send_sample_load_req(uint16_t sample_id,
                                         uint32_t sample_size,
                                         uint16_t sample_rate,
                                         uint8_t channels,
                                         uint8_t bit_depth,
                                         const char* path);
esp_err_t inter_mcu_send_sample_data(const uint8_t* data, size_t length);
esp_err_t inter_mcu_send_voice_op(uint32_t request_id,
                                  uint8_t slot,
                                  WaveX::Protocol::VoiceOpCode op,
                                  const char* path,
                                  uint8_t flags = 0);
// VOICE_OP_SET_MOD_SLOT (param-locks-and-modulation.md §9 stage 4). source/
// dest/curve/flags are WaveX::AudioEngine::ModSource/ModDest/ModCurve/
// ModSlotFlags values (mod_matrix.hpp) - that header is Daisy audio-engine
// code the ESP32 side does not build against, so this takes the raw wire
// bytes directly, the same way MidiCcMessage's `cc` is a raw byte here.
// Voice-addressed (protocol 24): the Voice slot, its boot-scoped id and the
// revision the sender last saw.
esp_err_t inter_mcu_send_mod_slot(uint32_t request_id,
                                  uint8_t voice_slot,
                                  uint32_t voice_id,
                                  uint32_t revision,
                                  uint8_t mod_slot_index,
                                  uint8_t source,
                                  uint8_t dest,
                                  int16_t depth,
                                  uint8_t curve,
                                  uint8_t flags);

// Backend heartbeat diagnostics (from Daisy)
typedef struct {
    uint32_t uptime_ms;
    uint32_t rx_total;
    uint32_t loop_counter;
    uint32_t last_rx_ms;      // esp_timer (ms) when last heartbeat was received
    float cpu_usage_percent;  // CPU usage percentage from Daisy (legacy)
    float cpu_avg_percent;
    float cpu_min_percent;
    float cpu_max_percent;
    bool valid;
} wavex_backend_heartbeat_t;

using wavex_sample_mem_entry_t = WaveX::Protocol::SampleMemEntryMessage;
using wavex_sample_mem_status_t = WaveX::Protocol::SampleMemStatusMessage;

// The backend beacons once a second (firmware/daisy/src/main.cpp). Three
// missed beacons is a link that has stopped, not one that was merely late.
#define WAVEX_LINK_STALE_MS 3000u

/**
 * @brief True while the backend is still beaconing.
 *
 * `wavex_backend_heartbeat_t::valid` latches true on the first heartbeat and
 * is never cleared, so it answers "have we ever heard from the Daisy", not
 * "is the link up". Anything drawing a link indicator wants this instead -
 * the same reason inter_mcu_get_diag_push() takes a max age. A stale figure
 * presented as current is how a dead link reads as a healthy one.
 */
bool inter_mcu_backend_link_alive(void);

// Thread-safe snapshot of latest heartbeat
void inter_mcu_get_backend_heartbeat(wavex_backend_heartbeat_t* out);

// Sample memory from the latest heartbeat. The store is for the packet router.
// The getter returns false while the link is down or before the first heartbeat.
void inter_mcu_store_sample_mem_summary(const wavex_sample_mem_summary_t& summary);
bool inter_mcu_get_sample_mem_summary(wavex_sample_mem_summary_t* out);

// Thread-safe snapshot of latest heartbeat with detailed CPU metrics
void inter_mcu_get_backend_heartbeat_detailed(wavex_backend_heartbeat_t* out);

// Thread-safe snapshot of current packet statistics
void inter_mcu_get_packet_stats(wavex_packet_stats_t* out);

void inter_mcu_reset_packet_stats(void);

void inter_mcu_get_packet_summary(wavex_packet_summary_t* out);

uint32_t inter_mcu_get_meter_packet_count(void);

uint32_t inter_mcu_get_total_packet_count(void);

// Sample memory diagnostics
esp_err_t inter_mcu_request_sample_mem_status();
void inter_mcu_get_sample_mem_status(wavex_sample_mem_status_t* out);
void inter_mcu_update_sample_mem_status(const wavex_sample_mem_status_t& status);

// Returns the number of characters written (excluding null terminator)
int inter_mcu_format_packet_stats(char* buffer, size_t buffer_size);

void inter_mcu_update_backend_heartbeat(uint32_t uptime_ms,
                                        uint32_t rx_total,
                                        uint32_t loop_counter,
                                        float cpu_usage_percent);

// Called by the packet router as it decodes MSG_HEARTBEAT off the link.
void inter_mcu_update_backend_heartbeat_detailed(uint32_t uptime_ms,
                                                 uint32_t rx_total,
                                                 uint32_t loop_counter,
                                                 float cpu_avg_percent,
                                                 float cpu_min_percent,
                                                 float cpu_max_percent);

// Called by the packet router as it decodes MSG_METER_PUSH off the link.
void inter_mcu_update_backend_meters(float rms_left,
                                     float rms_right,
                                     float peak_left,
                                     float peak_right);

void inter_mcu_get_meter_data(wavex_meter_data_t* out);

// Called by both link backends as each packet is classified.
void inter_mcu_increment_packet_stat(uint8_t packet_type);
// Called for frames that fail to parse or whose payload the router rejects.
void inter_mcu_increment_invalid_packet(void);

// Sequencer values cross UART -> UI through synchronized complete snapshots.
esp_err_t inter_mcu_send_seq_transport(const WaveX::Protocol::SeqTransportMessage& message);
esp_err_t inter_mcu_send_seq_slot_edit(const WaveX::Protocol::SeqSlotEditMessage&);
esp_err_t inter_mcu_request_seq_slot_page(const WaveX::Protocol::SeqPatternRequestMessage&);
void inter_mcu_store_seq_slot_page(const WaveX::Protocol::SeqSlotPageMessage&);
bool inter_mcu_get_seq_slot_page(WaveX::Protocol::SeqSlotPageMessage*);
esp_err_t inter_mcu_send_seq_pattern_op(const WaveX::Protocol::SeqPatternOpMessage& message);
esp_err_t inter_mcu_request_seq_page(const WaveX::Protocol::SeqPatternRequestMessage& request);
void inter_mcu_store_seq_page(const WaveX::Protocol::SeqPatternSyncMessage& page);
void inter_mcu_store_seq_playhead(const WaveX::Protocol::SeqPlayheadMessage& playhead);
bool inter_mcu_get_seq_page(WaveX::Protocol::SeqPatternSyncMessage* out);
bool inter_mcu_get_seq_playhead(WaveX::Protocol::SeqPlayheadMessage* out);

// Selected-Track gain/pan/manual mute; master and temporary Solo are separate.
esp_err_t inter_mcu_set_track_mix(const WaveX::Protocol::MixOpMessage& message);
void inter_mcu_store_mix_meters(const WaveX::Protocol::MixMetersMessage& meters);
bool inter_mcu_get_mix_meters(WaveX::Protocol::MixMetersMessage* out);
esp_err_t inter_mcu_request_mix_state(const WaveX::Protocol::MixStateRequest& request);
void inter_mcu_store_mix_state(const WaveX::Protocol::MixStateMessage& state);
bool inter_mcu_get_mix_state(WaveX::Protocol::MixStateMessage* out);
esp_err_t inter_mcu_request_track_state(const WaveX::Protocol::TrackStateRequest& request);
void inter_mcu_store_track_state(const WaveX::Protocol::TrackStateMessage& state);
bool inter_mcu_get_track_state(WaveX::Protocol::TrackStateMessage* out);
esp_err_t inter_mcu_send_oscillator(const WaveX::Protocol::VoiceOscOpMessage& request);
void inter_mcu_store_oscillator(const WaveX::Protocol::VoiceOscSyncMessage& state);
bool inter_mcu_get_oscillator(WaveX::Protocol::VoiceOscSyncMessage* out);
esp_err_t inter_mcu_send_allocation(const WaveX::Protocol::AllocationOpMessage& request);
void inter_mcu_store_allocation(const WaveX::Protocol::AllocationSyncMessage& state);
bool inter_mcu_get_allocation(WaveX::Protocol::AllocationSyncMessage* out);
esp_err_t inter_mcu_send_voice_edit(const WaveX::Protocol::VoiceEditOpMessage& request);
esp_err_t inter_mcu_send_voice_lfo(const WaveX::Protocol::VoiceLfoOpMessage& request);
void inter_mcu_store_voice_lfo(const WaveX::Protocol::VoiceLfoSyncMessage& state);
bool inter_mcu_get_voice_lfo(WaveX::Protocol::VoiceLfoSyncMessage* out);
esp_err_t inter_mcu_send_modulator(const WaveX::Protocol::VoiceModOpMessage& request);
void inter_mcu_store_voice_edit(const WaveX::Protocol::VoiceEditSyncMessage& state);
void inter_mcu_store_modulator(const WaveX::Protocol::VoiceModSyncMessage& state);
bool inter_mcu_get_voice_edit(WaveX::Protocol::VoiceEditSyncMessage* out);
bool inter_mcu_get_modulator(WaveX::Protocol::VoiceModSyncMessage* out);
esp_err_t inter_mcu_send_key_map(const WaveX::Protocol::VoiceKeyMapOpMessage& request);
void inter_mcu_store_key_map(const WaveX::Protocol::VoiceKeyMapSyncMessage& state);
bool inter_mcu_get_key_map(WaveX::Protocol::VoiceKeyMapSyncMessage* out);
esp_err_t inter_mcu_send_pad_sound(const WaveX::Protocol::VoicePadSoundOpMessage& request);
void inter_mcu_store_pad_sound(const WaveX::Protocol::VoicePadSoundSyncMessage& state);
bool inter_mcu_get_pad_sound(WaveX::Protocol::VoicePadSoundSyncMessage* out);
// Voice-addressed ops (SAVE, SET_NAME, SET_PAD_SAMPLE, GET_PAD_MAP, SET_TAGS,
// SET_MAP_MODE) carry a Voice slot + id; New/New Keyboard carry a Track.
esp_err_t inter_mcu_send_voice_edit(const WaveX::Protocol::VoiceOpMessage& request);
void inter_mcu_store_voice_map(const WaveX::Protocol::VoiceZoneSyncMessage& map);
bool inter_mcu_get_voice_map(WaveX::Protocol::VoiceZoneSyncMessage* out);

esp_err_t inter_mcu_send_seq_file_op(const WaveX::Protocol::SeqFileOpMessage& request);
esp_err_t inter_mcu_send_card_op(const WaveX::Protocol::CardOpMessage& request);
void inter_mcu_store_card_state(const WaveX::Protocol::CardStateMessage& state);
bool inter_mcu_get_card_state(WaveX::Protocol::CardStateMessage* out);
esp_err_t inter_mcu_send_card_cleanup_op(const WaveX::Protocol::CardCleanupOpMessage& request);
void inter_mcu_store_card_cleanup_state(const WaveX::Protocol::CardCleanupStateMessage& state);
bool inter_mcu_get_card_cleanup_state(WaveX::Protocol::CardCleanupStateMessage* out);
void inter_mcu_store_seq_file_status(const WaveX::Protocol::SeqFileStatusMessage& status);
bool inter_mcu_get_seq_file_status(WaveX::Protocol::SeqFileStatusMessage* out);

// Project session transactions; status is cached under the comm/UI lock.
esp_err_t inter_mcu_send_project_op(const WaveX::Protocol::ProjectOpMessage&);
esp_err_t inter_mcu_send_seq_slot_op(const WaveX::Protocol::SeqSlotOpMessage&);
void inter_mcu_store_seq_slot_status(const WaveX::Protocol::SeqSlotStatusMessage&);
bool inter_mcu_get_seq_slot_status(WaveX::Protocol::SeqSlotStatusMessage*);
void inter_mcu_store_project_status(const WaveX::Protocol::ProjectStatusMessage&);
esp_err_t inter_mcu_send_sample_file_op(const WaveX::Protocol::SampleFileOpMessage&);
void inter_mcu_store_sample_file_status(const WaveX::Protocol::SampleFileStatusMessage&);
bool inter_mcu_get_sample_file_status(WaveX::Protocol::SampleFileStatusMessage*);
bool inter_mcu_get_project_status(WaveX::Protocol::ProjectStatusMessage*);
// Moves each time a Project load or New completes on the backend. The UI task
// polls it to drop UI-only state that belonged to the previous Project.
uint32_t inter_mcu_project_load_revision();

esp_err_t inter_mcu_send_scene_op(const WaveX::Protocol::SceneOpMessage& request);
void inter_mcu_store_scene_status(const WaveX::Protocol::SceneStatusMessage& status);
bool inter_mcu_get_scene_status(WaveX::Protocol::SceneStatusMessage* out);

esp_err_t inter_mcu_send_seq_song_op(const WaveX::Protocol::SeqSongOpMessage& request);
void inter_mcu_store_seq_song_status(const WaveX::Protocol::SeqSongStatusMessage& status);
bool inter_mcu_get_seq_song_status(WaveX::Protocol::SeqSongStatusMessage* out);

// Request identities are allocated on the UI task; replies are copied under
// the mailbox lock and never invoke LVGL from the RX task.
uint32_t inter_mcu_request_sample_playhead(uint16_t sample_id, uint16_t generation);
void inter_mcu_store_sample_playhead(const WaveX::Protocol::SamplePlayheadMessage& status);
bool inter_mcu_get_sample_playhead(WaveX::Protocol::SamplePlayheadMessage* out);

// Bank snapshots cross from the link task as one locked value.
// Bank import of Presets (with their Voices) into the Preset and Voice Pools.
// The result arrives once, after the completion status; the Pool views remain
// the authority if it is lost.
esp_err_t inter_mcu_send_bank_import(const WaveX::Protocol::BankImportMessage&);
// Save as Bank; the outcome arrives as MSG_BANK_STATUS.
esp_err_t inter_mcu_send_bank_export(const WaveX::Protocol::BankExportMessage&);
void inter_mcu_store_bank_import_result(const WaveX::Protocol::BankImportResultMessage&);
bool inter_mcu_get_bank_import_result(WaveX::Protocol::BankImportResultMessage*);
esp_err_t inter_mcu_send_bank_op(const WaveX::Protocol::BankOpMessage&);
void inter_mcu_store_bank_status(const WaveX::Protocol::BankStatusMessage&);
bool inter_mcu_get_bank_status(WaveX::Protocol::BankStatusMessage*);
// Voice Pool slots (Pool view). The latest page and the latest command
// status are kept as one locked value each; readers match request IDs.
esp_err_t inter_mcu_request_pool_page(const WaveX::Protocol::PoolPageReqMessage&);
void inter_mcu_store_pool_page(const WaveX::Protocol::PoolPageMessage&);
bool inter_mcu_get_pool_page(WaveX::Protocol::PoolPageMessage*);
esp_err_t inter_mcu_send_pool_op(const WaveX::Protocol::PoolOpMessage&);
void inter_mcu_store_pool_status(const WaveX::Protocol::PoolStatusMessage&);
bool inter_mcu_get_pool_status(WaveX::Protocol::PoolStatusMessage*);
// Preset Pool slots (Voice/Preset roadmap Stage 6a): same shape as the Voice
// Pool above. The latest page, command status and edit reply are kept as one
// locked value each; readers match request IDs. A Voice reaches a Track only
// through a Preset, so the Voices page's Assign sends MSG_PRESET_OP.
esp_err_t inter_mcu_request_preset_page(const WaveX::Protocol::PresetPageReqMessage&);
void inter_mcu_store_preset_page(const WaveX::Protocol::PresetPageMessage&);
bool inter_mcu_get_preset_page(WaveX::Protocol::PresetPageMessage*);
esp_err_t inter_mcu_send_preset_op(const WaveX::Protocol::PresetOpMessage&);
void inter_mcu_store_preset_status(const WaveX::Protocol::PresetStatusMessage&);
bool inter_mcu_get_preset_status(WaveX::Protocol::PresetStatusMessage*);
esp_err_t inter_mcu_send_preset_edit(const WaveX::Protocol::PresetEditOpMessage&);
void inter_mcu_store_preset_edit_sync(const WaveX::Protocol::PresetEditSyncMessage&);
bool inter_mcu_get_preset_edit_sync(WaveX::Protocol::PresetEditSyncMessage*);

esp_err_t inter_mcu_request_seq_notes(const WaveX::Protocol::SeqPatternRequestMessage&);
void inter_mcu_store_seq_notes(const WaveX::Protocol::SeqNotesMessage&);
bool inter_mcu_get_seq_notes(WaveX::Protocol::SeqNotesMessage*);

esp_err_t inter_mcu_send_sample_seam_request(const WaveX::Protocol::SampleSeamRequest&);
void inter_mcu_store_sample_seam_status(const WaveX::Protocol::SampleSeamStatus&);
bool inter_mcu_get_sample_seam_status(WaveX::Protocol::SampleSeamStatus*);

esp_err_t inter_mcu_send_record_op(const WaveX::Protocol::RecordOpMessage&);
void inter_mcu_store_record_status(const WaveX::Protocol::RecordStatusMessage&);
bool inter_mcu_get_record_status(WaveX::Protocol::RecordStatusMessage*);

esp_err_t inter_mcu_send_voice_arp(const WaveX::Protocol::VoiceArpOpMessage& request);
void inter_mcu_store_voice_arp(const WaveX::Protocol::VoiceArpSyncMessage& state);
bool inter_mcu_get_voice_arp(WaveX::Protocol::VoiceArpSyncMessage* out);

esp_err_t inter_mcu_send_global_lfo(const WaveX::Protocol::GlobalLfoOpMessage&);
void inter_mcu_store_global_lfo(const WaveX::Protocol::GlobalLfoSyncMessage&);
bool inter_mcu_get_global_lfo(WaveX::Protocol::GlobalLfoSyncMessage*);

void inter_mcu_store_lock_notice(const WaveX::Protocol::SeqLockNoticeMessage&);
// Consume only notices received during the UI's observed backend boot.
bool inter_mcu_take_lock_notice(WaveX::Protocol::SeqLockNoticeMessage*, uint64_t backend_boot);

esp_err_t inter_mcu_send_browse_page_req(const WaveX::Protocol::BrowsePageRequest& request);

esp_err_t inter_mcu_send_usb_storage(const WaveX::Protocol::UsbStorageOpMessage& request);
void inter_mcu_store_usb_storage(const WaveX::Protocol::UsbStorageStatusMessage& status);
bool inter_mcu_get_usb_storage(WaveX::Protocol::UsbStorageStatusMessage* status);

esp_err_t inter_mcu_send_sample_process_op(const WaveX::Protocol::SampleProcessOpMessage&);
void inter_mcu_store_sample_process_status(const WaveX::Protocol::SampleProcessStatusMessage&);
bool inter_mcu_get_sample_process_status(WaveX::Protocol::SampleProcessStatusMessage*);

// Correlated resident Voice preview; callers service snapshots under the UI lock.
esp_err_t inter_mcu_send_voice_preview(const WaveX::Protocol::VoicePreviewOpMessage&);
void inter_mcu_store_voice_preview(const WaveX::Protocol::VoicePreviewStatusMessage&);
bool inter_mcu_get_voice_preview(WaveX::Protocol::VoicePreviewStatusMessage*);
