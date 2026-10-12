// WaveX tabbed page group
#pragma once

#include <lvgl.h>

#include <cstdint>

namespace wavex_ui {

/// Whether a tab group draws a bar of its own.
enum class TabBar : uint8_t {
    Content,  ///< a 56 px bar at the top of the content area (legacy; nothing uses it now)
    Hidden,   ///< no bar at all: the owner shows one body at a time
};

/**
 * @brief Creates a full-size tabview styled to the WaveX look.
 *
 * Modes' tabs are not this: they are the navigator's header strip (ui_header_tabs.h),
 * published by UITabHostPage. A page that still holds a tabview of its own (the Play
 * page's Pads / Keys / Arp bodies, the Voice editor's stage bodies, Diagnostics' seven
 * pages) hides the bar with TabBar::Hidden and drives the active body itself, with
 * tabGroupSetActive().
 *
 * The tabview raises LV_EVENT_VALUE_CHANGED when the active tab changes and
 * lv_tabview_get_tab_active() reports it. Change tabs from code with
 * tabGroupSetActive(), never lv_tabview_set_active() directly: the latter does not
 * raise the event in LVGL 9.5.
 *
 * Caller keeps ownership; delete the returned object with the rest of the
 * page. Must be called on the UI task, like all LVGL work.
 *
 * @param parent Container to fill.
 * @param bar    Whether the tabview draws a bar.
 */
lv_obj_t* tabGroupCreate(lv_obj_t* parent, TabBar bar = TabBar::Content);

/**
 * @brief Adds a styled tab page to a tabview from tabGroupCreate().
 *
 * The returned body is padding-free, border-free and non-scrollable, so a page
 * can position content against the tab's own top-left rather than fighting
 * LVGL's default container chrome.
 *
 * @param tabview Tabview from tabGroupCreate().
 * @param title   Bar label. Kept short: the bar divides evenly, so one long
 *                label shrinks every other tab's hit target.
 */
lv_obj_t* tabGroupAddTab(lv_obj_t* tabview, const char* title);

/**
 * @brief Select tab `index`.
 *
 * Raises LV_EVENT_VALUE_CHANGED on the tabview when the tab actually changes
 * and `notify` is true, so the page's existing handler runs for a softkey and a
 * console command alike. Pass `notify = false` from a handler that is already
 * reacting to the change, or during construction.
 */
void tabGroupSetActive(lv_obj_t* tabview, uint32_t index, bool notify = true);

}  // namespace wavex_ui
