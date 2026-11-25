#include "daisy_inter_mcu_message_handlers.h"

#include <string.h>

#include "audio/audio_engine.h"
#include "comm/log_ring.h"
#include "config/link_config.h"
#include "config/logging_config.h"
#include "config/uart_debug_config.h"
#include "daisy_filesystem.h"
#include "daisy_seed.h"
#include "diag_push.h"
#include "mcu_link.h"
#include "spi_protocol/protocol.h"

#include "storage/card_service.hpp"

#if WAVEX_SPI_LINK_ENABLED
#include "daisy_spi_link.h"
#endif

namespace WaveX {
namespace Comm {

using namespace WaveX::Protocol;

// Forward declarations for message handler functions
static void HandleSyncMessage(const uint8_t* payload, size_t payload_size);
static void HandleControlChangeMessage(const uint8_t* payload, size_t payload_size);
static void HandleNoteMessage(const uint8_t* payload, size_t payload_size);
static void HandleNoteOffMessage(const uint8_t* payload, size_t payload_size);
static void HandleSampleLoadMessage(const uint8_t* payload, size_t payload_size);
static void HandleSampleDataMessage(const uint8_t* payload, size_t payload_size);
static void HandleSampleControlMessage(const uint8_t* payload, size_t payload_size);
static void HandleDataRequestMessage(const uint8_t* payload, size_t payload_size);
static void HandleMeterPushMessage(const uint8_t* payload, size_t payload_size);
static void HandleHeartbeatMessage(const uint8_t* payload, size_t payload_size);
static void HandleDiagSubscribeMessage(const uint8_t* payload, size_t payload_size);
static void HandleSampleEditMessage(const uint8_t* payload, size_t payload_size);
static void HandleSampleMetaReqMessage(const uint8_t* payload, size_t payload_size);
static void HandleMixOpMessage(const uint8_t* payload, size_t payload_size);
static void HandleTrackOpMessage(const uint8_t* payload, size_t payload_size);
static void HandleSampleSelectMessage(const uint8_t* payload, size_t payload_size);
static void HandleSampleUnloadMessage(const uint8_t* payload, size_t payload_size);
static void HandleTrackBindingReqMessage(const uint8_t* payload, size_t payload_size);
static void HandleSampleMetaPageReqMessage(const uint8_t* payload, size_t payload_size);
static void HandleEnvelopeReqMessage(const uint8_t* payload, size_t payload_size);
static void HandleStatusRequestMessage(const uint8_t* payload, size_t payload_size);
static void HandleBrowseRequestMessage(const uint8_t* payload, size_t payload_size);
static void HandleBrowseResponseMessage(const uint8_t* payload, size_t payload_size);
static void HandleSamplePlayRequestMessage(const uint8_t* payload, size_t payload_size);
static void HandleSampleStopRequestMessage(const uint8_t* payload, size_t payload_size);
static void HandleSampleStatusMessage(const uint8_t* payload, size_t payload_size);
static void HandleSamplePlayIndexRequestMessage(const uint8_t* payload, size_t payload_size);
static void HandleSampleGetPathRequestMessage(const uint8_t* payload, size_t payload_size);
static void HandleSampleGetPathResponseMessage(const uint8_t* payload, size_t payload_size);
static void HandleAckMessage(const uint8_t* payload, size_t payload_size);
static void HandleCvCalSetMessage(const uint8_t* payload, size_t payload_size);
static void HandleCvCalGetMessage(const uint8_t* payload, size_t payload_size);
static void HandleCvTestMessage(const uint8_t* payload, size_t payload_size);
static void HandleSeqTransportMessage(const uint8_t* payload, size_t payload_size);
static void HandleSeqFileOpMessage(const uint8_t* payload, size_t payload_size);
static void HandleSeqPatternRequestMessage(const uint8_t* payload, size_t payload_size);
static void HandleSeqPatternOpMessage(const uint8_t* payload, size_t payload_size);
static void HandleMidiClockEventMessage(const uint8_t* payload, size_t payload_size);
static void HandleMidiCcMessage(const uint8_t* payload, size_t payload_size);
static void HandleMidiPressureMessage(const uint8_t* payload, size_t payload_size);
static void HandleVoiceOpMessage(const uint8_t* payload, size_t payload_size);
static void HandleErrorMessage(const uint8_t* payload, size_t payload_size);

// Message dispatcher - transport agnostic (works with both SPI and UART)
void ProcessInterMcuMessage(uint8_t msg_type,
                            uint16_t sequence_number,
                            const uint8_t* payload,
                            size_t payload_size) {
    // The engine owns busy refusal and echoes the typed request ID. Dispatch
    // before broad storage gates so a rejected load still gets a correlated reply.
    if (msg_type == MSG_SAMPLE_LOAD_REQ) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        SampleLoadRequest request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidSampleLoadRequest(request))
                AudioEngine::OnSampleLoad(request.sample, request.request_id);
        }
#endif
        return;
    }
    if (msg_type == MSG_SAMPLE_PLAYHEAD) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        SamplePlayheadRequest request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidSamplePlayheadRequest(request))
                AudioEngine::OnSamplePlayheadRequest(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_SEQ_SONG_OP) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        SeqSongOpMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidSeqSongOp(request))
                AudioEngine::OnSongOp(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_SCENE_OP) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        SceneOpMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidSceneOp(request))
                AudioEngine::OnSceneOp(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_SEQ_NOTES) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        SeqPatternRequestMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidSeqNotesRequest(request))
                AudioEngine::OnSeqNotesRequest(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_SEQ_SLOT_PAGE) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        SeqPatternRequestMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidSeqPatternRequest(request))
                AudioEngine::OnSeqSlotPageRequest(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_SEQ_SLOT_EDIT) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        SeqSlotEditMessage request;
        if (!AudioEngine::ProjectBusy() && !AudioEngine::BankBusy() &&
            !Storage::CardService::Busy() && payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidSeqSlotEdit(request))
                AudioEngine::OnSeqSlotEdit(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_SEQ_SLOT_OP) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        SeqSlotOpMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidSeqSlotOp(request))
                AudioEngine::OnPatternSlotOp(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_MIDI_PROGRAM) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        MidiProgramMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidMidiProgram(request))
                AudioEngine::OnMidiProgram(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_BANK_IMPORT) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        BankImportMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidBankImport(request))
                AudioEngine::OnBankImport(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_BANK_EXPORT) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        BankExportMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidBankExport(request))
                AudioEngine::OnBankExport(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_POOL_OP) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        PoolOpMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidPoolOp(request))
                AudioEngine::OnPoolOp(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_POOL_PAGE_REQ) {  // read-only; answered even while jobs run
#if WAVEX_AUDIO_ENGINE_ENABLED
        PoolPageReqMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidPoolPageReq(request))
                AudioEngine::OnPoolPageReq(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_PRESET_OP) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        PresetOpMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidPresetOp(request))
                AudioEngine::OnPresetOp(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_PRESET_PAGE_REQ) {  // read-only; answered even while jobs run
#if WAVEX_AUDIO_ENGINE_ENABLED
        PresetPageReqMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidPresetPageReq(request))
                AudioEngine::OnPresetPageReq(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_VOICE_PREVIEW_OP) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        VoicePreviewOpMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            AudioEngine::OnVoicePreviewOp(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_PRESET_EDIT_OP) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        PresetEditOpMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidPresetEditOp(request))
                AudioEngine::OnPresetEditOp(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_BANK_OP) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        BankOpMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidBankOp(request))
                AudioEngine::OnBankOp(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_SAMPLE_SEAM_REQ) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        SampleSeamRequest request;
        if (payload && payload_size == sizeof(request)) {
            memcpy(&request, payload, sizeof(request));
            if (IsValidSampleSeamRequest(request) &&
                AcceptSampleSession(request.expected.backend_session)) {
                // The wire boundary validates boot identity. The sample engine
                // compares the edit against its boot-local, nonpersistent record.
                request.expected.backend_session = 0;
                WaveX::AudioEngine::OnSampleSeam(request);
            }
        }
