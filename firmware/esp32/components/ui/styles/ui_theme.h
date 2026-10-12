/**
 * @file ui_theme.h
 * @brief The single source of truth for UI colour, type and chrome geometry.
 *
 * Every colour, font and fixed dimension the UI draws with is named here.
 * Page code must not contain literal colours, font pointers or pixel
 * constants - a palette, type-ladder or chrome change has to land in one file,
 * and that is only true if nothing bypasses this header.
 *
 * ## Themes
 *
 * The palette is chosen at compile time from `themes/ui_theme_<name>.h`. Set
 * it with `-DWAVEX_UI_THEME=<neutral|midnight|stagelight|amber|teal|contrast>`
 * at configure time; `components/ui/CMakeLists.txt` validates the name and
 * turns it into the `WAVEX_UI_THEME_*` define read below. Themes only re-map
 * the raw `WX_RGB_*` values; no layout, font or geometry differs between them,
 * so a page that draws correctly in one draws correctly in all of them.
 * `neutral` is the design's Graphite palette; `midnight` and `stagelight` are
 * its two alternates.
 *
 * ## Two spellings of the same palette
 *
 * `UI_COLOR_*` are `lv_color_t` for the `lv_obj_set_style_*_color()` call
 * style; `wavex_ui::palette::kCol*` in `ui/ui_palette.h` are raw `uint32_t`
 * for the `lv_color_hex()` call style. Both now derive from the `WX_RGB_*`
 * values below, so the two surfaces can no longer drift apart - which they
 * previously could, and did.
 */

#ifndef WAVEX_UI_THEME_H
#define WAVEX_UI_THEME_H

#include "lvgl.h"
#include "wavex_fonts.h"

/* Avoid broad extern "C" to prevent C linkage on C++ includes */

// ---------------------------------------------------------------------------
// Theme selection
// ---------------------------------------------------------------------------
#if defined(WAVEX_UI_THEME_AMBER)
#include "themes/ui_theme_amber.h"
#elif defined(WAVEX_UI_THEME_TEAL)
#include "themes/ui_theme_teal.h"
#elif defined(WAVEX_UI_THEME_CONTRAST)
#include "themes/ui_theme_contrast.h"
#elif defined(WAVEX_UI_THEME_MIDNIGHT)
#include "themes/ui_theme_midnight.h"
#elif defined(WAVEX_UI_THEME_STAGELIGHT)
#include "themes/ui_theme_stagelight.h"
#else
#include "themes/ui_theme_neutral.h"
#endif

// ---------------------------------------------------------------------------
// Colour roles
//
// Prefer a role over a raw WX_RGB_* value: the role is what the design means,
// and is what stays correct when a theme redefines the underlying colour.
// ---------------------------------------------------------------------------
#define UI_COLOR_BG lv_color_hex(WX_RGB_BG)             // page background
#define UI_COLOR_CHROME lv_color_hex(WX_RGB_CHROME)     // header and softkey bar fill
#define UI_COLOR_CARD lv_color_hex(WX_RGB_CARD)         // card fill
#define UI_COLOR_CARD_ALT lv_color_hex(WX_RGB_CARD2)    // inset well, gauge track
#define UI_COLOR_LINE lv_color_hex(WX_RGB_LINE)         // 1px card border, rules
#define UI_COLOR_FG lv_color_hex(WX_RGB_FG)             // primary text
#define UI_COLOR_DIM lv_color_hex(WX_RGB_DIM)           // secondary text
#define UI_COLOR_DIMMER lv_color_hex(WX_RGB_DIMMER)     // tertiary / inactive text
#define UI_COLOR_ACCENT lv_color_hex(WX_RGB_ACC)        // focus, selection, active tab
#define UI_COLOR_ACCENT_FG lv_color_hex(WX_RGB_ACC_FG)  // text drawn on the accent
#define UI_COLOR_ACCENT_PRESSED lv_color_hex(WX_RGB_ACC_PRESSED)
#define UI_COLOR_OK lv_color_hex(WX_RGB_OK)        // bound / healthy / meter
#define UI_COLOR_WARN lv_color_hex(WX_RGB_WARN)    // attention, peak
#define UI_COLOR_SHIFT lv_color_hex(WX_RGB_SHIFT)  // shifted-softkey row
#define UI_COLOR_ERR lv_color_hex(WX_RGB_ERR)      // failure, not merely attention
// Value polarity. A control sitting above its nominal point reads warm and one
// below it reads cool, so "boosted" and "cut" are distinguishable at a glance
// without reading the sign. Part of the palette rather than fixed at the call
// site, so a theme can retune them along with everything else.
#define UI_COLOR_POSITIVE lv_color_hex(WX_RGB_POS)
#define UI_COLOR_NEGATIVE lv_color_hex(WX_RGB_NEG)
// The edge of something you can press. Brighter than UI_COLOR_LINE, which is
// for dividing read-only surfaces - a control needs an outline that survives
// being a few RGB565 steps from the page behind it.
#define UI_COLOR_EDGE UI_COLOR_DIMMER

