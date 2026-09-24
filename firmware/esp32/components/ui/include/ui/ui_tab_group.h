// WaveX tabbed page group
#pragma once

#include <lvgl.h>

#include <cstdint>

namespace wavex_ui {

/// Where a tab group's bar is drawn.
enum class TabBar : uint8_t {
    Content,  ///< a 56 px bar at the top of the content area (legacy)
    Header,   ///< chips in the navigation header; the content keeps the full height
};

/**
 * @brief Creates a full-size tabview styled to the WaveX look.
 *
 * With TabBar::Header the tabview's own bar is hidden and its tabs are drawn
 * as chips in the navigation header (ui_header_tabs.h), which gives the page
 * the whole 1280x637 content area. With TabBar::Content the 56 px in-content
 * bar is kept - for pages whose stage count or context line does not fit the
 * header yet (Instrument, Play).
 *
 * Either way the tabview raises LV_EVENT_VALUE_CHANGED when the active tab
 * changes and lv_tabview_get_tab_active() reports it, so a page listens the
 * same way regardless of where the bar is. Change tabs from code with
 * tabGroupSetActive(), never lv_tabview_set_active() directly: the latter
 * does not raise the event in LVGL 9.5 and would leave header chips stale.
 *
 * `docs/ui-information-architecture.md` §2 pins the rule this serves: tabs
 * when the children share a subject, a menu list when they do not.
 *
 * Caller keeps ownership; delete the returned object with the rest of the
 * page. Must be called on the UI task, like all LVGL work.
 *
 * @param parent Container to fill.
 * @param bar    Where the tab bar lives.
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
 *                label shrinks every other tab's hit target. With header
 *                tabs the pointer must stay valid until the last tab is
 *                added; the text is copied then.
 */
lv_obj_t* tabGroupAddTab(lv_obj_t* tabview, const char* title);

/**
 * @brief Select tab `index`, syncing the header chips.
 *
 * Raises LV_EVENT_VALUE_CHANGED on the tabview when the tab actually changes
 * and `notify` is true, so the page's existing handler runs for a header chip
 * press, a softkey and a console command alike. Pass `notify = false` from a
 * handler that is already reacting to the change, or during construction.
 */
void tabGroupSetActive(lv_obj_t* tabview, uint32_t index, bool notify = true);

/// True while `tabview` is the one whose tabs are drawn in the header.
bool tabGroupUsesHeader(const lv_obj_t* tabview);

/// Centre of tab `index`'s button in screen coordinates, wherever the bar is.
/// For the debug console, so a host can TAP a tab through the real touch path.
bool tabGroupTabCenter(lv_obj_t* tabview, uint32_t index, int32_t* x, int32_t* y);

}  // namespace wavex_ui
