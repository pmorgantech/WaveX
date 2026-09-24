#ifndef LVGL_H
#define LVGL_H

// Mock LVGL header for unit testing
// Provides minimal types and functions needed by file_browser.cpp

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// LVGL object types
typedef void lv_obj_t;
typedef int32_t lv_coord_t;
typedef struct {
    uint8_t r, g, b;
} lv_color_t;
typedef int lv_style_selector_t;
typedef int lv_align_t;
typedef struct lv_event_t {
    void* target;
    void* current_target;
    void* user_data;
    int code;
} lv_event_t;
typedef void (*lv_event_cb_t)(lv_event_t*);
typedef int lv_event_code_t;
typedef struct {
} lv_font_t;
extern const lv_font_t lv_font_montserrat_18;
extern const lv_font_t lv_font_montserrat_26;
extern const lv_font_t lv_font_montserrat_36;

// LVGL constants
#define LV_ALIGN_TOP_LEFT 0
#define LV_ALIGN_TOP_MID 1
#define LV_ALIGN_TOP_RIGHT 2
#define LV_ALIGN_RIGHT_MID 3
#define LV_ALIGN_LEFT_MID 4
#define LV_ALIGN_CENTER 9
#define LV_OBJ_FLAG_SCROLLABLE 1
#define LV_PART_INDICATOR 1
#define LV_PART_MAIN 0
#define LV_EVENT_CLICKED 0
#define LV_EVENT_SHORT_CLICKED 1

// Added for the WaveX UI v2 Browse relayout: the left-edge accent bar
// (border_side), the mono format/duration columns (text_align, fixed
// width) and the breadcrumb row (flex). Real signatures/values, no-op
// bodies - this stub has no draw pipeline, so there is nothing for them to
// do; they only need to exist so file_browser.cpp links against the mock.
typedef int lv_border_side_t;
#define LV_BORDER_SIDE_NONE 0x00
#define LV_BORDER_SIDE_LEFT 0x04
typedef int lv_text_align_t;
#define LV_TEXT_ALIGN_RIGHT 3
typedef int lv_flex_flow_t;
#define LV_FLEX_FLOW_ROW 0x00
#define LV_FLEX_FLOW_COLUMN 0x01
typedef int lv_flex_align_t;
#define LV_FLEX_ALIGN_START 0
#define LV_FLEX_ALIGN_CENTER 2
#define LV_SIZE_CONTENT 0x7FFFFFFF

// LVGL functions (implemented in test file)
lv_obj_t* lv_obj_create(lv_obj_t* parent);
void lv_obj_set_size(lv_obj_t* obj, lv_coord_t w, lv_coord_t h);
void lv_obj_set_style_bg_color(lv_obj_t* obj, lv_color_t color, lv_style_selector_t selector);
lv_color_t lv_color_hex(uint32_t c);
lv_obj_t* lv_spinner_create(lv_obj_t* parent);
void lv_obj_move_foreground(lv_obj_t* obj);
void lv_obj_remove_flag(lv_obj_t* obj, uint32_t flag);
void lv_obj_set_style_arc_color(lv_obj_t* obj, lv_color_t color, lv_style_selector_t selector);
void lv_obj_set_style_arc_width(lv_obj_t* obj, int32_t w, lv_style_selector_t selector);
extern const lv_font_t lv_font_montserrat_22;
void lv_obj_set_height(lv_obj_t* obj, int32_t h);
void lv_obj_set_style_radius(lv_obj_t* obj, int32_t value, lv_style_selector_t selector);
void lv_obj_set_style_pad_left(lv_obj_t* obj, int32_t value, lv_style_selector_t selector);
void lv_obj_set_style_pad_right(lv_obj_t* obj, int32_t value, lv_style_selector_t selector);
void lv_obj_set_style_border_width(lv_obj_t* obj, int32_t width, lv_style_selector_t selector);
void lv_obj_set_style_pad_all(lv_obj_t* obj, int32_t pad, lv_style_selector_t selector);
void lv_obj_align(lv_obj_t* obj, lv_align_t align, lv_coord_t x_ofs, lv_coord_t y_ofs);
lv_obj_t* lv_label_create(lv_obj_t* parent);
void lv_label_set_text(lv_obj_t* label, const char* text);
lv_obj_t* lv_list_create(lv_obj_t* parent);
void lv_obj_add_event_cb(lv_obj_t* obj,
                         lv_event_cb_t event_cb,
                         lv_event_code_t filter,
                         void* user_data);
