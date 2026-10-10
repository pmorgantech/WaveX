// WaveX header tab strip
#include "ui/ui_header_tabs.h"

#include "../styles/ui_styles.h"

#include <cstring>

namespace wavex_ui {
namespace {

constexpr int kStripPad = 3;
constexpr int kStripGap = 2;
constexpr int kChipH = UI_HEADER_TAB_H - 2 * kStripPad;

void setHidden(lv_obj_t* obj, bool hidden) {
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) == hidden)
        return;
    if (hidden)
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

void setChecked(lv_obj_t* obj, bool on) {
    if (lv_obj_has_state(obj, LV_STATE_CHECKED) == on)
        return;
    if (on)
        lv_obj_add_state(obj, LV_STATE_CHECKED);
    else
        lv_obj_remove_state(obj, LV_STATE_CHECKED);
}

}  // namespace

void HeaderTabs::create(lv_obj_t* header, OnLayout on_layout, void* layout_user) {
    on_layout_ = on_layout;
    layout_user_ = layout_user;
    on_select_ = nullptr;
    user_ = nullptr;
    count_ = 0;
    active_ = 0;
    dense_ = false;
    natural_w_ = 0;
    scrolling_ = false;

    // The well the chips sit in: page-coloured against the chrome, so the
    // selected chip's accent fill has something to be inside of.
    strip_ = lv_obj_create(header);
    lv_obj_remove_style_all(strip_);
    lv_obj_set_style_bg_color(strip_, UI_COLOR_BG, 0);
    lv_obj_set_style_bg_opa(strip_, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(strip_, UI_RADIUS_CHIP + kStripGap, 0);
    lv_obj_set_style_pad_all(strip_, kStripPad, 0);
    lv_obj_set_style_pad_column(strip_, kStripGap, 0);
    lv_obj_set_style_text_font(strip_, UI_FONT_TAB, 0);
    lv_obj_set_size(strip_, LV_SIZE_CONTENT, UI_HEADER_TAB_H);
    lv_obj_set_flex_flow(strip_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(strip_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(strip_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(strip_, LV_OBJ_FLAG_HIDDEN);

    const UIStyles& s = uiStyles();
    for (uint32_t i = 0; i < kMaxTabs; ++i) {
        chips_[i] = lv_button_create(strip_);
        lv_obj_remove_style_all(chips_[i]);
        lv_obj_add_style(chips_[i], &s.tab, 0);
        lv_obj_add_style(chips_[i], &s.tab_checked, LV_STATE_CHECKED);
        lv_obj_set_size(chips_[i], LV_SIZE_CONTENT, kChipH);
        lv_obj_add_flag(chips_[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_user_data(chips_[i], reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
        lv_obj_add_event_cb(chips_[i], chipEvent, LV_EVENT_CLICKED, this);
        labels_[i] = lv_label_create(chips_[i]);
        lv_label_set_text(labels_[i], "");
        lv_obj_center(labels_[i]);
    }
}

void HeaderTabs::set(
    const char* const* titles, uint32_t count, uint32_t active, OnSelect on_select, void* user) {
    if (!strip_)
        return;
    if (count > kMaxTabs)
        count = kMaxTabs;
    on_select_ = on_select;
    user_ = user;

    const bool dense = count >= UI_HEADER_TAB_DENSE_COUNT;
    if (dense != dense_ || count_ == 0) {
        dense_ = dense;
        lv_obj_set_style_text_font(strip_, dense ? UI_FONT_TAB_DENSE : UI_FONT_TAB, 0);
        const int pad = dense ? UI_HEADER_TAB_PAD_X_DENSE : UI_HEADER_TAB_PAD_X;
        for (auto* chip: chips_) {
            if (lv_obj_get_style_pad_left(chip, LV_PART_MAIN) != pad)
                lv_obj_set_style_pad_hor(chip, pad, 0);
        }
    }
    for (uint32_t i = 0; i < kMaxTabs; ++i) {
        if (i < count) {
            const char* title = titles[i] ? titles[i] : "";
            if (std::strcmp(lv_label_get_text(labels_[i]), title) != 0)
                lv_label_set_text(labels_[i], title);
            setHidden(chips_[i], false);
            setChecked(chips_[i], i == active);
        } else {
            setHidden(chips_[i], true);
        }
    }
    count_ = count;
    active_ = active < count ? active : 0;
    // Relabelled chips change the strip's natural width; place() measures it again.
    natural_w_ = 0;
    lv_obj_set_width(strip_, LV_SIZE_CONTENT);
    setHidden(strip_, count == 0);
    if (on_layout_)
        on_layout_(layout_user_);
}

void HeaderTabs::setActive(uint32_t index) {
    if (!strip_ || index >= count_)
        return;
    if (index != active_)
        setChecked(chips_[active_], false);
    setChecked(chips_[index], true);
    active_ = index;
    scrollToActive();
}

void HeaderTabs::scrollToActive() {
    // A scrolling strip keeps the current tab visible; a strip that fits has nothing to
    // scroll. Layout must be current or the chip's coordinates are stale.
    if (!strip_ || !scrolling_ || active_ >= count_)
        return;
    lv_obj_update_layout(strip_);
    lv_obj_scroll_to_view(chips_[active_], LV_ANIM_OFF);
}

void HeaderTabs::clear() {
    if (!strip_)
        return;
    const bool was_empty = count_ == 0 && lv_obj_has_flag(strip_, LV_OBJ_FLAG_HIDDEN);
    count_ = 0;
    active_ = 0;
    natural_w_ = 0;
    scrolling_ = false;
    on_select_ = nullptr;
    user_ = nullptr;
    if (was_empty)
        return;
    for (auto* chip: chips_)
        setHidden(chip, true);
    setHidden(strip_, true);
    if (on_layout_)
        on_layout_(layout_user_);
}

void HeaderTabs::place(int32_t right_x, int32_t max_width) {
    if (!strip_ || count_ == 0)
        return;
    // Content-sized, so the natural width is only known once the chips are laid out.
    if (natural_w_ == 0) {
        lv_obj_set_width(strip_, LV_SIZE_CONTENT);
        lv_obj_update_layout(strip_);
        natural_w_ = lv_obj_get_width(strip_);
    }
    // Too many tabs for the room: clamp the strip and let it scroll (by drag, and to keep
    // the current tab in view).
    const bool scrolling = max_width > 0 && natural_w_ > max_width;
    const int32_t w = scrolling ? max_width : natural_w_;
    if (lv_obj_get_width(strip_) != w)
        lv_obj_set_width(strip_, w);
    if (scrolling != scrolling_) {
        scrolling_ = scrolling;
        if (scrolling) {
            lv_obj_add_flag(strip_, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_scroll_dir(strip_, LV_DIR_HOR);
            lv_obj_set_scrollbar_mode(strip_, LV_SCROLLBAR_MODE_OFF);
        } else {
            lv_obj_scroll_to_x(strip_, 0, LV_ANIM_OFF);
            lv_obj_remove_flag(strip_, LV_OBJ_FLAG_SCROLLABLE);
        }
    }
    // lv_obj_set_pos() compares before writing, so re-placing an unmoved
    // strip does not invalidate the header.
    lv_obj_set_pos(strip_, right_x - w, (UI_HEADER_HEIGHT - UI_HEADER_TAB_H) / 2);
    scrollToActive();
}

int32_t HeaderTabs::left() const {
    if (!strip_ || count_ == 0)
        return UI_HEADER_STATUS_X;
    return lv_obj_get_x(strip_);
}

bool HeaderTabs::chipCenter(uint32_t index, int32_t* x, int32_t* y) const {
    if (!strip_ || index >= count_ || !chips_[index])
        return false;
    lv_obj_update_layout(chips_[index]);
    lv_area_t a;
    lv_obj_get_coords(chips_[index], &a);
    *x = (a.x1 + a.x2) / 2;
    *y = (a.y1 + a.y2) / 2;
    return true;
}

void HeaderTabs::chipEvent(lv_event_t* e) {
    auto* self = static_cast<HeaderTabs*>(lv_event_get_user_data(e));
    auto* chip = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (!self || !chip || !self->on_select_)
        return;
    const auto index =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(chip)));
    if (index < self->count_)
        self->on_select_(self->user_, index);
}

}  // namespace wavex_ui