#endif
        return;
    }
    if (msg_type == MSG_USB_STORAGE_OP) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        UsbStorageOpMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidUsbStorageOp(request))
                AudioEngine::OnUsbStorageOp(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_REC_OP) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        RecordOpMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidRecordOp(request))
                AudioEngine::OnRecordOp(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_SAMPLE_PROCESS_OP) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        SampleProcessOpMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidSampleProcessOp(request))
                AudioEngine::OnSampleProcessOp(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_SAMPLE_FILE_OP) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        SampleFileOpMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidSampleFileOp(request))
                AudioEngine::OnSampleFileOp(request);
        }
#endif
        return;
    }
    if (msg_type == MSG_PROJECT_OP) {
#if WAVEX_AUDIO_ENGINE_ENABLED
        ProjectOpMessage request;
        if (payload && payload_size == sizeof(request)) {
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidProjectOp(request))
                AudioEngine::OnProjectOp(request);
        }
#endif
        return;
    }
#if WAVEX_AUDIO_ENGINE_ENABLED
    bool project_stop = false;
    if (msg_type == MSG_SEQ_TRANSPORT && payload && payload_size == sizeof(SeqTransportMessage)) {
        SeqTransportMessage transport;
        std::memcpy(&transport, payload, sizeof(transport));
        project_stop = transport.command == SEQ_TRANSPORT_STOP;
    }
    // Sample saves leave resident voices sounding and do not change routing.
    // Keep expression/reset delivery live so a released wheel cannot stick.
    const bool sample_expression = !AudioEngine::ProjectBusy() && !AudioEngine::BankBusy() &&
                                   (msg_type == MSG_MIDI_CC || msg_type == MSG_MIDI_PRESSURE);
    const bool resident_performance =
        (AudioEngine::UsbResidentPlaybackAllowed() || AudioEngine::SampleProcessBusy()) &&
        !AudioEngine::ProjectBusy() && !AudioEngine::BankBusy() &&
        (msg_type == MSG_NOTE_ON || msg_type == MSG_SEQ_TRANSPORT || msg_type == MSG_VOICE_ARP_OP);
    // Project/Bank ownership freezes edits, notes and competing SD operations.
    // Releases and readback remain available; polling cannot replay a job.
    if ((AudioEngine::ProjectBusy() || AudioEngine::BankBusy() || AudioEngine::SampleFileBusy()) &&
        !project_stop && !sample_expression && !resident_performance && msg_type != MSG_HEARTBEAT &&
        msg_type != MSG_STATUS_REQUEST && msg_type != MSG_NOTE_OFF &&
        msg_type != MSG_MIX_STATE_REQ && msg_type != MSG_TRACK_STATE_REQ &&
        msg_type != MSG_VOICE_ARP_OP && msg_type != MSG_SEQ_PATTERN_SYNC &&
        msg_type != MSG_TRACK_BINDING_REQ && msg_type != MSG_MIDI_CLOCK_EVENT)
        return;
