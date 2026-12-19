#include "ui/transport_control.h"

#include "esp_timer.h"
#include "inter_mcu.h"
#include "spi_protocol/protocol.h"
#include "ui/current_track.h"

namespace wavex_ui {

namespace {
using namespace WaveX::Protocol;

// The newest session settings the Daisy sent, with the time they arrived. Every UI
// pass copies a changed page here (the Sequencer page keeps requesting while it is
// open), so a PLAY from any other page usually finds them fresh.
struct Settings {
    uint8_t clock_source = SEQ_CLOCK_INTERNAL;
    uint8_t input_mode = SEQ_INPUT_PLAY;
    uint8_t quantize = 0;
    uint16_t tempo_bpm_x100 = 12000;
    uint32_t epoch = 0;  // the Pattern the settings came from, for a scoped edit
    uint8_t pattern = 0;
    uint8_t read_only = 0;  // frozen Song playback: nothing may arm
};
Settings s_settings;
uint32_t s_settings_request_id = 0;  // page.request_id the copy came from
uint32_t s_settings_at = 0;
bool s_settings_known = false;

enum class Wait : uint8_t { None, Play, Record };
Wait s_wait = Wait::None;  // what a pending request does once the settings land
uint32_t s_wait_id = 0;    // the page request that pending action waits for
uint32_t s_wait_since = 0;
uint32_t s_next_id = 0x54430000u;  // apart from the Sequencer page's own request ids

uint32_t nowMs() {
    return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

void observeSettings() {
    SeqSlotPageMessage snapshot;
    if (!inter_mcu_get_seq_slot_page(&snapshot) || !snapshot.page.valid ||
        snapshot.page.request_id == 0)
        return;
    const auto& page = snapshot.page;
    if (s_settings_known && page.request_id == s_settings_request_id)
        return;
    s_settings.clock_source = page.clock_source;
    s_settings.input_mode = page.input_mode;
    s_settings.quantize = page.quantize;
    s_settings.tempo_bpm_x100 = page.tempo_bpm_x100;
    s_settings.epoch = snapshot.epoch;
    s_settings.pattern = snapshot.pattern;
    s_settings.read_only = snapshot.read_only;
    s_settings_request_id = page.request_id;
    s_settings_at = nowMs();
    s_settings_known = true;
}

bool settingsFresh() {
    return s_settings_known && nowMs() - s_settings_at <= kTransportSettingsFreshMs;
}

bool sendPlay() {
    return inter_mcu_send_seq_transport({SEQ_TRANSPORT_PLAY,
                                         s_settings.clock_source,
                                         s_settings.input_mode,
                                         s_settings.quantize,
                                         s_settings.tempo_bpm_x100,
                                         0}) == ESP_OK;
}

bool playing() {
    SeqPlayheadMessage head;
    return inter_mcu_get_seq_playhead(&head) && head.playing == 1;
}

bool armed(uint8_t mode) {
    return mode == SEQ_INPUT_STEP_RECORD || mode == SEQ_INPUT_LIVE_RECORD;
}

// Asks the Daisy for a fresh sequencer page so the cached settings catch up with what
// the Daisy now holds (the id only has to differ from the cached one).
void refreshSettings() {
    SeqPatternRequestMessage request;
    request.request_id = ++s_next_id ? s_next_id : ++s_next_id;
    inter_mcu_request_seq_slot_page(request);
}

// Arms live recording on the current Track, or disarms whatever record mode is on. The
// same two messages the Notes page sends: a record target (so the recorder follows the
// current Track), then the input mode. The target is scoped to the Pattern the settings
// came from, so a replaced Pattern refuses it rather than taking it.
bool sendRecord() {
    if (s_settings.read_only || !s_settings.epoch)
        return false;
    const bool disarm = armed(s_settings.input_mode);
    if (!disarm) {
        SeqSlotEditMessage target;
        target.epoch = s_settings.epoch;
        target.pattern = s_settings.pattern;
        target.edit = SeqPatternOpMessage{SEQ_OP_RECORD_TARGET, getCurrentTrack(), 0, 0, 0, 0};
        if (inter_mcu_send_seq_slot_edit(target) != ESP_OK)
            return false;
    }
    const uint8_t mode = disarm ? SEQ_INPUT_PLAY : SEQ_INPUT_LIVE_RECORD;
    if (inter_mcu_send_seq_transport({SEQ_TRANSPORT_CONFIGURE,
                                      s_settings.clock_source,
                                      mode,
                                      s_settings.quantize,
                                      s_settings.tempo_bpm_x100,
                                      0}) != ESP_OK)
        return false;
    s_settings.input_mode = mode;  // the LED follows at once; the refresh below confirms
    refreshSettings();
    return true;
}
}  // namespace

bool togglePlayStop() {
    if (!inter_mcu_backend_link_alive())
        return false;
    s_wait_id = 0;
    s_wait = Wait::None;
    if (playing())
        return inter_mcu_send_seq_transport(SeqTransportMessage{}) == ESP_OK;
    observeSettings();
    if (settingsFresh())
        return sendPlay();
    SeqPatternRequestMessage request;
    request.request_id = ++s_next_id ? s_next_id : ++s_next_id;
    if (inter_mcu_request_seq_slot_page(request) != ESP_OK)
        return false;
    s_wait = Wait::Play;
    s_wait_id = request.request_id;
    s_wait_since = nowMs();
    return true;
}

bool toggleRecord() {
    if (!inter_mcu_backend_link_alive())
        return false;
    s_wait_id = 0;
    s_wait = Wait::None;
    observeSettings();
    if (settingsFresh())
        return sendRecord();
    SeqPatternRequestMessage request;
    request.request_id = ++s_next_id ? s_next_id : ++s_next_id;
    if (inter_mcu_request_seq_slot_page(request) != ESP_OK)
        return false;
    s_wait = Wait::Record;
    s_wait_id = request.request_id;
    s_wait_since = nowMs();
    return true;
}

void noteTransportSent(const SeqTransportMessage& message) {
    if (message.command != SEQ_TRANSPORT_CONFIGURE && message.command != SEQ_TRANSPORT_PLAY)
        return;
    if (!s_settings_known)
        return;  // epoch and Pattern come only from a page read; keep waiting for one
    s_settings.clock_source = message.clock_source;
    s_settings.input_mode = message.input_mode;
    s_settings.quantize = message.quantize;
    s_settings.tempo_bpm_x100 = message.tempo_bpm_x100;
    s_settings_at = nowMs();
}

bool recordArmed() {
    return s_settings_known && armed(s_settings.input_mode);
}

void serviceTransport() {
    observeSettings();  // dated at arrival, so togglePlayStop() can tell fresh from stale
    if (!s_wait_id)
        return;
    if (nowMs() - s_wait_since > kTransportPlayWaitMs || !inter_mcu_backend_link_alive()) {
        s_wait_id = 0;
        s_wait = Wait::None;
        return;
    }
    SeqSlotPageMessage snapshot;
    if (!inter_mcu_get_seq_slot_page(&snapshot) || snapshot.page.request_id != s_wait_id ||
        !snapshot.page.valid)
        return;
    const Wait wait = s_wait;
    s_wait_id = 0;
    s_wait = Wait::None;
    s_settings_request_id = 0;
    s_settings_known = false;
    observeSettings();
    if (wait == Wait::Record)
        sendRecord();
    else if (!playing())  // someone else started it while we waited: do not restart from the top
        sendPlay();
}

bool transportPlayPending() {
    return s_wait == Wait::Play && s_wait_id != 0;
}

bool transportRecordPending() {
    return s_wait == Wait::Record && s_wait_id != 0;
}

void resetTransportControl() {
    s_settings = Settings{};
    s_settings_request_id = 0;
    s_settings_at = 0;
    s_settings_known = false;
    s_wait_id = 0;
    s_wait = Wait::None;
    s_wait_since = 0;
}

}  // namespace wavex_ui
