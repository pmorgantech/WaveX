#include "ui/transport_control.h"

#include "esp_timer.h"
#include "inter_mcu.h"
#include "spi_protocol/protocol.h"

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
};
Settings s_settings;
uint32_t s_settings_request_id = 0;  // page.request_id the copy came from
uint32_t s_settings_at = 0;
bool s_settings_known = false;

uint32_t s_wait_id = 0;  // the page request a pending PLAY waits for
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
}  // namespace

bool togglePlayStop() {
    if (!inter_mcu_backend_link_alive())
        return false;
    s_wait_id = 0;
    if (playing())
        return inter_mcu_send_seq_transport(SeqTransportMessage{}) == ESP_OK;
    observeSettings();
    if (settingsFresh())
        return sendPlay();
    SeqPatternRequestMessage request;
    request.request_id = ++s_next_id ? s_next_id : ++s_next_id;
    if (inter_mcu_request_seq_slot_page(request) != ESP_OK)
        return false;
    s_wait_id = request.request_id;
    s_wait_since = nowMs();
    return true;
}

void serviceTransport() {
    observeSettings();  // dated at arrival, so togglePlayStop() can tell fresh from stale
    if (!s_wait_id)
        return;
    if (nowMs() - s_wait_since > kTransportPlayWaitMs || !inter_mcu_backend_link_alive()) {
        s_wait_id = 0;
        return;
    }
    SeqSlotPageMessage snapshot;
    if (!inter_mcu_get_seq_slot_page(&snapshot) || snapshot.page.request_id != s_wait_id ||
        !snapshot.page.valid)
        return;
    s_wait_id = 0;
    s_settings_request_id = 0;
    s_settings_known = false;
    observeSettings();
    if (!playing())  // someone else started it while we waited: do not restart from the top
        sendPlay();
}

bool transportPlayPending() {
    return s_wait_id != 0;
}

void resetTransportControl() {
    s_settings = Settings{};
    s_settings_request_id = 0;
    s_settings_at = 0;
    s_settings_known = false;
    s_wait_id = 0;
    s_wait_since = 0;
}

}  // namespace wavex_ui