#endif
    if (msg_type == MSG_CARD_OP) {
        if (payload && payload_size == sizeof(CardOpMessage)) {
            CardOpMessage request;
            std::memcpy(&request, payload, sizeof(request));
            if (IsValidCardOp(request))
                Storage::CardService::Request(request);
        }
        return;
    }
    // Maintenance owns the card and audio stop boundary. Do not queue new
    // playback or storage operations behind an accepted format request.
    if (Storage::CardService::Busy() && msg_type != MSG_HEARTBEAT)
        return;
#if WAVEX_MCU_LINK_PACKET_DEBUG && WAVEX_DAISY_HOT_PATH_LOGGING
    // Per-message tracing: compile-gated (review M5 - this ran unconditionally
    // for every frame, including 20 Hz meter pushes, over blocking USB-CDC).
    if (s_hw) {
        WAVEX_HOT_PATH_LOG(
            "DAISY: Processing message - msg_type=0x%02X, seq=%u, payload_size=%d bytes",
            msg_type,
            sequence_number,
            static_cast<int>(payload_size));
        if (payload && payload_size > 0) {
            char hex[3 * 8 + 1] = {0};
            int pos = 0;
            const size_t preview = payload_size < 8 ? payload_size : 8;
            for (size_t i = 0; i < preview; ++i) {
                pos += snprintf(hex + pos, sizeof(hex) - pos, "%02X ", payload[i]);
            }
            WAVEX_HOT_PATH_LOG("DAISY: Payload bytes: %s", hex);
        }
    }
#else
    (void)sequence_number;