// Legacy spellings, retained so pages not yet restyled keep building. They are
// aliases, not a second palette - do not add to this list, and prefer the role
// names above in new code.
#define UI_COLOR_BACKGROUND UI_COLOR_BG
#define UI_COLOR_HEADER UI_COLOR_CHROME
#define UI_COLOR_CONTENT UI_COLOR_BG
#define UI_COLOR_HOTKEY UI_COLOR_CHROME
#define UI_COLOR_BORDER UI_COLOR_LINE
#define UI_COLOR_TEXT UI_COLOR_FG
#define UI_COLOR_BUTTON UI_COLOR_ACCENT
#define UI_COLOR_BUTTON_PRESSED UI_COLOR_ACCENT_PRESSED
#define UI_COLOR_BUTTON_SHIFTED UI_COLOR_SHIFT
#define UI_COLOR_BUTTON_DISABLED UI_COLOR_CARD_ALT
#define UI_COLOR_TEXT_DISABLED UI_COLOR_DIMMER
#define UI_COLOR_BUTTON_BORDER UI_COLOR_ACCENT_PRESSED
#define UI_COLOR_SELECTED UI_COLOR_OK
#define UI_COLOR_METER UI_COLOR_OK
#define UI_COLOR_PEAK UI_COLOR_WARN

// Recording and global modulation page geometry.
#define UI_PERFORMANCE_TILE_HEIGHT 190
#define UI_RECORD_METERS_Y 230
#define UI_RECORD_METER_GAP 28
#define UI_RECORD_METER_HEIGHT 14
#define UI_RECORD_NAME_Y 300
#define UI_RECORD_NAME_HEIGHT 64
#define UI_RECORD_STATUS_Y 390
#define UI_RECORD_KEYBOARD_HEIGHT 240
#define UI_GLOBAL_LFO_STATUS_Y 240

// ---------------------------------------------------------------------------
// Type ladder
//
// Five Montserrat steps for prose and four JetBrains Mono steps for values.
// These are the only sizes compiled in (`CONFIG_LV_FONT_MONTSERRAT_*` in
// sdkconfig.defaults, plus fonts/wavex_mono_*.c) - naming any other size is a
// link error, which is deliberate. Adding a step means adding a font table, so
// snap to the nearest existing step instead unless the design genuinely needs
// a new one.
//
// Use the mono steps for anything read as a number: they are tabular, so a
// value updating at 30 FPS does not shift the widgets beside it.
// ---------------------------------------------------------------------------
#define UI_FONT_MICRO &lv_font_montserrat_14    // chips, badges, axis ticks
#define UI_FONT_SMALL &lv_font_montserrat_18    // hints, secondary lines
#define UI_FONT_BODY &lv_font_montserrat_22     // body text, tab labels
#define UI_FONT_TITLE &lv_font_montserrat_26    // section and card titles
#define UI_FONT_HEADING &lv_font_montserrat_30  // page title, row titles, card titles
#define UI_FONT_DISPLAY &lv_font_montserrat_36  // a label on a large touch target

#define UI_FONT_MONO_MICRO &wavex_mono_14  // CPU %, tiny counters
#define UI_FONT_MONO_SMALL &wavex_mono_18  // inline values, context strings
#define UI_FONT_MONO_VALUE &wavex_mono_26  // tile values
#define UI_FONT_MONO_LARGE &wavex_mono_38  // large readouts in a dense layout
#define UI_FONT_MONO_HERO &wavex_mono_48   // the one value a card is about

// Roles that name a place rather than a size, so the design's "25px softkey
// labels" or "16px caps field names" snap to one ladder step in one line.
#define UI_FONT_SOFTKEY UI_FONT_TITLE    // softkey card labels
#define UI_FONT_LABEL UI_FONT_SMALL      // letter-spaced caps field names on cards
#define UI_FONT_TAB UI_FONT_BODY         // header tab chips, up to five tabs
#define UI_FONT_TAB_DENSE UI_FONT_SMALL  // header tab chips, six or more tabs

// ---------------------------------------------------------------------------
// Chrome geometry
//
// The panel is 800x1280 rotated 90 degrees by the PPA, so the UI draws to
// 1280x800. Header, shift rule and softkey bar are fixed on every page; what
// is left is the content area, and a page may not draw outside it.
// ---------------------------------------------------------------------------
#define UI_SCREEN_WIDTH 1280
#define UI_SCREEN_HEIGHT 800

