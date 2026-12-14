#pragma once
#include "../../../components/frontend_contracts/include/backend_session.h"
inline WaveX::Comm::SampleSessionSnapshot test_sample_session{1, 1};
inline WaveX::Comm::SampleSessionSnapshot inter_mcu_sample_session() {
    return test_sample_session;
}
#include "../../../components/frontend_contracts/include/note_source.h"
#include "../../../components/frontend_contracts/include/sample_mem_summary.h"
#include "esp_err.h"
#include "spi_protocol/protocol.h"
bool inter_mcu_backend_link_alive();
esp_err_t inter_mcu_request_mix_state(const WaveX::Protocol::MixStateRequest&);
esp_err_t inter_mcu_send_mix_op(uint8_t, uint8_t, uint16_t);
bool inter_mcu_get_mix_state(WaveX::Protocol::MixStateMessage*);

bool inter_mcu_get_mix_meters(WaveX::Protocol::MixMetersMessage*);
esp_err_t inter_mcu_send_project_op(const WaveX::Protocol::ProjectOpMessage&);
bool inter_mcu_get_project_status(WaveX::Protocol::ProjectStatusMessage*);

esp_err_t inter_mcu_send_seq_slot_op(const WaveX::Protocol::SeqSlotOpMessage&);
bool inter_mcu_get_seq_slot_status(WaveX::Protocol::SeqSlotStatusMessage*);
esp_err_t inter_mcu_send_scene_op(const WaveX::Protocol::SceneOpMessage& request);
bool inter_mcu_get_scene_status(WaveX::Protocol::SceneStatusMessage* out);
esp_err_t inter_mcu_send_seq_song_op(const WaveX::Protocol::SeqSongOpMessage& request);
bool inter_mcu_get_seq_song_status(WaveX::Protocol::SeqSongStatusMessage* out);
esp_err_t inter_mcu_send_seq_file_op(const WaveX::Protocol::SeqFileOpMessage& request);
bool inter_mcu_get_seq_file_status(WaveX::Protocol::SeqFileStatusMessage* out);

bool inter_mcu_get_sample_meta(uint16_t, WaveX::Protocol::SampleMetadata*);
size_t inter_mcu_get_sample_meta_page(WaveX::Protocol::SampleMetadata*,
                                      size_t,
                                      uint16_t*,
                                      uint16_t*);
bool inter_mcu_get_track_binding(uint8_t, WaveX::Protocol::TrackBindingMessage*);
inline bool inter_mcu_get_track_binding(uint8_t track,
                                        WaveX::Protocol::TrackBindingMessage* out,
                                        uint32_t) {
    return inter_mcu_get_track_binding(track, out);
}
esp_err_t inter_mcu_request_track_binding(uint8_t);
esp_err_t inter_mcu_request_seq_notes(const WaveX::Protocol::SeqPatternRequestMessage&);
bool inter_mcu_get_seq_notes(WaveX::Protocol::SeqNotesMessage*);
esp_err_t inter_mcu_request_track_state(const WaveX::Protocol::TrackStateRequest&);
bool inter_mcu_get_track_state(WaveX::Protocol::TrackStateMessage*);
esp_err_t inter_mcu_send_track_op(uint8_t, uint8_t, uint16_t);
esp_err_t inter_mcu_set_track_mix(const WaveX::Protocol::MixOpMessage&);
esp_err_t inter_mcu_request_sample_meta_page(uint16_t, uint8_t);
bool inter_mcu_get_sample_pool_count(uint16_t*, uint32_t);
esp_err_t inter_mcu_request_sample_mem_status();
uint32_t inter_mcu_sample_pool_revision();
uint32_t inter_mcu_sample_cache_revision();
esp_err_t inter_mcu_send_sample_select(uint16_t, uint8_t);
esp_err_t inter_mcu_send_sample_unload(uint16_t);