#endif

    switch (msg_type) {
        case MSG_SYNC:
            HandleSyncMessage(payload, payload_size);
            break;
        case MSG_CONTROL_CHANGE:
            HandleControlChangeMessage(payload, payload_size);
            break;
        case MSG_MIX_OP:
            HandleMixOpMessage(payload, payload_size);
            break;
        case MSG_MIX_STATE_REQ: {
            MixStateRequest request{};
            if (payload && payload_size == sizeof(request)) {
                std::memcpy(&request, payload, sizeof(request));
                WaveX::AudioEngine::OnMixStateRequest(request);
            }
        } break;
        case MSG_TRACK_STATE_REQ: {
            TrackStateRequest request{};
            if (payload && payload_size == sizeof(request)) {
                std::memcpy(&request, payload, sizeof(request));
                WaveX::AudioEngine::OnTrackStateRequest(request);
            }
        } break;
        case MSG_TRACK_OP:
            HandleTrackOpMessage(payload, payload_size);
            break;
        case MSG_NOTE_ON:
            HandleNoteMessage(payload, payload_size);
            break;
        case MSG_NOTE_OFF:
            HandleNoteOffMessage(payload, payload_size);
            break;
        case MSG_SAMPLE_LOAD:
            HandleSampleLoadMessage(payload, payload_size);
            break;
        case MSG_SAMPLE_DATA:
            HandleSampleDataMessage(payload, payload_size);
            break;
        case MSG_SAMPLE_CTRL:
            HandleSampleControlMessage(payload, payload_size);
            break;
        case MSG_DATA_REQUEST:
            HandleDataRequestMessage(payload, payload_size);
            break;
        case MSG_METER_PUSH:
            HandleMeterPushMessage(payload, payload_size);
            break;
        case MSG_STATUS_REQUEST:
            HandleStatusRequestMessage(payload, payload_size);
            break;
        case MSG_HEARTBEAT:
            HandleHeartbeatMessage(payload, payload_size);
            break;
        case MSG_BROWSE_PAGE_REQ: {
            BrowsePageRequest request;
            if (payload_size != sizeof(request))
                break;
            memcpy(&request, payload, sizeof(request));
            if (IsValidBrowsePageRequest(request))
                WaveX::Comm::ProcessBrowseRequest(
                    request.path, request.start_index, 20, request.filter, request.request_id);
            break;
        }
        case MSG_BROWSE_REQ:
            HandleBrowseRequestMessage(payload, payload_size);
            break;
        case MSG_BROWSE_RESP:
            HandleBrowseResponseMessage(payload, payload_size);
            break;
        case MSG_SAMPLE_PLAY_REQ:
            HandleSamplePlayRequestMessage(payload, payload_size);
            break;
        case MSG_SAMPLE_STOP_REQ:
            HandleSampleStopRequestMessage(payload, payload_size);
            break;
        case MSG_SAMPLE_STATUS:
            HandleSampleStatusMessage(payload, payload_size);
            break;
        case MSG_SAMPLE_EDIT_SET:
            HandleSampleEditMessage(payload, payload_size);
            break;
        case MSG_SAMPLE_SELECT:
            HandleSampleSelectMessage(payload, payload_size);
            break;
        case MSG_SAMPLE_AUDITION: {
            if (!payload || payload_size != sizeof(SampleAuditionMessage)) {
                break;
            }
            SampleAuditionMessage msg;
            std::memcpy(&msg, payload, sizeof(msg));
            if (!WaveX::AudioEngine::AuditionSample(msg.sample_id)) {
                ErrorMessage error;
                error.code = 1;
                detail::CopyWireString(error.msg, sizeof(error.msg), "Sample audition failed");
                WaveX::Comm::LinkSend(MSG_ERROR, &error, sizeof(error));
            }
            break;
        }
        case MSG_SAMPLE_UNLOAD:
            HandleSampleUnloadMessage(payload, payload_size);
            break;
        case MSG_TRACK_BINDING_REQ:
            HandleTrackBindingReqMessage(payload, payload_size);
            break;
        case MSG_SAMPLE_META_REQ:
            HandleSampleMetaReqMessage(payload, payload_size);
            break;
        case MSG_SAMPLE_META_PAGE_REQ:
            HandleSampleMetaPageReqMessage(payload, payload_size);
            break;
        case MSG_ENVELOPE_REQ:
            HandleEnvelopeReqMessage(payload, payload_size);
            break;
        case MSG_DIAG_SUBSCRIBE:
            HandleDiagSubscribeMessage(payload, payload_size);
            break;
        case MSG_SAMPLE_PLAY_INDEX_REQ:
            HandleSamplePlayIndexRequestMessage(payload, payload_size);
            break;
        case MSG_SAMPLE_GET_PATH_REQ:
            HandleSampleGetPathRequestMessage(payload, payload_size);
            break;
        case MSG_SAMPLE_GET_PATH_RESP:
            HandleSampleGetPathResponseMessage(payload, payload_size);
            break;
        case MSG_ACK:
            HandleAckMessage(payload, payload_size);
            break;
        case MSG_CV_CAL_SET:
            HandleCvCalSetMessage(payload, payload_size);
            break;
        case MSG_CV_CAL_GET:
            HandleCvCalGetMessage(payload, payload_size);
            break;
        case MSG_CV_TEST:
            HandleCvTestMessage(payload, payload_size);
            break;
        case MSG_SEQ_TRANSPORT:
            HandleSeqTransportMessage(payload, payload_size);
            break;
        case MSG_SEQ_FILE_OP:
            HandleSeqFileOpMessage(payload, payload_size);
            break;
        case MSG_SEQ_PATTERN_SYNC:
            HandleSeqPatternRequestMessage(payload, payload_size);
            break;
        case MSG_SEQ_PATTERN_OP:
            HandleSeqPatternOpMessage(payload, payload_size);
            break;
        case MSG_MIDI_CLOCK_EVENT:
            HandleMidiClockEventMessage(payload, payload_size);
            break;
        case MSG_MIDI_PRESSURE:
            HandleMidiPressureMessage(payload, payload_size);
            break;
        case MSG_MIDI_CC:
            HandleMidiCcMessage(payload, payload_size);
            break;
        case MSG_VOICE_MOD_OP:
#if WAVEX_AUDIO_ENGINE_ENABLED
            if (payload && payload_size == sizeof(VoiceModOpMessage)) {
                VoiceModOpMessage msg;
                memcpy(&msg, payload, sizeof(msg));
                WaveX::AudioEngine::OnModOp(msg);
            }
#endif
            break;
        case MSG_ALLOC_OP:
#if WAVEX_AUDIO_ENGINE_ENABLED
            if (payload && payload_size == sizeof(AllocationOpMessage)) {
                AllocationOpMessage msg;
                memcpy(&msg, payload, sizeof(msg));
                WaveX::AudioEngine::OnAllocationOp(msg);
            }
#endif
            break;
        case MSG_VOICE_EDIT_OP:
#if WAVEX_AUDIO_ENGINE_ENABLED
            if (payload && payload_size == sizeof(VoiceEditOpMessage)) {
                VoiceEditOpMessage msg;
                memcpy(&msg, payload, sizeof(msg));
                WaveX::AudioEngine::OnEditOp(msg);
            }
#endif
            break;
        case MSG_GLOBAL_LFO_OP:
#if WAVEX_AUDIO_ENGINE_ENABLED
            if (payload && payload_size == sizeof(GlobalLfoOpMessage)) {
                GlobalLfoOpMessage msg;
                memcpy(&msg, payload, sizeof(msg));
                WaveX::AudioEngine::OnGlobalLfoOp(msg);
            }
#endif
            break;
        case MSG_VOICE_ARP_OP:
#if WAVEX_AUDIO_ENGINE_ENABLED
            if (payload && payload_size == sizeof(VoiceArpOpMessage)) {
                VoiceArpOpMessage msg;
                memcpy(&msg, payload, sizeof(msg));
                WaveX::AudioEngine::OnArpOp(msg);
            }
#endif
            break;
        case MSG_VOICE_LFO_OP:
#if WAVEX_AUDIO_ENGINE_ENABLED
            if (payload && payload_size == sizeof(VoiceLfoOpMessage)) {
                VoiceLfoOpMessage msg;
                memcpy(&msg, payload, sizeof(msg));
                WaveX::AudioEngine::OnLfoOp(msg);
            }
#endif
            break;
        case MSG_VOICE_OSC_OP:
#if WAVEX_AUDIO_ENGINE_ENABLED
            if (payload && payload_size == sizeof(VoiceOscOpMessage)) {
                VoiceOscOpMessage msg;
                memcpy(&msg, payload, sizeof(msg));
                WaveX::AudioEngine::OnOscOp(msg);
            }
#endif
            break;
        case MSG_VOICE_KEY_MAP_OP:
#if WAVEX_AUDIO_ENGINE_ENABLED
            if (payload && payload_size == sizeof(VoiceKeyMapOpMessage)) {
                VoiceKeyMapOpMessage msg;
                memcpy(&msg, payload, sizeof(msg));
                WaveX::AudioEngine::OnKeyMapOp(msg);
            }
#endif
            break;
        case MSG_VOICE_PAD_SOUND_OP:
#if WAVEX_AUDIO_ENGINE_ENABLED
            if (payload && payload_size == sizeof(VoicePadSoundOpMessage)) {
                VoicePadSoundOpMessage msg;
                memcpy(&msg, payload, sizeof(msg));
                WaveX::AudioEngine::OnPadSoundOp(msg);
            }
#endif
            break;
        case MSG_VOICE_OP:
            HandleVoiceOpMessage(payload, payload_size);
            break;
        case MSG_ERROR:
            HandleErrorMessage(payload, payload_size);
            break;
        default:
            if (s_hw) {
                WAVEX_HOT_PATH_LOG("DAISY: Unknown message type: 0x%02X", msg_type);
            }
            break;
    }
}