#define UI_HEADER_HEIGHT 64     // title, context, tabs, meter, CPU, BACK and SHIFT chips
#define UI_SHIFT_RULE_HEIGHT 3  // under the header; shift-coloured when latched
#define UI_HOTKEY_HEIGHT 96     // softkey bar, including its padding

#define UI_CONTENT_TOP (UI_HEADER_HEIGHT + UI_SHIFT_RULE_HEIGHT)                  // 67
#define UI_CONTENT_HEIGHT (UI_SCREEN_HEIGHT - UI_CONTENT_TOP - UI_HOTKEY_HEIGHT)  // 637
#define UI_CONTENT_WIDTH UI_SCREEN_WIDTH

// Softkey bar internals. Six equal cards, never fewer - an unavailable action
// leaves its cell empty so the row cannot reflow and a key never moves under
// the user's finger.
#define UI_SOFTKEY_COUNT 6
#define UI_SOFTKEY_GAP 10
#define UI_SOFTKEY_PAD_X UI_PAGE_PAD
#define UI_SOFTKEY_PAD_TOP 8
#define UI_SOFTKEY_PAD_BOTTOM 12
#define UI_SOFTKEY_CARD_HEIGHT \
    (UI_HOTKEY_HEIGHT - UI_SOFTKEY_PAD_TOP - UI_SOFTKEY_PAD_BOTTOM)  // 76

// Shared spacing and shape.
#define UI_MARGIN_X 20  // legacy content inset; redesigned pages use UI_PAGE_PAD
#define UI_PAGE_PAD 12  // content inset and chrome padding (design frame)
#define UI_GUTTER 8     // between sibling cards
#define UI_GUTTER_WIDE 12
#define UI_RADIUS_PANEL 16  // large content cards
#define UI_RADIUS_CARD 12   // tiles, rows, softkey cards
#define UI_RADIUS_BUTTON 12
#define UI_RADIUS_CONTROL 12  // segmented well, stepper, toggle track
#define UI_RADIUS_SEGMENT 9   // a segment inside its well
#define UI_RADIUS_PILL LV_RADIUS_CIRCLE
#define UI_RADIUS_CHIP 8
#define UI_RADIUS_BADGE 5
#define UI_BORDER_WIDTH 1  // cards carry a hairline, not a 2px slab
#define UI_BORDER_WIDTH_FOCUS 2
#define UI_BORDER_RADIUS UI_RADIUS_CARD  // legacy alias
#define UI_PADDING_SMALL 5
#define UI_PADDING_MEDIUM 10
#define UI_PADDING_LARGE 15

// Controls. Pick the control by how many values it has: two is a toggle,
// three to five a segmented control, six to sixteen a cycle, a number a
// stepper, continuous a value card. All share one height so a row of mixed
// controls lines up, and every touch target clears UI_TOUCH_TARGET_MIN with
// its card padding.
#define UI_CONTROL_HEIGHT 56
#define UI_CONTROL_HEIGHT_LARGE 72  // a control that is the whole card (Polyphony's picks)
#define UI_TOGGLE_WIDTH 96
#define UI_TOGGLE_HEIGHT UI_CONTROL_HEIGHT
#define UI_TOUCH_TARGET_MIN 64
#define UI_BADGE_HEIGHT 22  // E1-E4 encoder badge on a card corner
#define UI_HINT_HEIGHT 28   // one-line hint above the softkeys

// Tab bar, for the pages that group stages behind one (ui_tab_group.h).
#define UI_TAB_BAR_HEIGHT 56
#define UI_TAB_BAR_PAD_TOP 8