esp_err_t inter_mcu_send_bank_op(const WaveX::Protocol::BankOpMessage&);
bool inter_mcu_get_bank_status(WaveX::Protocol::BankStatusMessage*);
esp_err_t inter_mcu_send_bank_import(const WaveX::Protocol::BankImportMessage&);
esp_err_t inter_mcu_send_bank_export(const WaveX::Protocol::BankExportMessage&);
bool inter_mcu_get_bank_import_result(WaveX::Protocol::BankImportResultMessage*);
esp_err_t inter_mcu_request_pool_page(const WaveX::Protocol::PoolPageReqMessage&);
bool inter_mcu_get_pool_page(WaveX::Protocol::PoolPageMessage*);
esp_err_t inter_mcu_send_pool_op(const WaveX::Protocol::PoolOpMessage&);
bool inter_mcu_get_pool_status(WaveX::Protocol::PoolStatusMessage*);
esp_err_t inter_mcu_request_preset_page(const WaveX::Protocol::PresetPageReqMessage&);
bool inter_mcu_get_preset_page(WaveX::Protocol::PresetPageMessage*);
esp_err_t inter_mcu_send_preset_op(const WaveX::Protocol::PresetOpMessage&);
bool inter_mcu_get_preset_status(WaveX::Protocol::PresetStatusMessage*);
esp_err_t inter_mcu_send_preset_edit(const WaveX::Protocol::PresetEditOpMessage&);
bool inter_mcu_get_preset_edit_sync(WaveX::Protocol::PresetEditSyncMessage*);
void inter_mcu_get_sample_mem_status(WaveX::Protocol::SampleMemStatusMessage*);

esp_err_t inter_mcu_send_sample_file_op(const WaveX::Protocol::SampleFileOpMessage&);
bool inter_mcu_get_sample_file_status(WaveX::Protocol::SampleFileStatusMessage*);

esp_err_t inter_mcu_send_sample_seam_request(const WaveX::Protocol::SampleSeamRequest&);
void inter_mcu_store_sample_seam_status(const WaveX::Protocol::SampleSeamStatus&);
bool inter_mcu_get_sample_seam_status(WaveX::Protocol::SampleSeamStatus*);
esp_err_t inter_mcu_send_sample_edit(uint16_t,
                                     bool,
                                     int16_t,
                                     uint32_t,
                                     uint32_t,
                                     uint32_t,
                                     uint32_t,
                                     uint16_t,
                                     uint16_t,
                                     uint8_t = 0,
                                     uint8_t = 0,
                                     uint64_t = 0);
esp_err_t inter_mcu_send_sample_audition(uint16_t);
esp_err_t inter_mcu_send_sample_stop_req();
using wavex_sample_load_cb_t = void (*)(const WaveX::Protocol::SampleLoadReply&, void*);
void inter_mcu_set_sample_load_listener(wavex_sample_load_cb_t, void*);
esp_err_t inter_mcu_send_sample_load(const WaveX::Protocol::SampleLoadRequest&);

esp_err_t inter_mcu_request_sample_meta(uint16_t);

esp_err_t inter_mcu_send_record_op(const WaveX::Protocol::RecordOpMessage&);
bool inter_mcu_get_record_status(WaveX::Protocol::RecordStatusMessage*);

inline wavex_sample_mem_summary_t test_sample_mem{};
inline bool test_sample_mem_valid = false;
inline bool inter_mcu_get_sample_mem_summary(wavex_sample_mem_summary_t* out) {
    *out = test_sample_mem;
    return test_sample_mem_valid;
}

inline WaveX::Protocol::SeqLockNoticeMessage test_lock_notice;
inline uint64_t test_lock_notice_boot = 0;
inline bool test_lock_notice_pending = false;
inline bool inter_mcu_take_lock_notice(WaveX::Protocol::SeqLockNoticeMessage* out, uint64_t boot) {
    const bool pending = test_lock_notice_pending && boot && test_lock_notice_boot == boot;
    if (pending) {
        *out = test_lock_notice;
        test_lock_notice_pending = false;
    }
    return pending;
}

esp_err_t inter_mcu_send_voice_edit(const WaveX::Protocol::VoiceOpMessage&);
bool inter_mcu_get_voice_map(WaveX::Protocol::VoiceZoneSyncMessage*);