// ---- Individual handler implementations ----

static void HandleSyncMessage(const uint8_t*, size_t) {}

// NOTE_ON/NOTE_OFF/CONTROL_CHANGE/SAMPLE_CTRL were log-only stubs until
// 2026-07-05 - the engine side (SPSC note queue -> VoiceManager) existed
// and was host-tested, but no wire message ever reached it (code review
// C1). These four now dispatch like the SAMPLE_LOAD handler
// below always did; tests/unit/comm/message_dispatch_test.cpp pins every
// routed type to its observable engine call so a stub can't silently
// reappear.

static void HandleControlChangeMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::ControlChangeMessage)) {
        UART_LOGE("daisy_msg", "CONTROL_CHANGE payload size wrong (%d)", (int)payload_size);
        return;
    }
#if WAVEX_AUDIO_ENGINE_ENABLED
    // memcpy: the payload is a byte buffer with no alignment guarantee.
    WaveX::Protocol::ControlChangeMessage msg_copy;
    std::memcpy(&msg_copy, payload, sizeof(msg_copy));
    const auto* msg = &msg_copy;
    WaveX::AudioEngine::OnControlChange(*msg);
#endif
}

static void HandleNoteMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::NoteMessage)) {
        UART_LOGE("daisy_msg", "NOTE_ON payload size wrong (%d)", (int)payload_size);
        return;
    }
    // memcpy: the payload is a byte buffer with no alignment guarantee.
    WaveX::Protocol::NoteMessage msg_copy;
    std::memcpy(&msg_copy, payload, sizeof(msg_copy));
    const auto* msg = &msg_copy;
    // A valid frame CRC does not validate MIDI values. In particular, the
    // engine's release-overflow bitmap has exactly 128 note bits per Track.
    if (msg->note > 127 || msg->velocity > 127 || (msg->channel & 0x70u) != 0) {
        return;
    }

    // Received-note diagnostics use counters; per-note text is opt-in.
    WAVEX_HOT_PATH_LOG("RX NOTE_ON note=%u vel=%u ch=%u",
                       (unsigned)msg->note,
                       (unsigned)msg->velocity,
                       (unsigned)msg->channel);
#if WAVEX_AUDIO_ENGINE_ENABLED
    WaveX::AudioEngine::OnNoteOn(*msg);
#else
    WAVEX_HOT_PATH_LOG("  -> ignored: WAVEX_AUDIO_ENGINE_ENABLED is 0");
#endif
}

static void HandleNoteOffMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::NoteMessage)) {
        UART_LOGE("daisy_msg", "NOTE_OFF payload size wrong (%d)", (int)payload_size);
        return;
    }
    // memcpy: the payload is a byte buffer with no alignment guarantee.
    WaveX::Protocol::NoteMessage msg_copy;
    std::memcpy(&msg_copy, payload, sizeof(msg_copy));
    const auto* msg = &msg_copy;
    if (msg->note > 127 || msg->velocity > 127 || (msg->channel & 0x70u) != 0) {
        return;
    }
    WAVEX_HOT_PATH_LOG("RX NOTE_OFF note=%u ch=%u", (unsigned)msg->note, (unsigned)msg->channel);
#if WAVEX_AUDIO_ENGINE_ENABLED
    WaveX::AudioEngine::OnNoteOff(*msg);
#endif
}

static void HandleSampleLoadMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::SampleLoadMessage)) {
        if (s_hw) {
            WAVEX_HOT_PATH_LOG(
                "DAISY: Invalid payload size for SampleLoadMessage: %d (expected %d)",
                (int)payload_size,
                (int)sizeof(WaveX::Protocol::SampleLoadMessage));
        }
        return;
    }

    // A CRC-valid fixed-size payload can still fill the path field without a
    // terminator. Copy at the dispatch boundary so every downstream C-string
    // consumer (logging, FatFS, prefix checks) sees a bounded path. memcpy also
    // avoids binding a packed struct reference to a byte-aligned payload.
    WaveX::Protocol::SampleLoadMessage msg;
    memcpy(&msg, payload, sizeof(msg));
    msg.path[sizeof(msg.path) - 1] = '\0';
    WaveX::AudioEngine::OnSampleLoad(msg);
}

// MSG_SAMPLE_DATA (push sample bytes over the link) is not implemented:
// the engine-side receiver was unreachable dead code and was removed
// (review C2). Samples load from the Daisy's own SD card (MSG_SAMPLE_LOAD).
// The message id stays reserved in protocol.h.
static void HandleSampleDataMessage(const uint8_t* payload, size_t payload_size) {
    (void)payload;
    (void)payload_size;  // only read by UART_LOGW, which compiles away
    UART_LOGW("daisy_msg",
              "MSG_SAMPLE_DATA ignored (%d bytes) - not implemented (review C2)",
              (int)payload_size);
}

static void HandleSampleControlMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::SampleCtrlMessage)) {
        UART_LOGE("daisy_msg", "SAMPLE_CTRL payload size wrong (%d)", (int)payload_size);
        return;
    }
#if WAVEX_AUDIO_ENGINE_ENABLED
    // memcpy, not reinterpret_cast: SampleCtrlMessage carries a float, and
    // the payload pointer is only byte-aligned.
    WaveX::Protocol::SampleCtrlMessage msg;
    memcpy(&msg, payload, sizeof(msg));
    WaveX::AudioEngine::OnSampleCtrl(msg);
#endif
}