void lv_obj_del(lv_obj_t* obj);
lv_coord_t lv_pct(int32_t value);
lv_obj_t* lv_event_get_current_target(lv_event_t* e);
lv_obj_t* lv_event_get_target(lv_event_t* e);
lv_event_code_t lv_event_get_code(lv_event_t* e);
void* lv_event_get_user_data(lv_event_t* e);
lv_obj_t* lv_obj_get_child(lv_obj_t* obj, int32_t id);
int32_t lv_obj_get_child_cnt(lv_obj_t* obj);
void lv_obj_set_style_text_color(lv_obj_t* obj, lv_color_t color, lv_style_selector_t selector);
lv_obj_t* lv_list_add_btn(lv_obj_t* list, const void* img, const char* txt);
void lv_obj_set_style_text_font(lv_obj_t* obj, const void* font, lv_style_selector_t selector);
void lv_obj_set_style_border_color(lv_obj_t* obj, lv_color_t color, lv_style_selector_t selector);
lv_color_t lv_color_make(uint8_t r, uint8_t g, uint8_t b);
void lv_obj_clean(lv_obj_t* obj);
void lv_obj_set_user_data(lv_obj_t* obj, void* user_data);
void* lv_obj_get_user_data(lv_obj_t* obj);
bool lv_obj_is_valid(lv_obj_t* obj);
void lv_async_call(void (*cb)(void*), void* user_data);

// Added for the WaveX UI v2 Browse relayout (see constants block above).
// `inline` (not a plain declaration): this stub has no .c/.cpp body for
// these, unlike the functions above (defined once in ui_mocks.cpp) - an
// inline empty body here is both the declaration and the definition, so
// nothing else needs to change to link file_browser.cpp against it.
inline char* lv_label_get_text(const lv_obj_t* obj) {
    (void)obj;
    return const_cast<char*>("");
}
inline void lv_obj_set_style_border_side(lv_obj_t* obj,
                                         lv_border_side_t side,
                                         lv_style_selector_t selector) {
    (void)obj;
    (void)side;
    (void)selector;
}
inline void lv_obj_set_style_text_align(lv_obj_t* obj,
                                        lv_text_align_t align,
                                        lv_style_selector_t selector) {
    (void)obj;
    (void)align;
    (void)selector;
}
inline void lv_obj_set_width(lv_obj_t* obj, int32_t w) {
    (void)obj;
    (void)w;
}
inline void lv_obj_set_flex_flow(lv_obj_t* obj, lv_flex_flow_t flow) {
    (void)obj;
    (void)flow;
}
inline void lv_obj_set_flex_grow(lv_obj_t* obj, uint8_t grow) {
    (void)obj;
    (void)grow;
}
inline void lv_obj_set_flex_align(lv_obj_t* obj,
                                  lv_flex_align_t main_place,
                                  lv_flex_align_t cross_place,
                                  lv_flex_align_t track_cross_place) {
    (void)obj;
    (void)main_place;
    (void)cross_place;
    (void)track_cross_place;
}
inline void lv_obj_set_style_pad_row(lv_obj_t* obj, int32_t value, lv_style_selector_t selector) {
    (void)obj;
    (void)value;
    (void)selector;
}
inline void lv_obj_set_style_pad_column(lv_obj_t* obj,
                                        int32_t value,
                                        lv_style_selector_t selector) {
    (void)obj;
    (void)value;
    (void)selector;
}

// The mono role fonts used by the row's format/duration columns. Declared
// (not just extern-referenced) here because this stub build never links the
// real generated wavex_mono_*.c tables - only the widget-test suite (real
// vendored LVGL) does. A plain global would violate ODR across every TU that
// includes this header; `inline` (C++17) makes the linker fold the
// duplicates, same as lv_font_montserrat_18/22/26/36 do via a single
// ui_mocks.cpp definition, but self-contained here since these two are new.
inline const lv_font_t wavex_mono_14 = {};
inline const lv_font_t wavex_mono_18 = {};

#ifdef __cplusplus
}
#endif

#endif  // LVGL_H
