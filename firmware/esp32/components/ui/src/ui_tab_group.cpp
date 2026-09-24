// WaveX tabbed page group
#include "ui/ui_tab_group.h"

#include "ui/ui_header_tabs.h"
#include "ui/ui_navigator.h"
#include "ui_theme.h"

namespace wavex_ui {
namespace {

// The one tabview whose tabs are in the header. Only the top page can own the
// header, and the navigator clears the strip on every page change, so one
// slot is enough - a second header group in the same page would be a bug.
lv_obj_t* s_header_tabview = nullptr;
const char* s_titles[HeaderTabs::kMaxTabs]{};
uint32_t s_title_count = 0;

void headerChip(void* tabview, uint32_t index) {
    tabGroupSetActive(static_cast<lv_obj_t*>(tabview), index, true);
}

// The page deleted its tabview (page exit, or a rebuild) - the chips must not
// keep pointing at it. The navigator clears the strip on page change anyway;
// this covers a rebuild inside one page.
void onTabviewDeleted(lv_event_t* e) {
    if (static_cast<lv_obj_t*>(lv_event_get_target(e)) != s_header_tabview)
        return;
    s_header_tabview = nullptr;
    s_title_count = 0;
    UINavigator::instance().headerTabs().clear();
}

void publishHeader(lv_obj_t* tabview) {
    UINavigator::instance().headerTabs().set(
        s_titles, s_title_count, lv_tabview_get_tab_active(tabview), headerChip, tabview);
}

}  // namespace

lv_obj_t* tabGroupCreate(lv_obj_t* parent, TabBar bar) {
    lv_obj_t* tabview = lv_tabview_create(parent);
    lv_tabview_set_tab_bar_size(tabview, bar == TabBar::Header ? 0 : UI_TAB_BAR_HEIGHT);
    lv_obj_set_size(tabview, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(tabview, UI_COLOR_BG, 0);
    lv_obj_set_style_border_width(tabview, 0, 0);
    lv_obj_set_style_pad_all(tabview, 0, 0);

    lv_obj_t* tab_bar = lv_tabview_get_tab_bar(tabview);
    if (bar == TabBar::Header) {
        // Hidden objects are skipped by the flex layout, so the content
        // takes the whole tabview. The bar still exists because the tabview
        // keeps its tab buttons there; nothing draws them.
        lv_obj_add_flag(tab_bar, LV_OBJ_FLAG_HIDDEN);
        s_header_tabview = tabview;
        s_title_count = 0;
        UINavigator::instance().headerTabs().clear();
        lv_obj_add_event_cb(tabview, onTabviewDeleted, LV_EVENT_DELETE, nullptr);
    } else {
        lv_obj_set_style_bg_color(tab_bar, UI_COLOR_BG, 0);
        lv_obj_set_style_text_font(tab_bar, UI_FONT_BODY, 0);
        lv_obj_set_style_text_color(tab_bar, UI_COLOR_DIM, 0);
        // Inset to the same margin as page content, so the selected pill
        // lines up with the cards under it instead of running to the edge.
        lv_obj_set_style_pad_hor(tab_bar, UI_MARGIN_X, 0);
        lv_obj_set_style_pad_top(tab_bar, UI_TAB_BAR_PAD_TOP, 0);
        lv_obj_set_style_pad_column(tab_bar, UI_GUTTER, 0);
    }

    // No swipe between tabs. LVGL's tabview makes its content a horizontally
    // scrolling, snapping container, so a drag anywhere on a page slid the
    // whole screen sideways - which fights every widget that wants a drag of
    // its own, and moves the layout under a finger that was aiming at a value.
    // Tabs change by tapping a tab or by the page's own keys; the screen
    // itself never moves.
    lv_obj_t* content = lv_tabview_get_content(tabview);
    if (content) {
        lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(content, LV_DIR_NONE);
        lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLL_CHAIN_HOR);
        lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLL_MOMENTUM);
        lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLL_ELASTIC);
    }

    return tabview;
}