static void HandleEnvelopeReqMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(EnvelopeReqMessage)) {
        if (s_hw) {
            WAVEX_HOT_PATH_LOG("DAISY: EnvelopeReq invalid size %d (expected %d)",
                               (int)payload_size,
                               (int)sizeof(EnvelopeReqMessage));
        }
        return;
    }

    EnvelopeReqMessage req{};
    memcpy(&req, payload, sizeof(req));
    if (!AcceptSampleSession(req.backend_session))
        return;

#if WAVEX_AUDIO_ENGINE_ENABLED
    WaveX::AudioEngine::OnEnvelopeReq(req);
#else
    if (s_hw) {
        WAVEX_HOT_PATH_LOG("DAISY: Audio engine disabled; cannot process envelope req");
    }
#endif
}

static void HandleDataRequestMessage(const uint8_t*, size_t) {}

static void HandleMeterPushMessage(const uint8_t*, size_t) {}

static void HandleHeartbeatMessage(const uint8_t*, size_t) {}

static void HandleSampleSelectMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::SampleSelectMessage)) {
        UART_LOGE("daisy_msg", "SAMPLE_SELECT payload size wrong (%d)", (int)payload_size);
        return;
    }
    // memcpy: the payload is a byte buffer with no alignment guarantee.
    WaveX::Protocol::SampleSelectMessage msg_copy;
    std::memcpy(&msg_copy, payload, sizeof(msg_copy));
    const auto* msg = &msg_copy;
#if WAVEX_AUDIO_ENGINE_ENABLED
    WaveX::AudioEngine::SelectSample(msg->sample_id, msg->slot);
#else
    (void)msg;
#endif
}

static void HandleSampleUnloadMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::SampleUnloadMessage)) {
        UART_LOGE("daisy_msg", "SAMPLE_UNLOAD payload size wrong (%d)", (int)payload_size);
        return;
    }
    // memcpy: the payload is a byte buffer with no alignment guarantee.
    WaveX::Protocol::SampleUnloadMessage msg_copy;
    std::memcpy(&msg_copy, payload, sizeof(msg_copy));
    const auto* msg = &msg_copy;
#if WAVEX_AUDIO_ENGINE_ENABLED
    if (WaveX::AudioEngine::UnloadSample(msg->sample_id)) {
        // Tell the frontend what is left, so its list cannot drift from RAM.
        //
        // The metadata push alone cannot do that. MSG_SAMPLE_META only ever
        // describes a sample that exists, so pushing the remainder is silent
        // about what was removed - and unloading the last sample pushes nothing
        // at all. The frontend's meta cache is add/update-only and would keep
        // the freed entry forever, which is exactly why Unload appeared to do
        // nothing while the backend really had freed the memory.
        //
        // The status message is what carries a count and the full resident set,
        // so it is the one that can express a deletion. Send it unsolicited
        // here rather than waiting for the frontend's next poll, so the row
        // disappears when the user presses the key instead of up to a second
        // later.
        WaveX::AudioEngine::PushAllSampleMeta(0);
        WaveX::Protocol::SampleMemStatusMessage status{};
        WaveX::AudioEngine::GetSampleMemStatus(status);
        WaveX::Comm::LinkSend(WaveX::Protocol::MSG_STATUS_RESPONSE, &status, sizeof(status));
    }
#else
    (void)msg;
#endif
}

static void HandleTrackBindingReqMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(TrackBindingReqMessage)) {
        UART_LOGE("daisy_msg", "TRACK_BINDING_REQ payload size wrong (%d)", (int)payload_size);
        return;
    }
#if WAVEX_AUDIO_ENGINE_ENABLED
    // memcpy: the payload is a byte buffer with no alignment guarantee.
    TrackBindingReqMessage msg_copy;
    std::memcpy(&msg_copy, payload, sizeof(msg_copy));
    const auto* msg = &msg_copy;
    WaveX::AudioEngine::PushTrackBinding(msg->track);
#endif
}

static void HandleSampleMetaPageReqMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(SampleMetaPageReqMessage)) {
        UART_LOGE("daisy_msg", "SAMPLE_META_PAGE_REQ payload size wrong (%d)", (int)payload_size);
        return;
    }
#if WAVEX_AUDIO_ENGINE_ENABLED
    SampleMetaPageReqMessage msg;
    memcpy(&msg, payload, sizeof(msg));
    WaveX::AudioEngine::RequestSampleMetaPage(msg.first, msg.count);
#endif
}

static void HandleSampleEditMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(SampleEditMessage)) {
        return;
    }
    SampleEditMessage msg;
    memcpy(&msg, payload, sizeof(msg));
    if (!AcceptSampleSession(msg.backend_session))
        return;
    WaveX::AudioEngine::SetEditParams(msg.sample_id,
                                      msg.loop_enabled != 0,
                                      msg.gain_db_x10,
                                      msg.start_frame,
                                      msg.end_frame,
                                      msg.loop_start,
                                      msg.loop_end,
                                      msg.fade_in_ms,
                                      msg.fade_out_ms,
                                      msg.loop_crossfade_ms,
                                      msg.channel_mode);
}

static void HandleMixOpMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(MixOpMessage)) {
        return;
    }
    MixOpMessage msg;
    memcpy(&msg, payload, sizeof(msg));
    WaveX::AudioEngine::OnMixOp(msg);
}

static void HandleTrackOpMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(TrackOpMessage)) {
        return;
    }
    TrackOpMessage msg;
    memcpy(&msg, payload, sizeof(msg));
    if (IsValidTrackOp(msg))
        WaveX::AudioEngine::OnTrackOp(msg);
}

