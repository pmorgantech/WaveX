// WaveX UI Softkey Bar Widget
#pragma once

#include <lvgl.h>

#include "pending_actions.h"
#include "ui_softkey.h"

#include <array>

namespace wavex_ui {

/// The 6 buttons fixed at the bottom of the screen, with dynamic labels,
/// pressed by touch or by the panel's SOFT1..6 keys.
class SoftkeyBar {
   public:
    void create(lv_obj_t* parent);
    void setSoftkeys(const std::array<Softkey, NUM_SOFTKEYS>& keys, bool shifted = false);
    lv_obj_t* container() const { return container_; }

    /**
     * @brief Fire softkey `index` (0..5) exactly as a touch on its button would.
     *
     * Same path as the touch event: the row currently shown (shifted or not),
     * notifySoftkeyUsed() before the callback, the callback deferred through
     * lv_async_call. A disabled or empty key does nothing and returns false.
     * The panel's SOFT keys land here from InputDispatcher.
     */
    bool press(int index);
    // Called before every page/tab exit, while the UI lock is held.
    void cancelPending();

    /// Read-only view for the debug console's STATE reply: the key as last
    /// set, and its button's centre in screen coordinates (false when the
    /// bar is not built), so a host can TAP it through the real touch path.
    const Softkey& key(int index) const { return keys_[index]; }
    /// False until the navigator has built the bar for its first page: a page that
    /// refreshes softkeys while it is being entered at boot has nothing to draw on yet.
    bool created() const { return container_ != nullptr; }
    bool buttonCenter(int index, int32_t* x, int32_t* y) const;

   private:
    /// How a slot is drawn. Derived from the key and the row; the bar caches
    /// what each slot last drew so an identical refresh writes nothing.
    enum class Look : uint8_t { None = 0, Empty, Disabled, Normal, Primary, Destructive, Shifted };
    static Look lookFor(const Softkey& key, bool shifted);
    void applyLook(int index, Look look);

    static void event_cb(lv_event_t* e);
    static void runPending(void* data);
    PendingActions pending_;
    bool pending_scheduled_ = false;

    lv_obj_t* container_ = nullptr;
    std::array<lv_obj_t*, NUM_SOFTKEYS> btns_{};
    std::array<lv_obj_t*, NUM_SOFTKEYS> labels_{};
    std::array<Softkey, NUM_SOFTKEYS> keys_{};
    std::array<Look, NUM_SOFTKEYS> drawn_{};
};

}  // namespace wavex_ui