// Style one in-content tab button. LVGL 9.5's tabview bar holds real
// lv_button children rather than a button matrix, so LV_PART_ITEMS on the bar
// styles nothing and each button keeps the default theme's own blue - which
// is invisible while the accent happens to be blue too, and obvious the
// moment a theme changes it. Styling the button directly is what reaches it.
static void styleTabButton(lv_obj_t* btn) {
    if (!btn) {
        return;
    }
    const lv_style_selector_t checked = static_cast<lv_style_selector_t>(LV_STATE_CHECKED);

    lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_width(btn, 0, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(btn, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(btn, UI_RADIUS_CHIP, LV_PART_MAIN);
    lv_obj_set_style_text_color(btn, UI_COLOR_DIM, LV_PART_MAIN);
    lv_obj_set_style_text_font(btn, UI_FONT_BODY, LV_PART_MAIN);

    // Selected: the accent-filled chip the header strip draws, so a page
    // whose bar is still in the content reads the same as one whose bar
    // moved up.
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_PART_MAIN | checked);
    lv_obj_set_style_bg_color(btn, UI_COLOR_ACCENT, LV_PART_MAIN | checked);
    lv_obj_set_style_text_color(btn, UI_COLOR_ACCENT_FG, LV_PART_MAIN | checked);
}

lv_obj_t* tabGroupAddTab(lv_obj_t* tabview, const char* title) {
    if (!tabview) {
        return nullptr;
    }
    lv_obj_t* tab = lv_tabview_add_tab(tabview, title);
    if (!tab) {
        return nullptr;
    }
    lv_obj_set_style_bg_color(tab, UI_COLOR_BG, 0);
    lv_obj_set_style_pad_all(tab, 0, 0);
    lv_obj_set_style_border_width(tab, 0, 0);
    lv_obj_remove_flag(tab, LV_OBJ_FLAG_SCROLLABLE);

    if (tabview == s_header_tabview) {
        if (s_title_count < HeaderTabs::kMaxTabs)
            s_titles[s_title_count++] = title;
        publishHeader(tabview);
        return tab;
    }

    // The button this tab just added is the bar's last child.
    lv_obj_t* bar = lv_tabview_get_tab_bar(tabview);
    if (bar) {
        const uint32_t n = lv_obj_get_child_count(bar);
        if (n > 0) {
            styleTabButton(lv_obj_get_child(bar, static_cast<int32_t>(n - 1)));
        }
    }
    return tab;
}

void tabGroupSetActive(lv_obj_t* tabview, uint32_t index, bool notify) {
    if (!tabview || index >= lv_tabview_get_tab_count(tabview))
        return;
    const bool changed = lv_tabview_get_tab_active(tabview) != index;
    if (changed)
        lv_tabview_set_active(tabview, index, LV_ANIM_OFF);
    if (tabview == s_header_tabview)
        UINavigator::instance().headerTabs().setActive(index);
    if (changed && notify)
        lv_obj_send_event(tabview, LV_EVENT_VALUE_CHANGED, nullptr);
}

bool tabGroupUsesHeader(const lv_obj_t* tabview) {
    return tabview && tabview == s_header_tabview;
}

bool tabGroupTabCenter(lv_obj_t* tabview, uint32_t index, int32_t* x, int32_t* y) {
    if (!tabview)
        return false;
    if (tabview == s_header_tabview)
        return UINavigator::instance().headerTabs().chipCenter(index, x, y);
    lv_obj_t* bar = lv_tabview_get_tab_bar(tabview);
    if (!bar || index >= lv_obj_get_child_count(bar))
        return false;
    lv_obj_t* btn = lv_obj_get_child(bar, static_cast<int32_t>(index));
    lv_obj_update_layout(btn);
    lv_area_t a;
    lv_obj_get_coords(btn, &a);
    *x = (a.x1 + a.x2) / 2;
    *y = (a.y1 + a.y2) / 2;
    return true;
}

}  // namespace wavex_ui