static void HandleSampleMetaReqMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(SampleMetaReqMessage)) {
        return;
    }
    SampleMetaReqMessage msg;
    memcpy(&msg, payload, sizeof(msg));
    // 0 = every loaded sample, so the frontend can repopulate after its own
    // restart without the backend tracking who has seen what.
    WaveX::AudioEngine::PushAllSampleMeta(msg.sample_id);
}

static void HandleDiagSubscribeMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(DiagSubscribeMessage)) {
        return;
    }
    DiagSubscribeMessage msg;
    memcpy(&msg, payload, sizeof(msg));
    WaveX::Comm::DiagSubscribe(msg.enable != 0, msg.interval_hz);
}

static void HandleStatusRequestMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::StatusRequestMessage)) {
        if (s_hw) {
            WAVEX_HOT_PATH_LOG("DAISY: Invalid status request payload (size=%d)",
                               (int)payload_size);
        }
        return;
    }

    // memcpy: the payload is a byte buffer with no alignment guarantee.
    WaveX::Protocol::StatusRequestMessage msg_copy;
    std::memcpy(&msg_copy, payload, sizeof(msg_copy));
    const auto* msg = &msg_copy;
    if (msg->category == STATUS_CATEGORY_SAMPLE_MEM) {
        WaveX::Protocol::SampleMemStatusMessage status{};
        WaveX::AudioEngine::GetSampleMemStatus(status);
        WaveX::Comm::LinkSend(WaveX::Protocol::MSG_STATUS_RESPONSE, &status, sizeof(status));
    }
}

// Browse request handler - transport agnostic (works via SPI or UART)
// Requires filesystem support and inter-MCU communication to be enabled
static void HandleBrowseRequestMessage(const uint8_t* payload, size_t payload_size) {
    uint8_t start_index = 0;
    char path[WaveX::Protocol::BROWSE_DIRECTORY_PATH_MAX]{};
    WaveX::Protocol::BrowseFilter filter{};
    if (!WaveX::Protocol::DecodeBrowseRequest(payload, payload_size, start_index, path, filter)) {
        UART_LOGE("daisy_uart", "BROWSE_REQ invalid path or filter");
        return;
    }
    WaveX::Comm::ProcessBrowseRequest(path, start_index, 20, filter);
}

static void HandleBrowseResponseMessage(const uint8_t*, size_t) {}

// Sample play request handler - requires inter-MCU comm and audio/filesystem support
static void HandleSamplePlayRequestMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size == 0) {
        return;
    }
    // Same hazard as HandleBrowseRequestMessage above: a CRC-valid frame
    // carries no guarantee the path is NUL-terminated within payload_size,
    // and ProcessSamplePlayRequest takes a plain const char*. Bound the scan
    // and copy into a terminated buffer before handing it on.
    const char* path_ptr = reinterpret_cast<const char*>(payload);
    size_t path_len = strnlen(path_ptr, payload_size);
    char path[96] = {0};
    if (path_len >= sizeof(path)) {
        // Truncating opened a different file, or none, with no error.
        UART_LOGE("daisy_msg", "SAMPLE_PLAY path too long (%d)", (int)path_len);
        return;
    }
    memcpy(path, path_ptr, path_len);
    path[path_len] = '\0';
    WaveX::Comm::ProcessSamplePlayRequest(path);
}

// Sample stop request handler - requires inter-MCU comm and audio support
static void HandleSampleStopRequestMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::SampleStopReqMessage)) {
        return;
    }
    // memcpy: the payload is a byte buffer with no alignment guarantee.
    WaveX::Protocol::SampleStopReqMessage msg_copy;
    std::memcpy(&msg_copy, payload, sizeof(msg_copy));
    const auto* msg = &msg_copy;
    WaveX::Comm::ProcessSampleStopRequest(msg->slot);
}

static void HandleSampleStatusMessage(const uint8_t*, size_t) {}

// Sample play index request handler - requires inter-MCU comm and audio/filesystem support
static void HandleSamplePlayIndexRequestMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::SamplePlayIndexMessage)) {
        if (s_hw) {
            WAVEX_HOT_PATH_LOG(
                "DAISY: Invalid payload size for SamplePlayIndexMessage: %d (expected %d)",
                (int)payload_size,
                (int)sizeof(WaveX::Protocol::SamplePlayIndexMessage));
        }
        return;
    }

    // memcpy: the payload is a byte buffer with no alignment guarantee.
    WaveX::Protocol::SamplePlayIndexMessage msg_copy;
    std::memcpy(&msg_copy, payload, sizeof(msg_copy));
    const auto* msg = &msg_copy;

    if (s_hw) {
        WAVEX_HOT_PATH_LOG("DAISY: Parsed sample play index request - index=%lu",
                           static_cast<unsigned long>(msg->index));
    }

    // The gap belongs to this audition, not to the sample, so it is set here
    // rather than stored on the record.
    WaveX::AudioEngine::SetLoopGapMs(msg->loop_gap_ms);
    WaveX::Comm::ProcessSamplePlayIndexRequest(msg->index);
}

static void HandleSampleGetPathRequestMessage(const uint8_t*, size_t) {}

static void HandleSampleGetPathResponseMessage(const uint8_t*, size_t) {}

// CV calibration workflow (item 5 stage 4) - same validate-and-dispatch
// shape as the note handlers; pinned by message_dispatch_test.
static void HandleCvCalSetMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::CvCalMessage)) {
        UART_LOGE("daisy_msg", "CV_CAL_SET payload size wrong (%d)", (int)payload_size);
        return;
    }
#if WAVEX_AUDIO_ENGINE_ENABLED
    WaveX::Protocol::CvCalMessage msg;
    memcpy(&msg, payload, sizeof(msg));  // float fields: byte-aligned payload
    WaveX::AudioEngine::OnCvCalSet(msg);
