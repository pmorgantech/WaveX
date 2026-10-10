#include "ui/input_dispatcher.h"

#include "config/hardware_config.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_timer.h"
#include "inter_mcu.h"
#include "ui/current_track.h"
#include "ui/display_manager.h"
#include "ui/transport_control.h"
#include "ui/ui_navigator.h"
#include "ui/ui_softkey.h"

#include <algorithm>
#include <climits>

static const char* TAG = "INPUT";

namespace wavex_ui {

static constexpr size_t kQueueLength = 64;

InputDispatcher& InputDispatcher::instance() {
    static InputDispatcher inst;
    return inst;
}

InputDispatcher::InputDispatcher() {
    queue_ = xQueueCreate(kQueueLength, sizeof(InputEvent));
}

bool InputDispatcher::postFromISR(const InputEvent& evt, BaseType_t* hpTaskWoken) {
    if (!queue_)
        return false;
    const bool posted = xQueueSendFromISR(queue_, &evt, hpTaskWoken) == pdTRUE;
    if (!posted) {
        dropped_events_.fetch_add(1, std::memory_order_relaxed);
    }
    return posted;
}

bool InputDispatcher::post(const InputEvent& evt, TickType_t ticksToWait) {
    if (!queue_)
        return false;
    // Callers mostly ignore the return value, and a dropped event is a
    // keypress or detent the voice never saw. Counting it here means the
    // loss is visible on the diagnostics page instead of being silent.
    const bool posted = xQueueSend(queue_, &evt, ticksToWait) == pdTRUE;
    if (!posted) {
        dropped_events_.fetch_add(1, std::memory_order_relaxed);
    }
    return posted;
}

void InputDispatcher::processAll() {
    if (!queue_)
        return;
    InputEvent evt;
    // A continuously refilled queue must not starve polled controls or rendering.
    for (size_t n = 0; n < kQueueLength && xQueueReceive(queue_, &evt, 0) == pdTRUE; ++n) {
        // Button and encoder producers converge here. Unlike a page-local
        // handler this catches every physical button and encoder movement,
        // even when no page consumes the event.
        DisplayManager::instance().noteUserActivity();

        // Handlers build and restyle widgets, so dispatch runs under the LVGL
        // port lock; the LVGL task renders on the other core and an unlocked
        // handler corrupts the object tree.
        //
        // Taken per event rather than once around the whole drain: a backlog
        // (a fast encoder spin queued while a page was still building) would
        // otherwise hold the lock for every event in it back to back, stalling
        // the render task for as many frames as there are events. Per event the
        // hold is one handler long and the renderer interleaves. The extra
        // acquire/release is a few hundred cycles against a queue that carries
        // single-digit events per 32 ms pass.
        //
        // Lock order is LVGL -> UART: handlers send over the link
        // (inter_mcu_send_*), which takes s_uart_mutex briefly and with a
        // timeout. Nothing may take these in the other order - in particular
        // the UART RX task's callbacks must stay flag-only, never touching
        // LVGL, or this becomes a deadlock.
        lvgl_port_lock(portMAX_DELAY);
        dispatch(evt);
        lvgl_port_unlock();
    }
    // A PLAY_STOP that was waiting for the Daisy's transport settings.
    serviceTransport();
}

void InputDispatcher::dispatchSteps(InputType positive,
                                    InputType negative,
                                    int64_t steps,
                                    uint8_t source) {
    if (!steps)
        return;
    const int64_t magnitude = steps > 0 ? steps : -steps;
    // The event contract has an int16 magnitude. A stalled consumer may see
    // more: saturate explicitly and count the partial loss, never wrap direction
    // or replay an enormous backlog onto a subsequently selected control.
    if (magnitude > INT16_MAX)
        dropped_events_.fetch_add(1, std::memory_order_relaxed);
    InputEvent evt;
    evt.type = steps > 0 ? positive : negative;
    evt.delta = static_cast<int16_t>(std::min<int64_t>(magnitude, INT16_MAX));
    evt.source_id = source;
    evt.timestamp_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    DisplayManager::instance().noteUserActivity();
    dispatch(evt);
}

void InputDispatcher::processPolled(int32_t nav_a_counts,
                                    int32_t nav_b_counts,
                                    const std::array<int16_t, 4>& pots) {
    dispatchSteps(InputType::EncoderRight, InputType::EncoderLeft, nav_a_counts);
    // Widen before addition, including INT32_MIN, and carry only fractional
    // detents. Whole movement is delivered synchronously in this call.
    static_assert(WAVEX_PCNT1_COUNTS_PER_DETENT > 0);
    const int64_t total = static_cast<int64_t>(nav_b_remainder_) + nav_b_counts;
    nav_b_remainder_ = static_cast<int32_t>(total % WAVEX_PCNT1_COUNTS_PER_DETENT);
    dispatchSteps(
        InputType::EncoderUp, InputType::EncoderDown, total / WAVEX_PCNT1_COUNTS_PER_DETENT);
    for (uint8_t i = 0; i < pots.size(); ++i)
        dispatchSteps(InputType::PotUp, InputType::PotDown, pots[i], i);
}

void InputDispatcher::dispatch(InputEvent evt) {
    if (evt.type == InputType::PotUp || evt.type == InputType::PotDown) {
        auto& nav = UINavigator::instance();
        if (auto page = nav.active())
            InvokeEncoder(page->encoderBindings(), evt.source_id, evt.steps(), nav.isShifted());
        return;
    }
    const bool is_key = evt.type == InputType::KeyPress || evt.type == InputType::KeyRelease ||
                        evt.type == InputType::ButtonPress || evt.type == InputType::ButtonRelease;
    if (!is_key) {
        if (current_) {
            current_->handleEvent(evt);
        }
        return;
    }

    // The key semantics of panel-controls.md §4.3 live here and nowhere else.
    // The global keys are never forwarded: no page distinguishes key ids, so
    // forwarded they would read as "activate" - which is what the physical
    // Back key did before it was intercepted (found by the HIL suite,
    // 2026-09-04). Pages see modifier state, not the Shift key; they see the
    // Track change through onTrackChanged(), not the key.
    const PanelKey key = evt.key();
    const bool press = evt.isKeyPress();
    if (press) {
        last_key_.store(key, std::memory_order_relaxed);
        key_presses_.fetch_add(1, std::memory_order_relaxed);
    }
    auto& nav = UINavigator::instance();

    switch (key) {
        case PanelKey::Shift:
            if (press) {
                nav.toggleShift();
            }
            return;
        case PanelKey::Back:
            // Pops a sub-page; at a mode's root goes Home; on the main menu stays put.
            if (press) {
                nav.back();
            }
            return;
        case PanelKey::Soft1:
        case PanelKey::Soft2:
        case PanelKey::Soft3:
        case PanelKey::Soft4:
        case PanelKey::Soft5:
        case PanelKey::Soft6:
            // Whatever the bar shows now - the shifted row while Shift is
            // latched - exactly as a touch on that button would.
            if (press) {
                nav.softkeyBar()->press(softkeyIndex(key));
            }
            return;
        case PanelKey::ModeSample:
        case PanelKey::ModeVoice:
        case PanelKey::ModePreset:
        case PanelKey::ModeSequence:
        case PanelKey::ModeSystem:
        case PanelKey::ModePlay:
            // The six mode keys (decision 17): open the mode at its last tab, or at its
            // first when it is already the open mode.
            if (press) {
                nav.selectMode(static_cast<UiMode>(
                    static_cast<int>(UiMode::Sample) +
                    (static_cast<int>(key) - static_cast<int>(PanelKey::ModeSample))));
            }
            return;
        case PanelKey::TabPrev:
        case PanelKey::TabNext:
            if (press) {
                nav.stepTab(key == PanelKey::TabNext ? +1 : -1);
            }
            return;
        case PanelKey::Edit:
            if (press) {
                nav.pressEdit();
            }
            return;
        case PanelKey::TrackPrev:
            if (press) {
                stepTrack(-1);
            }
            return;
        case PanelKey::TrackNext:
            if (press) {
                stepTrack(+1);
            }
            return;
        case PanelKey::PlayStop:
            // Global transport (panel-controls.md §4.3): start/stop from any page.
            // Not forwarded: no page distinguishes key ids, so a page would read
            // it as "activate". The pad keys still go to the page.
            if (press) {
                togglePlayStop();
            }
            return;
        case PanelKey::Rec:
            // Global sequencer record (decision 15): arms or disarms live recording on
            // the current Track from any page. Not forwarded either; sampling's
            // Record is a control on the Sample pages, not this key.
            if (press) {
                toggleRecord();
            }
            return;
        case PanelKey::NavAPush:
        case PanelKey::NavBPush:
            // Select and the encoder push are page-handled, and every page
            // reads them as the ButtonPress it has always received.
            evt.type = press ? InputType::ButtonPress : InputType::ButtonRelease;
            evt.source_id = key == PanelKey::NavAPush ? BUTTON_SELECT : BUTTON_ENCODER_CLICK;
            break;
        default:
            // The pads and anything unmapped go to the page as posted. The default
            // onInput ignores them.
            break;
    }
    if (current_) {
        current_->handleEvent(evt);
    }
}

void InputDispatcher::stepTrack(int delta) {
    // Wraps: 16 Tracks matches voice.hpp's kNumTracks and MSG_NOTE_ON's
    // channel & 0x0F on the backend.
    constexpr int kTracks = WAVEX_MIX_TRACKS;
    const auto next = static_cast<uint8_t>((getCurrentTrack() + delta + kTracks) % kTracks);
    setCurrentTrack(next);
    // Ask the Daisy what the Track holds; the reply lands on whichever page
    // shows a binding status, through its own deferred-update path.
    inter_mcu_request_track_binding(next);
    auto& nav = UINavigator::instance();
    if (auto page = nav.active()) {
        page->onTrackChanged();
    }
    nav.refreshSoftkeys();
    ESP_LOGI(TAG, "Track %u", trackDisplayNumber(next));
}

void InputDispatcher::setActiveContext(std::shared_ptr<UIContext> ctx) {
    current_ = std::move(ctx);
}

}  // namespace wavex_ui
