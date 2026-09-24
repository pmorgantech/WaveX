// WaveX name-entry sheet
#include "ui_name_sheet.h"

#include "ui_controls.h"
#include "ui_styles.h"
#include "ui_theme.h"

#include <cstdio>
#include <cstring>

namespace wavex_ui {

const char* const kNameSheetFileChars =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -_.";

namespace {

// Sheet geometry, from the design's keyboard sheet: 420 px over dimmed
// content, a 60 px field with its counter, four rows of keys.
constexpr int kSheetH = 420;
constexpr int kSheetPad = UI_PAGE_PAD;
constexpr int kFieldH = 60;
constexpr int kFieldRowH = 64;
constexpr int kCounterW = 110;
constexpr int kKeyGap = 8;
constexpr int kMaxText = 64;

// Dark keys: mode switches, backspace, cursor and OK. The CHECKED bit is
// what lv_keyboard's own default maps use for the same purpose, and it is
// what static_cast<lv_style_selector_t>(LV_PART_ITEMS | LV_STATE_CHECKED) styles.
// lv_buttonmatrix_ctrl_t is an enum in LVGL 9.5, so the width-or-flags values are built through
// casts.
constexpr lv_buttonmatrix_ctrl_t W(unsigned width) {
    return static_cast<lv_buttonmatrix_ctrl_t>(width);
}
constexpr lv_buttonmatrix_ctrl_t D(unsigned width) {
    return static_cast<lv_buttonmatrix_ctrl_t>(
        static_cast<unsigned>(LV_KEYBOARD_CTRL_BUTTON_FLAGS) | width);
}

// Four rows, ASCII plus the LVGL symbol glyphs the built-in fonts carry.
// "1#", "ABC" and "abc" are what lv_keyboard's default handler switches
// modes on; LV_SYMBOL_OK raises LV_EVENT_READY.
const char* const kLower[] = {"1#",
                              "q",
                              "w",
                              "e",
                              "r",
                              "t",
                              "y",
                              "u",
                              "i",
                              "o",
                              "p",
                              LV_SYMBOL_BACKSPACE,
                              "\n",
                              "ABC",
                              "a",
                              "s",
                              "d",
                              "f",
                              "g",
                              "h",
                              "j",
                              "k",
                              "l",
                              "-",
                              "\n",
                              "_",
                              "z",
                              "x",
                              "c",
                              "v",
                              "b",
                              "n",
                              "m",
                              ".",
                              ",",
                              "\n",
                              LV_SYMBOL_LEFT,
                              " ",
                              LV_SYMBOL_RIGHT,
                              LV_SYMBOL_OK,
                              ""};
const char* const kUpper[] = {"1#",
                              "Q",
                              "W",
                              "E",
                              "R",
                              "T",
                              "Y",
                              "U",
                              "I",
                              "O",
                              "P",
                              LV_SYMBOL_BACKSPACE,
                              "\n",
                              "abc",
                              "A",
                              "S",
                              "D",
                              "F",
                              "G",
                              "H",
                              "J",
                              "K",
                              "L",
                              "-",
                              "\n",
                              "_",
                              "Z",
                              "X",
                              "C",
                              "V",
                              "B",
                              "N",
                              "M",
                              ".",
                              ",",
                              "\n",
                              LV_SYMBOL_LEFT,
                              " ",
                              LV_SYMBOL_RIGHT,
                              LV_SYMBOL_OK,
                              ""};
const lv_buttonmatrix_ctrl_t kLetterCtrl[] = {
    D(3), W(2),  W(2), W(2), W(2), W(2), W(2), W(2), W(2), W(2), W(2), D(3),  // 1# q..p bksp
    D(4), W(2),  W(2), W(2), W(2), W(2), W(2), W(2), W(2), W(2), W(2),        // ABC a..l -
    D(2), W(2),  W(2), W(2), W(2), W(2), W(2), W(2), W(2), W(2),              // _ z..m . ,
    D(3), W(12), D(3), D(3)};                                                 // < space > ok

const char* const kSpecial[] = {"abc",
                                "1",
                                "2",
                                "3",
                                "4",
                                "5",
                                "6",
                                "7",
                                "8",
                                "9",
                                "0",
                                LV_SYMBOL_BACKSPACE,
                                "\n",
                                "ABC",
                                "-",
                                "_",
                                ".",
                                ",",
                                "(",
                                ")",
                                "&",
                                "+",
                                "=",
                                "\n",
                                "#",
                                "@",
                                "!",
                                "?",
                                "%",
                                "*",
                                "'",
                                "$",
                                "~",
                                "\n",
                                LV_SYMBOL_LEFT,
                                " ",
                                LV_SYMBOL_RIGHT,
                                LV_SYMBOL_OK,
                                ""};
const lv_buttonmatrix_ctrl_t kSpecialCtrl[] = {
    D(3), W(2),  W(2), W(2), W(2), W(2), W(2), W(2), W(2), W(2), W(2), D(3),  // abc 1..0 bksp
    D(4), W(2),  W(2), W(2), W(2), W(2), W(2), W(2), W(2), W(2),  // ABC - _ . , ( ) & + =
    W(2), W(2),  W(2), W(2), W(2), W(2), W(2), W(2), W(2),        // # @ ! ? % * ' $ ~
    D(3), W(12), D(3), D(3)};                                     // < space > ok

struct SheetData {
    std::function<void(const char*)> on_confirm;
    std::function<void()> on_cancel;
    lv_obj_t* input = nullptr;
    lv_obj_t* counter = nullptr;
    uint16_t max_len = 0;
    bool pending_confirm = false;
    bool pending_cancel = false;
    bool async_scheduled = false;
    char text[kMaxText]{};
};

void refreshCounter(SheetData* d) {
    if (!d->counter || !d->input)
        return;
    char buf[24];
    std::snprintf(buf,
                  sizeof(buf),
                  "%u / %u",
                  static_cast<unsigned>(std::strlen(lv_textarea_get_text(d->input))),
                  static_cast<unsigned>(d->max_len));
    labelSet(d->counter, buf);
}

// Deferred delivery: the page's callback may close the sheet, which deletes
// the keyboard that raised the event. Copy the text first, then clear the
// pending flags, then call - the callback may free `d` through the close.
void fire(void* user) {
    auto* d = static_cast<SheetData*>(user);
    d->async_scheduled = false;
    const bool confirm = d->pending_confirm;
    const bool cancel = d->pending_cancel;
    d->pending_confirm = d->pending_cancel = false;
    if (confirm && d->on_confirm) {
        char text[kMaxText];
        std::strncpy(text, d->input ? lv_textarea_get_text(d->input) : "", sizeof(text) - 1);
        text[sizeof(text) - 1] = '\0';
        auto cb = d->on_confirm;
        cb(text);
        return;
    }
    if (cancel && d->on_cancel) {
        auto cb = d->on_cancel;
        cb();
    }
}

void schedule(SheetData* d) {
    if (d->async_scheduled)
        return;
    if (lv_async_call(fire, d) == LV_RESULT_OK)
        d->async_scheduled = true;
}

void keyboardEvent(lv_event_t* e) {
    auto* d = static_cast<SheetData*>(lv_event_get_user_data(e));
    if (!d)
        return;
    switch (lv_event_get_code(e)) {
        case LV_EVENT_READY:
            d->pending_confirm = true;
            schedule(d);
            break;
        case LV_EVENT_CANCEL:
            d->pending_cancel = true;
            schedule(d);
            break;
        default:
            break;
    }
}

void inputEvent(lv_event_t* e) {
    refreshCounter(static_cast<SheetData*>(lv_event_get_user_data(e)));
}

void dimDelete(lv_event_t* e) {
    auto* d = static_cast<SheetData*>(lv_event_get_user_data(e));
    if (!d)
        return;
    if (d->async_scheduled)
        lv_async_call_cancel(fire, d);
    delete d;
}

SheetData* data(const NameSheet& sheet) {
    return sheet.dim ? static_cast<SheetData*>(lv_obj_get_user_data(sheet.dim)) : nullptr;
}

}  // namespace

NameSheet nameSheetOpen(lv_obj_t* page_root,
                        const NameSheetConfig& config,
                        std::function<void(const char*)> on_confirm,
                        std::function<void()> on_cancel) {
    NameSheet s;
    if (!page_root)
        return s;
    const UIStyles& st = uiStyles();
    auto* d = new SheetData;
    d->on_confirm = std::move(on_confirm);
    d->on_cancel = std::move(on_cancel);
    d->max_len = config.max_len ? config.max_len : 1;

    // The scrim: one object at 70 % over the page, clickable so a touch
    // beside the sheet lands on nothing. The design keeps the context
    // visible through it, so the page is not hidden, only dimmed.
    s.dim = lv_obj_create(page_root);
    lv_obj_remove_style_all(s.dim);
    lv_obj_set_size(s.dim, lv_pct(100), lv_pct(100));
    lv_obj_set_pos(s.dim, 0, 0);
    lv_obj_set_style_bg_color(s.dim, UI_COLOR_BG, 0);
    lv_obj_set_style_bg_opa(s.dim, LV_OPA_70, 0);
    lv_obj_add_flag(s.dim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s.dim, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_user_data(s.dim, d);
    lv_obj_add_event_cb(s.dim, dimDelete, LV_EVENT_DELETE, d);

    // The sheet's bottom corners sit below the content edge, so only the top
    // ones round - the card overhangs by its radius and the root clips it.
    s.sheet = lv_obj_create(s.dim);
    lv_obj_remove_style_all(s.sheet);
    lv_obj_add_style(s.sheet, &st.card, 0);
    lv_obj_set_style_radius(s.sheet, UI_RADIUS_PANEL + 4, 0);
    lv_obj_set_style_pad_all(s.sheet, kSheetPad, 0);
    lv_obj_set_size(s.sheet, lv_pct(100), kSheetH + UI_RADIUS_PANEL + 4);
    lv_obj_align(s.sheet, LV_ALIGN_BOTTOM_MID, 0, UI_RADIUS_PANEL + 4);
    lv_obj_remove_flag(s.sheet, LV_OBJ_FLAG_SCROLLABLE);

    s.input = lv_textarea_create(s.sheet);
    lv_obj_remove_style_all(s.input);
    lv_textarea_set_one_line(s.input, true);
    lv_textarea_set_max_length(s.input, d->max_len);
    if (config.accepted)
        lv_textarea_set_accepted_chars(s.input, config.accepted);
    lv_textarea_set_placeholder_text(s.input, config.placeholder ? config.placeholder : "");
    lv_obj_set_pos(s.input, 0, 0);
    lv_obj_set_size(s.input, lv_pct(100), kFieldH);
    lv_obj_set_width(s.input, UI_CONTENT_WIDTH - 2 * kSheetPad - kCounterW - kSheetPad);
    lv_obj_set_style_bg_color(s.input, UI_COLOR_BG, 0);
    lv_obj_set_style_bg_opa(s.input, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s.input, UI_BORDER_WIDTH_FOCUS, 0);
    lv_obj_set_style_border_color(s.input, UI_COLOR_ACCENT, 0);
    lv_obj_set_style_radius(s.input, UI_RADIUS_CONTROL, 0);
    lv_obj_set_style_pad_hor(s.input, 16, 0);
    lv_obj_set_style_pad_ver(s.input, (kFieldH - lv_font_get_line_height(UI_FONT_TITLE)) / 2, 0);
    lv_obj_set_style_text_font(s.input, UI_FONT_TITLE, 0);
    lv_obj_set_style_text_color(s.input, UI_COLOR_FG, 0);
    lv_obj_set_style_text_color(s.input, UI_COLOR_DIMMER, LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_bg_color(s.input, UI_COLOR_ACCENT, LV_PART_CURSOR);
    lv_obj_set_style_bg_opa(
        s.input, LV_OPA_COVER, static_cast<lv_style_selector_t>(LV_PART_CURSOR | LV_STATE_FOCUSED));
    lv_obj_set_style_anim_duration(s.input, 0, LV_PART_CURSOR);
    lv_obj_add_state(s.input, LV_STATE_FOCUSED);
    if (config.initial && config.initial[0])
        lv_textarea_set_text(s.input, config.initial);
    lv_textarea_set_cursor_pos(s.input, LV_TEXTAREA_CURSOR_LAST);
    d->input = s.input;
    lv_obj_add_event_cb(s.input, inputEvent, LV_EVENT_VALUE_CHANGED, d);

    s.counter = lv_label_create(s.sheet);
    lv_obj_set_style_text_font(s.counter, UI_FONT_MONO_SMALL, 0);
    lv_obj_set_style_text_color(s.counter, UI_COLOR_DIM, 0);
    lv_obj_set_style_text_align(s.counter, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_width(s.counter, kCounterW);
    lv_obj_align(s.counter,
                 LV_ALIGN_TOP_RIGHT,
                 0,
                 (kFieldH - lv_font_get_line_height(UI_FONT_MONO_SMALL)) / 2);
    lv_label_set_text(s.counter, "");
    d->counter = s.counter;
    refreshCounter(d);

    s.keyboard = lv_keyboard_create(s.sheet);
    lv_obj_remove_style_all(s.keyboard);
    lv_obj_set_style_pad_all(s.keyboard, 0, 0);
    lv_obj_set_style_pad_gap(s.keyboard, kKeyGap, 0);
    lv_obj_set_style_bg_opa(s.keyboard, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(s.keyboard, UI_COLOR_CARD_ALT, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(s.keyboard, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_radius(s.keyboard, UI_RADIUS_CONTROL - 2, LV_PART_ITEMS);
    lv_obj_set_style_text_color(s.keyboard, UI_COLOR_FG, LV_PART_ITEMS);
    lv_obj_set_style_text_font(s.keyboard, UI_FONT_TITLE, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(s.keyboard,
                              UI_COLOR_LINE,
                              static_cast<lv_style_selector_t>(LV_PART_ITEMS | LV_STATE_CHECKED));
    lv_obj_set_style_bg_color(s.keyboard,
                              UI_COLOR_DIMMER,
                              static_cast<lv_style_selector_t>(LV_PART_ITEMS | LV_STATE_PRESSED));
    lv_obj_set_size(s.keyboard, lv_pct(100), kSheetH - 2 * kSheetPad - kFieldRowH - kKeyGap);
    lv_obj_set_pos(s.keyboard, 0, kFieldRowH + kKeyGap);
    lv_keyboard_set_map(s.keyboard, LV_KEYBOARD_MODE_TEXT_LOWER, kLower, kLetterCtrl);
    lv_keyboard_set_map(s.keyboard, LV_KEYBOARD_MODE_TEXT_UPPER, kUpper, kLetterCtrl);
    lv_keyboard_set_map(s.keyboard, LV_KEYBOARD_MODE_SPECIAL, kSpecial, kSpecialCtrl);
    lv_keyboard_set_mode(s.keyboard, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_keyboard_set_textarea(s.keyboard, s.input);
    lv_obj_add_event_cb(s.keyboard, keyboardEvent, LV_EVENT_READY, d);
    lv_obj_add_event_cb(s.keyboard, keyboardEvent, LV_EVENT_CANCEL, d);
    return s;
}

void nameSheetClose(NameSheet& sheet) {
    if (sheet.dim)
        lv_obj_delete(sheet.dim);  // dimDelete cancels a queued callback and frees the data
    sheet = NameSheet{};
}

const char* nameSheetText(const NameSheet& sheet) {
    return sheet.input ? lv_textarea_get_text(sheet.input) : "";
}

void nameSheetConfirm(NameSheet& sheet) {
    SheetData* d = data(sheet);
    if (!d || !d->on_confirm)
        return;
    char text[kMaxText];
    std::strncpy(text, nameSheetText(sheet), sizeof(text) - 1);
    text[sizeof(text) - 1] = '\0';
    auto cb = d->on_confirm;  // the callback may close the sheet and free d
    cb(text);
}

void nameSheetCancel(NameSheet& sheet) {
    SheetData* d = data(sheet);
    if (!d || !d->on_cancel)
        return;
    auto cb = d->on_cancel;
    cb();
}

}  // namespace wavex_ui