#endif
}

static void HandleCvCalGetMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::CvCalGetMessage)) {
        UART_LOGE("daisy_msg", "CV_CAL_GET payload size wrong (%d)", (int)payload_size);
        return;
    }
#if WAVEX_AUDIO_ENGINE_ENABLED
    // memcpy: the payload is a byte buffer with no alignment guarantee.
    WaveX::Protocol::CvCalGetMessage msg_copy;
    std::memcpy(&msg_copy, payload, sizeof(msg_copy));
    const auto* msg = &msg_copy;
    WaveX::AudioEngine::OnCvCalGet(*msg);
#endif
}

static void HandleCvTestMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::CvTestMessage)) {
        UART_LOGE("daisy_msg", "CV_TEST payload size wrong (%d)", (int)payload_size);
        return;
    }
#if WAVEX_AUDIO_ENGINE_ENABLED
    WaveX::Protocol::CvTestMessage msg;
    memcpy(&msg, payload, sizeof(msg));  // float fields: byte-aligned payload
    WaveX::AudioEngine::OnCvTest(msg);
#endif
}

// Sequencer / transport / MIDI-clock (Phase 2) - same validate-and-dispatch
// shape as the note/CV handlers; pinned by message_dispatch_test so a stub
// can't silently reappear (the C1 lesson). All forward to the engine-owned
// SequencerTransport via AudioEngine::On*.
static void HandleSeqTransportMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::SeqTransportMessage)) {
        UART_LOGE("daisy_msg", "SEQ_TRANSPORT payload size wrong (%d)", (int)payload_size);
        return;
    }
#if WAVEX_AUDIO_ENGINE_ENABLED
    WaveX::Protocol::SeqTransportMessage msg;
    memcpy(&msg, payload, sizeof(msg));
    WaveX::AudioEngine::OnSeqTransport(msg);
#endif
}

static void HandleSeqFileOpMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::SeqFileOpMessage))
        return;
#if WAVEX_AUDIO_ENGINE_ENABLED
    WaveX::Protocol::SeqFileOpMessage request;
    memcpy(&request, payload, sizeof(request));
    WaveX::AudioEngine::OnSeqFileOp(request);
#endif
}

static void HandleSeqPatternRequestMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::SeqPatternRequestMessage))
        return;
#if WAVEX_AUDIO_ENGINE_ENABLED
    WaveX::Protocol::SeqPatternRequestMessage msg;
    memcpy(&msg, payload, sizeof(msg));
    WaveX::AudioEngine::OnSeqPatternRequest(msg);
#endif
}

static void HandleSeqPatternOpMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::SeqPatternOpMessage)) {
        UART_LOGE("daisy_msg", "SEQ_PATTERN_OP payload size wrong (%d)", (int)payload_size);
        return;
    }
#if WAVEX_AUDIO_ENGINE_ENABLED
    WaveX::Protocol::SeqPatternOpMessage msg;
    memcpy(&msg, payload, sizeof(msg));  // int16 field: byte-aligned payload
    WaveX::AudioEngine::OnSeqPatternOp(msg);
#endif
}

static void HandleMidiClockEventMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::MidiClockEventMessage)) {
        UART_LOGE("daisy_msg", "MIDI_CLOCK_EVENT payload size wrong (%d)", (int)payload_size);
        return;
    }
#if WAVEX_AUDIO_ENGINE_ENABLED
    WaveX::Protocol::MidiClockEventMessage msg;
    memcpy(&msg, payload, sizeof(msg));
    WaveX::AudioEngine::OnMidiClockEvent(msg);
#endif
}

static void HandleMidiPressureMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::MidiPressureMessage))
        return;
#if WAVEX_AUDIO_ENGINE_ENABLED
    // memcpy: the payload is a byte buffer with no alignment guarantee.
    WaveX::Protocol::MidiPressureMessage msg_copy;
    std::memcpy(&msg_copy, payload, sizeof(msg_copy));
    const auto* msg = &msg_copy;
    if (WaveX::Protocol::IsValidMidiPressure(*msg))
        WaveX::AudioEngine::OnMidiPressure(*msg);
#endif
}

static void HandleMidiCcMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::MidiCcMessage)) {
        UART_LOGE("daisy_msg", "MIDI_CC payload size wrong (%d)", (int)payload_size);
        return;
    }
#if WAVEX_AUDIO_ENGINE_ENABLED
    // memcpy: the payload is a byte buffer with no alignment guarantee.
    WaveX::Protocol::MidiCcMessage msg_copy;
    std::memcpy(&msg_copy, payload, sizeof(msg_copy));
    const auto* msg = &msg_copy;
    if (WaveX::Protocol::IsValidMidiCc(*msg))
        WaveX::AudioEngine::OnMidiCc(*msg);
#endif
}

static void HandleVoiceOpMessage(const uint8_t* payload, size_t payload_size) {
    if (!payload || payload_size != sizeof(WaveX::Protocol::VoiceOpMessage)) {
        UART_LOGE("daisy_msg", "VOICE_OP payload size wrong (%d)", (int)payload_size);
        return;
    }
#if WAVEX_AUDIO_ENGINE_ENABLED
    WaveX::Protocol::VoiceOpMessage msg;
    memcpy(&msg, payload, sizeof(msg));
    msg.path[sizeof(msg.path) - 1] = '\0';
    WaveX::AudioEngine::OnVoiceOp(msg);
#endif
}

static void HandleAckMessage(const uint8_t*, size_t) {}

static void HandleErrorMessage(const uint8_t*, size_t) {}

}  // namespace Comm
}  // namespace WaveX
