// WaveX shared static styles
#include "ui_styles.h"

#include "ui_theme.h"

namespace wavex_ui {
namespace {

void flat(lv_style_t* s) {
    lv_style_init(s);
    lv_style_set_border_width(s, 0);
    lv_style_set_outline_width(s, 0);
    lv_style_set_shadow_width(s, 0);
    lv_style_set_pad_all(s, 0);
    lv_style_set_radius(s, 0);
}

// A softkey card: filled, rounded, label centred by the bar. Text properties
// live on the card so the label inherits them and needs no styling of its own.
void key(lv_style_t* s, lv_color_t bg, lv_color_t fg) {
    flat(s);
    lv_style_set_bg_opa(s, LV_OPA_COVER);
    lv_style_set_bg_color(s, bg);
    lv_style_set_radius(s, UI_RADIUS_CARD);
    lv_style_set_pad_hor(s, UI_PADDING_SMALL);
    lv_style_set_text_color(s, fg);
    lv_style_set_text_font(s, UI_FONT_SOFTKEY);
}

void pressed(lv_style_t* s, lv_color_t bg) {
    lv_style_init(s);
    lv_style_set_bg_color(s, bg);
}

}  // namespace

const UIStyles& uiStyles() {
    static UIStyles s;
    static bool ready = false;
    if (ready)
        return s;

    flat(&s.screen);
    lv_style_set_bg_opa(&s.screen, LV_OPA_COVER);
    lv_style_set_bg_color(&s.screen, UI_COLOR_BG);

    flat(&s.chrome);
    lv_style_set_bg_opa(&s.chrome, LV_OPA_COVER);
    lv_style_set_bg_color(&s.chrome, UI_COLOR_CHROME);

    flat(&s.card);
    lv_style_set_bg_opa(&s.card, LV_OPA_COVER);
    lv_style_set_bg_color(&s.card, UI_COLOR_CARD);
    lv_style_set_border_width(&s.card, UI_BORDER_WIDTH);
    lv_style_set_border_color(&s.card, UI_COLOR_LINE);
    lv_style_set_radius(&s.card, UI_RADIUS_PANEL);

    lv_style_init(&s.card_focus);
    lv_style_set_border_width(&s.card_focus, UI_BORDER_WIDTH_FOCUS);
    lv_style_set_border_color(&s.card_focus, UI_COLOR_ACCENT);

    flat(&s.well);
    lv_style_set_bg_opa(&s.well, LV_OPA_COVER);
    lv_style_set_bg_color(&s.well, UI_COLOR_BG);
    lv_style_set_radius(&s.well, UI_RADIUS_CONTROL);
    lv_style_set_pad_all(&s.well, 4);
    lv_style_set_pad_gap(&s.well, 4);

    key(&s.key, UI_COLOR_CARD_ALT, UI_COLOR_FG);
    pressed(&s.key_pressed, UI_COLOR_LINE);
    key(&s.key_primary, UI_COLOR_ACCENT, UI_COLOR_ACCENT_FG);
    pressed(&s.key_primary_pressed, UI_COLOR_ACCENT_PRESSED);
    key(&s.key_destructive, UI_COLOR_CARD_ALT, UI_COLOR_ERR);
    key(&s.key_disabled, UI_COLOR_CARD, UI_COLOR_DIMMER);
    // Ghost: the slot exists, nothing lives in it. An outline in the rule
    // colour on the bar's own fill, so the six positions stay countable
    // without a sixth card competing with the five that do something.
    key(&s.key_ghost, UI_COLOR_CHROME, UI_COLOR_DIMMER);
    lv_style_set_bg_opa(&s.key_ghost, LV_OPA_TRANSP);
    lv_style_set_border_width(&s.key_ghost, UI_BORDER_WIDTH);
    lv_style_set_border_color(&s.key_ghost, UI_COLOR_LINE);
    key(&s.key_shift, UI_COLOR_SHIFT, UI_COLOR_ACCENT_FG);
    pressed(&s.key_shift_pressed, UI_COLOR_ACCENT_PRESSED);

    flat(&s.seg);
    lv_style_set_bg_opa(&s.seg, LV_OPA_TRANSP);
    lv_style_set_radius(&s.seg, UI_RADIUS_SEGMENT);
    lv_style_set_text_color(&s.seg, UI_COLOR_DIM);
    lv_style_set_text_font(&s.seg, UI_FONT_BODY);
    lv_style_init(&s.seg_checked);
    lv_style_set_bg_opa(&s.seg_checked, LV_OPA_COVER);
    lv_style_set_bg_color(&s.seg_checked, UI_COLOR_ACCENT);
    lv_style_set_text_color(&s.seg_checked, UI_COLOR_ACCENT_FG);
    lv_style_init(&s.seg_pressed);
    lv_style_set_bg_opa(&s.seg_pressed, LV_OPA_COVER);
    lv_style_set_bg_color(&s.seg_pressed, UI_COLOR_CARD_ALT);
    lv_style_init(&s.seg_disabled);
    lv_style_set_text_color(&s.seg_disabled, UI_COLOR_DIMMER);

    flat(&s.tab);
    lv_style_set_bg_opa(&s.tab, LV_OPA_TRANSP);
    lv_style_set_radius(&s.tab, UI_RADIUS_CHIP);
    lv_style_set_pad_hor(&s.tab, UI_HEADER_TAB_PAD_X);
    lv_style_set_text_color(&s.tab, UI_COLOR_DIM);
    lv_style_init(&s.tab_checked);
    lv_style_set_bg_opa(&s.tab_checked, LV_OPA_COVER);
    lv_style_set_bg_color(&s.tab_checked, UI_COLOR_ACCENT);
    lv_style_set_text_color(&s.tab_checked, UI_COLOR_ACCENT_FG);

    flat(&s.chip);
    lv_style_set_bg_opa(&s.chip, LV_OPA_COVER);
    lv_style_set_bg_color(&s.chip, UI_COLOR_LINE);
    lv_style_set_radius(&s.chip, UI_RADIUS_BADGE);
    lv_style_set_pad_hor(&s.chip, 7);
    lv_style_set_pad_ver(&s.chip, 3);
    lv_style_set_text_color(&s.chip, UI_COLOR_DIM);
    lv_style_set_text_font(&s.chip, UI_FONT_MONO_MICRO);
    lv_style_init(&s.chip_checked);
    lv_style_set_bg_color(&s.chip_checked, UI_COLOR_ACCENT);
    lv_style_set_text_color(&s.chip_checked, UI_COLOR_ACCENT_FG);

    flat(&s.pill);
    lv_style_set_bg_opa(&s.pill, LV_OPA_COVER);
    lv_style_set_bg_color(&s.pill, UI_COLOR_OK);
    lv_style_set_radius(&s.pill, UI_RADIUS_PILL);
    lv_style_set_pad_hor(&s.pill, UI_HEADER_PILL_PAD_X);
    lv_style_set_pad_ver(&s.pill,
                         (UI_HEADER_PILL_H - lv_font_get_line_height(UI_FONT_MONO_SMALL)) / 2);
    lv_style_set_text_color(&s.pill, UI_COLOR_BG);
    lv_style_set_text_font(&s.pill, UI_FONT_MONO_SMALL);

    lv_style_init(&s.label_caps);
    lv_style_set_text_font(&s.label_caps, UI_FONT_LABEL);
    lv_style_set_text_color(&s.label_caps, UI_COLOR_DIM);
    lv_style_set_text_letter_space(&s.label_caps, 2);

    lv_style_init(&s.value_mono);
    lv_style_set_text_font(&s.value_mono, UI_FONT_MONO_HERO);
    lv_style_set_text_color(&s.value_mono, UI_COLOR_FG);

    flat(&s.bar_track);
    lv_style_set_bg_opa(&s.bar_track, LV_OPA_COVER);
    lv_style_set_bg_color(&s.bar_track, UI_COLOR_LINE);
    lv_style_set_radius(&s.bar_track, LV_RADIUS_CIRCLE);
    flat(&s.bar_fill);
    lv_style_set_bg_opa(&s.bar_fill, LV_OPA_COVER);
    lv_style_set_bg_color(&s.bar_fill, UI_COLOR_ACCENT);
    lv_style_set_radius(&s.bar_fill, LV_RADIUS_CIRCLE);

    ready = true;
    return s;
}

}  // namespace wavex_ui
