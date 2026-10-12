// WaveX header tab strip: a page's tabs drawn in the navigation header
#pragma once

#include <lvgl.h>

#include "ui_theme.h"

#include <cstdint>

namespace wavex_ui {

/**
 * @brief The row of tab chips at the right of the header.
 *
 * Tabs live in the 64 px header rather than in a bar of their own, which gives every page
 * the whole content area. The strip is owned by the navigator and populated by the
 * mode's tab host (UITabHostPage) for as long as the mode is on screen: a page inside a
 * mode never touches it, and a pushed sub-page shows no strip.
 *
 * Nine chips (Voice mode's row) are built once and reused: set() relabels and shows as
 * many as the mode needs and hides the rest, so a mode change costs label writes, not
 * object churn. A selection change flips LV_STATE_CHECKED on two chips and nothing else.
 * Both cost nothing when nothing changed.
 *
 * Six or more tabs switch to the dense form (smaller face, tighter chips) so the System
 * and Voice rows fit beside the title. A row that still does not fit is clamped by
 * place(), scrolls by touch and keeps the current tab in view. The strip is right-anchored
 * to the status pill or, without one, to the meters; the cursor chips and the context
 * line yield the space between the title and the strip.
 *
 * A chip press reports the index; it does not select. The owner selects
 * through tabGroupSetActive() or setActive(), so header and content cannot
 * disagree about which tab is showing. UI task only.
 */
class HeaderTabs {
   public:
    static constexpr uint32_t kMaxTabs = UI_HEADER_TAB_MAX;
    using OnSelect = void (*)(void* user, uint32_t index);
    using OnLayout = void (*)(void* user);

    /// Build the (hidden) strip into `header`. `on_layout` is called after
    /// set() and clear() so the owner can re-place the crumb and pill.
    void create(lv_obj_t* header, OnLayout on_layout, void* layout_user);

    /// Show `count` chips (at most kMaxTabs) with `active` checked. Titles
    /// are copied; the pointers need only live for this call.
    void set(
        const char* const* titles, uint32_t count, uint32_t active, OnSelect on_select, void* user);
    /// Check `index` and uncheck the previous chip. No-op when unchanged.
    void setActive(uint32_t index);
    /// Hide every chip and forget the callback. No-op when already empty.
    void clear();

    /// Place the strip so its right edge sits at `right_x` (header coordinates). A strip
    /// wider than `max_width` (> 0) is clamped to it and scrolls, keeping the current tab
    /// in view; touch drags it.
    void place(int32_t right_x, int32_t max_width = 0);
    bool scrolling() const { return scrolling_; }
    /// Left edge of the strip in header coordinates; valid after place().
    int32_t left() const;

    uint32_t count() const { return count_; }
    uint32_t active() const { return active_; }
    bool empty() const { return count_ == 0; }
    lv_obj_t* container() const { return strip_; }
    /// Centre of chip `index` in screen coordinates, for the debug console.
    bool chipCenter(uint32_t index, int32_t* x, int32_t* y) const;

   private:
    static void chipEvent(lv_event_t* e);
    void scrollToActive();

    lv_obj_t* strip_ = nullptr;
    lv_obj_t* chips_[kMaxTabs]{};
    lv_obj_t* labels_[kMaxTabs]{};
    uint32_t count_ = 0;
    uint32_t active_ = 0;
    bool dense_ = false;
    bool scrolling_ = false;
    int32_t natural_w_ = 0;
    OnSelect on_select_ = nullptr;
    void* user_ = nullptr;
    OnLayout on_layout_ = nullptr;
    void* layout_user_ = nullptr;
};

}  // namespace wavex_ui
