// WaveX header cursor chips
#include "ui/ui_cursor_chips.h"

#include "../styles/ui_styles.h"
#include "../styles/ui_theme.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"

#include <cstdio>
#include <cstring>

namespace wavex_ui {
namespace {

constexpr int kChipGap = 6;
constexpr int kChipH = UI_HEADER_PILL_H - 6;
constexpr int kPresetMaxW = 210;
constexpr int kVoiceMaxW = 210;
constexpr int kVoiceMinW = 70;
constexpr int kTrackChipExtClick = 14;  // (64 - kChipH) / 2, rounded down

void setHidden(lv_obj_t* obj, bool hidden) {
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) == hidden)
        return;
    if (hidden)
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

}  // namespace

void CursorChips::create(lv_obj_t* header) {
    const UIStyles& s = uiStyles();
    for (uint32_t i = 0; i < kChips; ++i) {
        chips_[i] = lv_obj_create(header);
        lv_obj_remove_style_all(chips_[i]);
        lv_obj_add_style(chips_[i], &s.chip, 0);
        if (i == 0)
            lv_obj_add_style(chips_[i], &s.chip_checked, 0);  // the Track reads as the anchor
        lv_obj_set_style_text_font(chips_[i], UI_FONT_MONO_SMALL, 0);
        lv_obj_set_style_pad_hor(chips_[i], 9, 0);
        lv_obj_set_style_pad_ver(chips_[i], 4, 0);
        lv_obj_set_size(chips_[i], LV_SIZE_CONTENT, kChipH);
        lv_obj_remove_flag(chips_[i], LV_OBJ_FLAG_SCROLLABLE);
        if (i == 0) {
            // The Track chip is a touch route (it opens the Track picker): keep it
            // clickable and grow its hit area towards the design's 64 px target, since
            // the chip itself is drawn smaller than that.
            lv_obj_set_ext_click_area(chips_[i], kTrackChipExtClick);
        } else {
            lv_obj_remove_flag(chips_[i], LV_OBJ_FLAG_CLICKABLE);
        }
        lv_obj_add_flag(chips_[i], LV_OBJ_FLAG_HIDDEN);
        labels_[i] = lv_label_create(chips_[i]);
        lv_label_set_long_mode(labels_[i], LV_LABEL_LONG_DOT);
        lv_label_set_text(labels_[i], "");
        text_[i][0] = '\0';
        shown_[i] = wanted_[i] = false;
    }
    left_ = 0;
}

const char* CursorChips::text(uint32_t chip) const {
    return chip < kChips ? text_[chip] : "";
}

bool CursorChips::refresh() {
    if (!chips_[0])
        return false;
    char next[kChips][48];
    formatTrackChip(next[0], sizeof(next[0]), getCurrentTrack());
    formatPresetChip(next[1], sizeof(next[1]));
    formatVoiceChip(next[2], sizeof(next[2]));
    bool changed = false;
    for (uint32_t i = 0; i < kChips; ++i) {
        const bool wanted = next[i][0] != '\0';
        if (wanted != wanted_[i]) {
            wanted_[i] = wanted;
            changed = true;
        }
        if (std::strcmp(next[i], text_[i]) != 0) {
            std::memcpy(text_[i], next[i], sizeof(text_[i]));
            text_[i][sizeof(text_[i]) - 1] = '\0';
            lv_label_set_text(labels_[i], text_[i]);
            changed = true;
        }
    }
    return changed;
}

void CursorChips::place(int32_t right_x, int32_t preferred_width, int32_t hard_width) {
    left_ = right_x;
    if (!chips_[0])
        return;
    // Natural widths: a label in DOT mode has none of its own once sized, so measure
    // with the label free to take its content width.
    int32_t natural[kChips] = {};
    for (uint32_t i = 0; i < kChips; ++i) {
        if (!wanted_[i])
            continue;
        lv_obj_set_width(chips_[i], LV_SIZE_CONTENT);
        lv_obj_set_width(labels_[i], LV_SIZE_CONTENT);
        lv_label_set_long_mode(labels_[i], LV_LABEL_LONG_CLIP);
        lv_obj_update_layout(chips_[i]);
        natural[i] = lv_obj_get_width(chips_[i]);
    }
    natural[1] = natural[1] > kPresetMaxW ? kPresetMaxW : natural[1];
    natural[2] = natural[2] > kVoiceMaxW ? kVoiceMaxW : natural[2];
    bool show[kChips] = {wanted_[0], wanted_[1], wanted_[2]};
    auto total = [&]() {
        int32_t sum = 0;
        int count = 0;
        for (uint32_t i = 0; i < kChips; ++i)
            if (show[i]) {
                sum += natural[i];
                ++count;
            }
        return count ? sum + (count - 1) * kChipGap : 0;
    };
    // Priority: Track, Preset and Voice within the preferred width; else Track and
    // Voice (the Preset yields first); else Track and Voice within the hard width,
    // the Voice clipped; else nothing.
    if (total() > preferred_width)
        show[1] = false;
    if (total() > hard_width && show[2]) {
        const int32_t room = hard_width - (show[0] ? natural[0] + kChipGap : 0);
        if (room >= kVoiceMinW)
            natural[2] = room;
        else
            show[2] = false;
    }
    if (total() > hard_width)
        show[0] = show[1] = show[2] = false;
    int32_t x = right_x - total();
    left_ = total() ? x : right_x;
    const int32_t y = (UI_HEADER_HEIGHT - kChipH) / 2;
    for (uint32_t i = 0; i < kChips; ++i) {
        shown_[i] = show[i];
        setHidden(chips_[i], !show[i]);
        if (!show[i])
            continue;
        lv_obj_set_width(chips_[i], natural[i]);
        lv_obj_set_pos(chips_[i], x, y);
        lv_label_set_long_mode(labels_[i], LV_LABEL_LONG_DOT);
        lv_obj_set_width(labels_[i], natural[i] - 18);
        x += natural[i] + kChipGap;
    }
}

}  // namespace wavex_ui
