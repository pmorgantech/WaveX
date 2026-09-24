/**
 * @file ui_styles.h
 * @brief Shared static styles: one lv_style_t per visual role.
 *
 * Every lv_obj_set_style_*() call stores a property on the object itself,
 * which allocates and, when the value changes later, invalidates. A page that
 * builds dozens of cards pays that per card, and page entry is what this UI
 * is slowest at. These styles are initialised once and added to objects by
 * reference, so a card costs one lv_obj_add_style() and a focus change is one
 * state flip (`LV_STATE_CHECKED`) rather than three property writes.
 *
 * The set is the design's list (screen, chrome, card, card_focus, key*, seg*,
 * tab*, chip*, pill, label_caps, value_mono, bar). Pair a base style with a
 * state selector rather than inventing a second base:
 *
 *   lv_obj_add_style(card, &uiStyles().card, 0);
 *   lv_obj_add_style(card, &uiStyles().card_focus, LV_STATE_CHECKED);
 *   lv_obj_add_state(card, LV_STATE_CHECKED);   // focused
 *
 * A theme change lands in ui_theme.h; these read the roles from there and
 * never carry a literal colour. UI task only, like every LVGL call.
 */
#pragma once

#include <lvgl.h>

namespace wavex_ui {

struct UIStyles {
    lv_style_t screen;      ///< page background, no border, no padding
    lv_style_t chrome;      ///< header and softkey bar fill
    lv_style_t card;        ///< card fill, hairline border, panel radius
    lv_style_t card_focus;  ///< add with LV_STATE_CHECKED: 2 px accent border
    lv_style_t well;        ///< inset page-coloured well behind a control

    // Softkey cards. Base and pressed pairs; the bar swaps the pair as a
    // key's role changes rather than rewriting properties.
    lv_style_t key;
    lv_style_t key_pressed;
    lv_style_t key_primary;
    lv_style_t key_primary_pressed;
    lv_style_t key_destructive;
    lv_style_t key_disabled;
    lv_style_t key_ghost;  ///< an empty slot: an outline only
    lv_style_t key_shift;
    lv_style_t key_shift_pressed;

    // Segmented control items (LV_PART_ITEMS on a button matrix).
    lv_style_t seg;
    lv_style_t seg_checked;
    lv_style_t seg_pressed;
    lv_style_t seg_disabled;

    // Header tab chips.
    lv_style_t tab;
    lv_style_t tab_checked;

    // Small mono chips: E1-E4 encoder badges, NOT WIRED, a zone number.
    lv_style_t chip;
    lv_style_t chip_checked;

    lv_style_t pill;        ///< header status pill; fill set by tone
    lv_style_t label_caps;  ///< letter-spaced caps field name
    lv_style_t value_mono;  ///< hero mono value
    lv_style_t bar_track;
    lv_style_t bar_fill;
};

/// The shared set, initialised on first use. Never destroyed: live objects
/// reference these by address.
const UIStyles& uiStyles();

}  // namespace wavex_ui
