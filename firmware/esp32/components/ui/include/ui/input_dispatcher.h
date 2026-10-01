// WaveX Input Dispatcher: FreeRTOS queue + context dispatch
#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "ui/input_event.h"
#include "ui/ui_context.h"

#include <array>
#include <atomic>
#include <memory>

namespace wavex_ui {

class InputDispatcher {
   public:
    static InputDispatcher& instance();

    bool postFromISR(const InputEvent& evt, BaseType_t* hpTaskWoken);
    bool post(const InputEvent& evt, TickType_t ticksToWait = 0);
    void processAll();
    // UI owner only, with LVGL locked across capture and delivery. No queue
    // admission or deferred replay: at most two encoders and four pots.
    void processPolled(int32_t nav_a_counts,
                       int32_t nav_b_counts,
                       const std::array<int16_t, 4>& pots);
    void setActiveContext(std::shared_ptr<UIContext> ctx);

    /// Queue rejections or polled events clipped to the int16 magnitude limit.
    /// A non-zero value means input
    /// was lost - a keypress or detent the user made and the instrument never
    /// saw - so it belongs on the diagnostics page rather than nowhere, which
    /// is where it went before.
    uint32_t droppedEvents() const { return dropped_events_.load(std::memory_order_relaxed); }

    /// The last panel key pressed (any source: matrix, touch bar, console),
    /// for the Diagnostics ▸ Panel tab and the STATE reply. PanelKey::None
    /// until the first press. Written on the UI task; read from anywhere.
    PanelKey lastKey() const { return last_key_.load(std::memory_order_relaxed); }
    uint32_t keyPresses() const { return key_presses_.load(std::memory_order_relaxed); }

   private:
    InputDispatcher();
    // The key semantics of panel-controls.md §4.3, applied under the LVGL lock.
    void dispatch(InputEvent evt);
    void stepTrack(int delta);
    void dispatchSteps(InputType positive, InputType negative, int64_t steps, uint8_t source = 0);

    QueueHandle_t queue_;
    std::shared_ptr<UIContext> current_;
    int32_t nav_b_remainder_ = 0;
    std::atomic<PanelKey> last_key_{PanelKey::None};
    std::atomic<uint32_t> key_presses_{0};
    // Producers are the UI owner, the keypad task and (potentially) an
    // ISR, so this is incremented from more than one context.
    std::atomic<uint32_t> dropped_events_{0};
};

}  // namespace wavex_ui
