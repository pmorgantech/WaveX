// WaveX scrolling pick list
#include "ui_pick_list.h"

#include "ui_theme.h"

namespace wavex_ui {

void PickList::create(lv_obj_t* parent,
                      int32_t x,
                      int32_t y,
                      int32_t w,
                      int32_t h,
                      int count,
                      const std::function<PickListEntry(int)>& entry,
                      std::function<void(int)> on_tap) {
    on_tap_ = std::move(on_tap);
    rows_.assign(static_cast<size_t>(count < 0 ? 0 : count), nullptr);
    list_ = lv_obj_create(parent);
    ui_theme_apply_container_style(list_, true);
    lv_obj_set_pos(list_, x, y);
    lv_obj_set_size(list_, w, h);
    lv_obj_set_style_pad_all(list_, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_row(list_, 4, LV_PART_MAIN);
    lv_obj_set_flex_flow(list_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(list_, LV_DIR_VER);
    for (int i = 0; i < count; ++i) {
        const PickListEntry e = entry(i);
        if (e.group) {
            lv_obj_t* header = lv_label_create(list_);
            lv_label_set_text(header, e.group);
            lv_obj_set_style_text_font(header, UI_FONT_LABEL, LV_PART_MAIN);
            lv_obj_set_style_text_color(header, UI_COLOR_DIM, LV_PART_MAIN);
            lv_obj_set_style_pad_top(header, i ? 12 : 2, LV_PART_MAIN);
        }
        lv_obj_t* row = lv_obj_create(list_);
        lv_obj_set_size(row, lv_pct(100), 64);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_radius(row, 8, LV_PART_MAIN);
        lv_obj_set_style_border_width(row, 1, LV_PART_MAIN);
        lv_obj_set_style_border_color(row, UI_COLOR_LINE, LV_PART_MAIN);
        lv_obj_set_user_data(row, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
        lv_obj_add_event_cb(
            row,
            [](lv_event_t* ev) {
                auto* self = static_cast<PickList*>(lv_event_get_user_data(ev));
                auto* target = static_cast<lv_obj_t*>(lv_event_get_current_target(ev));
                const int index =
                    static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(target)));
                self->select(index);
                if (self->on_tap_)
                    self->on_tap_(index);
            },
            LV_EVENT_CLICKED,
            this);
        lv_obj_t* text = lv_label_create(row);
        lv_label_set_text(text, e.label);
        lv_obj_set_style_text_font(text, UI_FONT_BODY, LV_PART_MAIN);
        lv_obj_align(text, LV_ALIGN_LEFT_MID, 8, 0);
        rows_[static_cast<size_t>(i)] = row;
        paint(i, false);
    }
    selected_ = 0;
    select(0);
}

void PickList::paint(int index, bool selected) {
    if (index < 0 || index >= count())
        return;
    lv_obj_t* row = rows_[static_cast<size_t>(index)];
    if (!row)
        return;
    lv_obj_set_style_bg_color(row, selected ? UI_COLOR_ACCENT : UI_COLOR_CARD, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_text_color(
        lv_obj_get_child(row, 0), selected ? UI_COLOR_ACCENT_FG : UI_COLOR_FG, LV_PART_MAIN);
}

void PickList::select(int index) {
    if (rows_.empty())
        return;
    index = index < 0 ? 0 : index >= count() ? count() - 1 : index;
    if (index != selected_)
        paint(selected_, false);
    selected_ = index;
    paint(selected_, true);
    if (lv_obj_t* row = rows_[static_cast<size_t>(selected_)])
        lv_obj_scroll_to_view(row, LV_ANIM_ON);
}

void PickList::forget() {
    list_ = nullptr;
    rows_.clear();
}

}  // namespace wavex_ui