// Key Map (pad_map_page_test.cpp's keyboard_ == true case). Not needed by
// any other widget test yet, so it was not part of this stub until now.
esp_err_t inter_mcu_send_key_map(const WaveX::Protocol::VoiceKeyMapOpMessage&);
bool inter_mcu_get_key_map(WaveX::Protocol::VoiceKeyMapSyncMessage*);
esp_err_t inter_mcu_send_pad_sound(const WaveX::Protocol::VoicePadSoundOpMessage&);
bool inter_mcu_get_pad_sound(WaveX::Protocol::VoicePadSoundSyncMessage*);

esp_err_t inter_mcu_send_seq_transport(const WaveX::Protocol::SeqTransportMessage&);
esp_err_t inter_mcu_send_seq_slot_edit(const WaveX::Protocol::SeqSlotEditMessage&);
esp_err_t inter_mcu_request_seq_slot_page(const WaveX::Protocol::SeqPatternRequestMessage&);
bool inter_mcu_get_seq_slot_page(WaveX::Protocol::SeqSlotPageMessage*);
bool inter_mcu_get_seq_playhead(WaveX::Protocol::SeqPlayheadMessage*);
esp_err_t inter_mcu_send_control_change(uint8_t, uint8_t, uint16_t);
esp_err_t inter_mcu_send_note_on_track(uint8_t, uint8_t, uint8_t);
esp_err_t inter_mcu_send_note_off_track(uint8_t, uint8_t);

esp_err_t inter_mcu_send_voice_edit(const WaveX::Protocol::VoiceEditOpMessage&);
esp_err_t inter_mcu_send_modulator(const WaveX::Protocol::VoiceModOpMessage&);
bool inter_mcu_get_voice_edit(WaveX::Protocol::VoiceEditSyncMessage*);
bool inter_mcu_get_modulator(WaveX::Protocol::VoiceModSyncMessage*);
esp_err_t inter_mcu_send_oscillator(const WaveX::Protocol::VoiceOscOpMessage&);
bool inter_mcu_get_oscillator(WaveX::Protocol::VoiceOscSyncMessage*);
esp_err_t inter_mcu_send_voice_lfo(const WaveX::Protocol::VoiceLfoOpMessage&);
bool inter_mcu_get_voice_lfo(WaveX::Protocol::VoiceLfoSyncMessage*);

esp_err_t inter_mcu_send_allocation(const WaveX::Protocol::AllocationOpMessage& request);
bool inter_mcu_get_allocation(WaveX::Protocol::AllocationSyncMessage* out);

esp_err_t inter_mcu_send_global_lfo(const WaveX::Protocol::GlobalLfoOpMessage&);
bool inter_mcu_get_global_lfo(WaveX::Protocol::GlobalLfoSyncMessage*);

esp_err_t inter_mcu_send_usb_storage(const WaveX::Protocol::UsbStorageOpMessage&);
bool inter_mcu_get_usb_storage(WaveX::Protocol::UsbStorageStatusMessage*);

esp_err_t inter_mcu_send_sample_process_op(const WaveX::Protocol::SampleProcessOpMessage&);
void inter_mcu_store_sample_process_status(const WaveX::Protocol::SampleProcessStatusMessage&);
bool inter_mcu_get_sample_process_status(WaveX::Protocol::SampleProcessStatusMessage*);

void inter_mcu_retire_notes(WaveX::Comm::NoteSource);
esp_err_t inter_mcu_audition_note(uint8_t, uint8_t, uint8_t, WaveX::Comm::NoteSource);

esp_err_t inter_mcu_send_voice_arp(const WaveX::Protocol::VoiceArpOpMessage& request);
bool inter_mcu_get_voice_arp(WaveX::Protocol::VoiceArpSyncMessage* out);

esp_err_t inter_mcu_send_voice_preview(const WaveX::Protocol::VoicePreviewOpMessage&);
bool inter_mcu_get_voice_preview(WaveX::Protocol::VoicePreviewStatusMessage*);
