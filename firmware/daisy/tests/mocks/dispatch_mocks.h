#ifndef WAVEX_DISPATCH_MOCKS_H
#define WAVEX_DISPATCH_MOCKS_H

// Recording mocks for the message-dispatch host test
// (unit/comm/message_dispatch_test.cpp). dispatch_mocks.cpp provides the
// AudioEngine::On* / Comm::Process* / Comm::UartLinkSend symbols that
// daisy_inter_mcu_message_handlers.cpp links against, and records every
// call here so the test can assert that a wire message type actually
// reached its subsystem (code review C1: the note/control/sample-ctrl
// handlers were silent stubs and nothing could catch that).

#include "spi_protocol/protocol.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace WaveX {
namespace Test {

struct DispatchRecord {
    std::vector<WaveX::Protocol::NoteMessage> note_ons;
    std::vector<std::pair<uint16_t, uint8_t>> meta_page_requests;  // MSG_SAMPLE_META_PAGE_REQ
    std::vector<WaveX::Protocol::NoteMessage> note_offs;
    std::vector<WaveX::Protocol::ControlChangeMessage> control_changes;
    std::vector<WaveX::Protocol::MixOpMessage> mix_ops;
    std::vector<WaveX::Protocol::TrackOpMessage> track_ops;
    std::vector<WaveX::Protocol::SampleCtrlMessage> sample_ctrls;
    std::vector<WaveX::Protocol::EnvelopeReqMessage> envelope_reqs;
    std::vector<WaveX::Protocol::CvCalMessage> cv_cal_sets;
    std::vector<uint8_t> cv_cal_gets;
    std::vector<WaveX::Protocol::CvTestMessage> cv_tests;
    std::vector<WaveX::Protocol::SampleLoadMessage> sample_loads;
    std::vector<uint32_t> sample_load_request_ids;
    std::vector<WaveX::Protocol::SampleSelectMessage> selected_samples;
    std::vector<uint8_t> track_binding_requests;
    std::vector<uint16_t> unloaded_samples;
    std::vector<uint16_t> auditioned_samples;
    int get_sample_mem_status_calls = 0;

    std::vector<WaveX::Protocol::SeqTransportMessage> seq_transports;
    std::vector<WaveX::Protocol::SeqFileOpMessage> seq_file_ops;
    std::vector<WaveX::Protocol::CardOpMessage> card_ops;
    bool card_busy = false;
    bool sample_file_busy = false;
    bool usb_resident_playback = false;
    std::vector<WaveX::Protocol::UsbStorageOpMessage> usb_storage_ops;
    std::vector<WaveX::Protocol::SampleSeamRequest> sample_seams;
    std::vector<WaveX::Protocol::SampleFileOpMessage> sample_file_ops;
    bool project_busy = false;
    bool bank_busy = false;
    std::vector<WaveX::Protocol::BankOpMessage> bank_ops;
    std::vector<WaveX::Protocol::BankSlotOpMessage> bank_slot_ops;
    std::vector<WaveX::Protocol::BankImportMessage> bank_imports;
    std::vector<WaveX::Protocol::BankExportMessage> bank_exports;
    std::vector<WaveX::Protocol::PoolOpMessage> pool_ops;
    std::vector<WaveX::Protocol::PoolPageReqMessage> pool_pages;
    std::vector<WaveX::Protocol::PresetOpMessage> preset_ops;
    std::vector<WaveX::Protocol::PresetPageReqMessage> preset_pages;
    std::vector<WaveX::Protocol::PresetEditOpMessage> preset_edits;
    std::vector<WaveX::Protocol::MidiProgramMessage> midi_programs;
    std::vector<WaveX::Protocol::SeqSlotEditMessage> seq_slot_edits;
    std::vector<WaveX::Protocol::SeqPatternRequestMessage> seq_notes_requests;
    std::vector<WaveX::Protocol::SeqPatternRequestMessage> seq_slot_pages;
    std::vector<WaveX::Protocol::SeqSongOpMessage> seq_song_ops;
    std::vector<WaveX::Protocol::SceneOpMessage> scene_ops;
    std::vector<WaveX::Protocol::SamplePlayheadRequest> playhead_requests;
    std::vector<WaveX::Protocol::SeqSlotOpMessage> seq_slot_ops;
    std::vector<WaveX::Protocol::ProjectOpMessage> project_ops;
    std::vector<WaveX::Protocol::SeqPatternOpMessage> seq_pattern_ops;
    std::vector<WaveX::Protocol::SeqPatternRequestMessage> seq_pattern_requests;
    std::vector<WaveX::Protocol::MidiClockEventMessage> midi_clock_events;
    std::vector<WaveX::Protocol::MidiCcMessage> midi_ccs;
    std::vector<WaveX::Protocol::MidiPressureMessage> midi_pressures;
    std::vector<WaveX::Protocol::TrackStateRequest> track_state_requests;
    std::vector<WaveX::Protocol::VoiceModOpMessage> mod_ops;
    std::vector<WaveX::Protocol::AllocationOpMessage> allocation_ops;
    std::vector<WaveX::Protocol::VoiceEditOpMessage> edit_ops;
    std::vector<WaveX::Protocol::VoiceLfoOpMessage> lfo_ops;
    std::vector<WaveX::Protocol::VoiceArpOpMessage> arp_ops;
    std::vector<WaveX::Protocol::RecordOpMessage> record_ops;
    std::vector<WaveX::Protocol::VoiceOscOpMessage> osc_ops;
    std::vector<WaveX::Protocol::VoiceKeyMapOpMessage> key_map_ops;
    std::vector<WaveX::Protocol::VoicePadSoundOpMessage> pad_sound_ops;
    std::vector<WaveX::Protocol::VoiceOpMessage> voice_ops;