// Header internals. Title and context read left; the meter, engine-CPU
// readout and SHIFT chip are anchored right, in that order. Both the status
// strip and the navigator lay out against these, so the two cannot disagree
// about where the chip starts.
#define UI_HEADER_GAP 18
#define UI_HEADER_RAIL_W 6  // accent rail left of the title
#define UI_HEADER_RAIL_H 28
#define UI_HEADER_TITLE_X (UI_PAGE_PAD + UI_HEADER_RAIL_W + 16)
#define UI_HEADER_TAB_H 44            // header tab chip
#define UI_HEADER_TAB_PAD_X 16        // chip side padding, up to five tabs
#define UI_HEADER_TAB_PAD_X_DENSE 10  // six or more tabs
#define UI_HEADER_TAB_DENSE_COUNT 6
#define UI_HEADER_TAB_MAX 9  // Voice mode's row is the longest
#define UI_HEADER_PILL_H 40  // status pill (PLAYING, LINK OK, APPLIED)
#define UI_HEADER_PILL_PAD_X 14
#define UI_HEADER_CRUMB_MIN_W 80  // below this the context line hides rather than ellipsises
#define UI_SHIFT_CHIP_W 100
#define UI_SHIFT_CHIP_H 40
#define UI_SHIFT_CHIP_Y ((UI_HEADER_HEIGHT - UI_SHIFT_CHIP_H) / 2)
#define UI_SHIFT_CHIP_X (UI_SCREEN_WIDTH - UI_MARGIN_X - UI_SHIFT_CHIP_W)
// Back and Home icons: small touch targets left of the SHIFT chip, Home outboard of Back
// (Voice/Preset roadmap decisions 18 and 21). The physical BACK key does what Back does;
// Home is touch only. Narrow chips and a tight gap keep the pair from costing the tab strip
// more than it can scroll without.
#define UI_HEADER_ICON_GAP 8
#define UI_BACK_CHIP_W 52
#define UI_BACK_CHIP_H UI_SHIFT_CHIP_H
#define UI_BACK_CHIP_Y UI_SHIFT_CHIP_Y
#define UI_BACK_CHIP_X (UI_SHIFT_CHIP_X - UI_HEADER_ICON_GAP - UI_BACK_CHIP_W)
#define UI_HOME_CHIP_W UI_BACK_CHIP_W
#define UI_HOME_CHIP_H UI_BACK_CHIP_H
#define UI_HOME_CHIP_Y UI_BACK_CHIP_Y
#define UI_HOME_CHIP_X (UI_BACK_CHIP_X - UI_HEADER_ICON_GAP - UI_HOME_CHIP_W)
// Room kept for the Track and Voice cursor chips when the tab strip scrolls.
#define UI_HEADER_CHIPS_MIN_W 140
#define UI_HEADER_METER_COUNT 8
#define UI_HEADER_METER_W 9
#define UI_HEADER_METER_GAP 3
#define UI_HEADER_CPU_W 90
#define UI_HEADER_METERS_W \
    (UI_HEADER_METER_COUNT * UI_HEADER_METER_W + (UI_HEADER_METER_COUNT - 1) * UI_HEADER_METER_GAP)
#define UI_HEADER_STATUS_X \
    (UI_HOME_CHIP_X - 2 * UI_HEADER_GAP - UI_HEADER_CPU_W - UI_HEADER_METERS_W)

void ui_theme_apply_button_style(lv_obj_t* button, bool is_pressed_style);
void ui_theme_apply_container_style(lv_obj_t* container, bool has_border);
void ui_theme_apply_label_style(lv_obj_t* label, bool is_title);

#endif  // WAVEX_UI_THEME_H

// Sequencer: four Track rows by sixteen steps, with touch parameter tiles.
#define UI_SEQ_TOOLBAR_HEIGHT 100
#define UI_SEQ_GRID_TOP 126
#define UI_SEQ_ROW_HEIGHT 76
#define UI_SEQ_TRACK_WIDTH 192
#define UI_SEQ_DETAIL_TOP 440
#define UI_SEQ_DETAIL_HEIGHT 100

// Mixer: eight Track strips plus master, with >=48 px touch targets.
#define UI_MIX_STRIPS 9
#define UI_MIX_BUTTON_HEIGHT 48
#define UI_MIX_FADER_WIDTH 48
#define UI_MIX_FADER_TOP 128
#define UI_MIX_FADER_HEIGHT 152
#define UI_MIX_LEVEL_TOP 312
#define UI_MIX_PAN_TOP 352
#define UI_MIX_MUTE_TOP 408
#define UI_MIX_SOLO_TOP 464

// Project files: filename, feedback and keyboard within the shared content frame.
#define UI_PROJECT_FILE_INPUT_Y 55
#define UI_PROJECT_FILE_INPUT_H 65
#define UI_PROJECT_FILE_HINT_Y 132
#define UI_PROJECT_FILE_KEYBOARD_H 340

#define UI_SLOT_HEADING_X 190
#define UI_SLOT_BUTTON_W 150
#define UI_SLOT_BUTTON_H 48

// Song arrangement: six rows with a separate selection/edit column.
#define UI_SONG_ROW_X 24
#define UI_SONG_ROW_Y 140
#define UI_SONG_ROW_W 760
#define UI_SONG_ROW_H 48
#define UI_SONG_ROW_GAP 8
#define UI_SONG_FIELD_X 810
#define UI_SONG_FIELD_W 440
#define UI_SONG_FIELD_H 70
#define UI_SONG_FIELD_GAP 14
#define UI_SONG_HINT_Y 490

// Shared waveform playback overlay.
#define UI_WAVEFORM_PLAYHEAD_WIDTH 2
#define UI_COLOR_WAVEFORM_PLAYHEAD UI_COLOR_TEXT
