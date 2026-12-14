// WaveX shared controls: the design's control vocabulary as reusable widgets
#pragma once

#include <lvgl.h>

#include <cstdint>
#include <functional>

namespace wavex_ui {

/**
 * @file ui_controls.h
 * @brief Pick the control by how many values it has.
 *
 * Two values: a Toggle. Three to five: a Segmented control. Six to sixteen:
 * a Cycle (tap to advance, dots show the position). A channel or slot
 * number: a Stepper. Continuous: a ValueTile (ui_value_tile.h). No more
 * two-position sliders.
 *
 * Every control here is composed from standard LVGL widgets, draws with the
 * shared styles in ui_styles.h, and follows the bounded-repaint rules: a
 * setter compares the widget's current state before writing, so a page may
 * call it from every service tick with the confirmed value and nothing is
 * invalidated while nothing changed.
 *
 * Controls report what the user asked for; they do not decide. A press
 * calls the page's callback with the requested value and the page sends it
 * to the backend, then draws the confirmed readback with the setter. A
 * Segmented control therefore does not check its own segments on press,
 * and a Toggle that flipped under the finger is put back by the next
 * setter call if the edit was refused.
 *
 * All calls are LVGL calls: UI task only. Handles are plain pointers, so
 * copying one is fine; state that must persist lives on the widget.
 */

// ---------------------------------------------------------------------------
// Cards, captions and badges
// ---------------------------------------------------------------------------

/// A card: card style, card_focus on LV_STATE_CHECKED, not scrollable.
lv_obj_t* cardCreate(lv_obj_t* parent, int x, int y, int w, int h);

/// Focus is a state flip on the card, so only that card invalidates.
void cardSetFocus(lv_obj_t* card, bool focused);

/// A letter-spaced caps caption ("MIDI INPUT") at (x, y) in `parent`.
lv_obj_t* capsLabelCreate(lv_obj_t* parent, const char* text, int x, int y);

/// A small mono chip (E1, Z3, NOT WIRED) aligned to the parent's top-right
/// corner inside `inset`. chip_checked on LV_STATE_CHECKED marks the
/// encoder that owns the card.
lv_obj_t* badgeCreate(lv_obj_t* parent, const char* text, int inset_x, int inset_y);
void badgeSetActive(lv_obj_t* badge, bool active);

/// Compare-before-set for any label. Returns true when the text changed.
bool labelSet(lv_obj_t* label, const char* text);

/// Compare-before-set for a local LV_PART_MAIN colour. LVGL's own style
/// setters refresh the style, and so invalidate the object, even when the
/// value is unchanged.
void styleSetBgColor(lv_obj_t* obj, lv_color_t color);
void styleSetTextColor(lv_obj_t* obj, lv_color_t color);

// ---------------------------------------------------------------------------
// Segmented: three to five options in one well
// ---------------------------------------------------------------------------

constexpr uint8_t kSegmentMax = 6;

struct Segmented {
    lv_obj_t* well = nullptr;
    lv_obj_t* matrix = nullptr;  ///< lv_buttonmatrix; one_checked is NOT used, see file comment
};

/// A touch strip of numbered pages "1".."count" (up to kPageStripMax), built as a Segmented
/// so segmentedSetChecked() marks the page shown and segmentedSetOnSelect() receives the
/// tapped index. Pages that scroll across a long list by encoder keep this for touch.
constexpr uint8_t kPageStripMax = 8;
Segmented pageStripCreate(lv_obj_t* parent, int x, int y, int w, int h, uint8_t count);

/// `labels` are copied; up to kSegmentMax of them.
Segmented segmentedCreate(
    lv_obj_t* parent, int x, int y, int w, int h, const char* const* labels, uint8_t count);

/// Draw `index` as the checked segment (-1 for none). No-op when unchanged.
void segmentedSetChecked(Segmented& seg, int index);
int segmentedChecked(const Segmented& seg);

/// Called with the pressed segment's index. The segment is not checked by
/// the press; call segmentedSetChecked() with the confirmed value.
void segmentedSetOnSelect(Segmented& seg, std::function<void(int)> on_select);
void segmentedSetEnabled(Segmented& seg, bool enabled);
/// Enable or disable one segment (a mono source has no L / R). No-op when unchanged.
void segmentedSetItemEnabled(Segmented& seg, int index, bool enabled);

// ---------------------------------------------------------------------------
// Toggle: two values
// ---------------------------------------------------------------------------

struct Toggle {
    lv_obj_t* sw = nullptr;  ///< lv_switch, UI_TOGGLE_WIDTH x UI_TOGGLE_HEIGHT, no animation
};

Toggle toggleCreate(lv_obj_t* parent, int x, int y);
/// No-op when unchanged; never animates.
void toggleSet(Toggle& toggle, bool on);
bool toggleGet(const Toggle& toggle);
/// Called with the state the press asked for. The switch has already
/// flipped; toggleSet() with the confirmed value puts it right.
void toggleSetOnChange(Toggle& toggle, std::function<void(bool)> on_change);
void toggleSetEnabled(Toggle& toggle, bool enabled);

// ---------------------------------------------------------------------------
// Stepper: - value +
// ---------------------------------------------------------------------------

struct Stepper {
    lv_obj_t* box = nullptr;
    lv_obj_t* minus = nullptr;
    lv_obj_t* plus = nullptr;
    lv_obj_t* value = nullptr;  ///< mono label between the two buttons
};

/// `h` is normally UI_CONTROL_HEIGHT; the buttons are h wide.
Stepper stepperCreate(lv_obj_t* parent, int x, int y, int w, int h);
void stepperSetValue(Stepper& stepper, const char* text);
/// Value face; UI_FONT_MONO_VALUE by default, UI_FONT_MONO_LARGE for a hero
/// value like a MIDI channel. Set once at creation.
void stepperSetValueFont(Stepper& stepper, const lv_font_t* font);
/// Called with -1 or +1 per press; holding a button repeats.
void stepperSetOnStep(Stepper& stepper, std::function<void(int)> on_step);
void stepperSetEnabled(Stepper& stepper, bool enabled);

// ---------------------------------------------------------------------------
// Cycle: six to sixteen values, tap to advance
// ---------------------------------------------------------------------------

constexpr uint8_t kCycleMax = 16;

struct Cycle {
    lv_obj_t* box = nullptr;
    lv_obj_t* value = nullptr;
    lv_obj_t* dots[kCycleMax]{};
    uint8_t count = 0;
};

Cycle cycleCreate(lv_obj_t* parent, int x, int y, int w, int h, uint8_t count);
/// Draw `index` lit and `text` as the value. No-op when unchanged.
void cycleSet(Cycle& cycle, uint8_t index, const char* text);
void cycleSetOnAdvance(Cycle& cycle, std::function<void()> on_advance);
void cycleSetEnabled(Cycle& cycle, bool enabled);

// ---------------------------------------------------------------------------
// Hint: one line above the softkeys
// ---------------------------------------------------------------------------

/// A dimmed one-line hint along the bottom UI_HINT_HEIGHT of `parent`
/// (the page root, UI_CONTENT_HEIGHT tall). Long explanations go behind
/// SHIFT or a help key, not here.
lv_obj_t* hintCreate(lv_obj_t* parent);

}  // namespace wavex_ui