    struct BrowseCall {
        std::string path;
        size_t start_index;
        uint8_t max_entries;
        Protocol::BrowseFilter filter;
        uint32_t request_id;
    };
    std::vector<BrowseCall> browse_requests;
    std::vector<std::string> play_requests;
    std::vector<uint8_t> stop_requests;
    std::vector<uint32_t> play_index_requests;

    std::vector<WaveX::Protocol::SampleEditMessage> sample_edits;
    std::vector<uint16_t> meta_requests;
    std::vector<uint16_t> loop_gaps_ms;

    struct DiagSubscribeCall {
        bool enable;
        uint8_t interval_hz;
    };
    std::vector<DiagSubscribeCall> diag_subscribes;

    struct UartSend {
        uint16_t msg_type;
        uint16_t len;
    };
    std::vector<UartSend> uart_sends;

    void Clear() { *this = DispatchRecord{}; }

    // Total observable subsystem calls across every recorded kind. The
    // per-type tests assert on specific vectors; the malformed-payload sweep
    // needs the aggregate, because its assertion is "an undersized payload
    // reaches NO handler" without caring which one it would have reached.
    // Anything added above must be added here too, or the sweep silently
    // stops covering it. uart_sends is deliberately NOT counted: it records
    // replies rather than subsystem dispatches, and a handler is entitled to
    // answer a malformed request with an error frame.
    size_t TotalCalls() const {
        return note_ons.size() + note_offs.size() + control_changes.size() + sample_ctrls.size() +
               envelope_reqs.size() + cv_cal_sets.size() + cv_cal_gets.size() + cv_tests.size() +
               sample_loads.size() + selected_samples.size() + track_binding_requests.size() +
               unloaded_samples.size() + auditioned_samples.size() +
               static_cast<size_t>(get_sample_mem_status_calls) + seq_transports.size() +
               seq_notes_requests.size() + seq_slot_edits.size() + seq_slot_pages.size() +
               seq_slot_ops.size() + playhead_requests.size() + seq_song_ops.size() +
               scene_ops.size() + usb_storage_ops.size() + sample_seams.size() +
               sample_file_ops.size() + project_ops.size() + bank_ops.size() + pool_ops.size() +
               pool_pages.size() + preset_ops.size() + preset_pages.size() + preset_edits.size() +
               midi_programs.size() + seq_file_ops.size() + card_ops.size() +
               seq_pattern_ops.size() + seq_pattern_requests.size() + midi_clock_events.size() +
               midi_ccs.size() + voice_ops.size() + browse_requests.size() + play_requests.size() +
               stop_requests.size() + play_index_requests.size() + sample_edits.size() +
               meta_requests.size() + loop_gaps_ms.size() + diag_subscribes.size() +
               mix_ops.size() + track_ops.size();
    }
};

DispatchRecord& GetDispatchRecord();

}  // namespace Test
}  // namespace WaveX

#endif  // WAVEX_DISPATCH_MOCKS_H
