// WaveX shared controls
#include "ui_controls.h"

#include "ui_styles.h"
#include "ui_theme.h"

#include <cstdio>
#include <cstring>

namespace wavex_ui {
namespace {

void setState(lv_obj_t* obj, lv_state_t state, bool on) {
    if (lv_obj_has_state(obj, state) == on)
        return;
    if (on)
        lv_obj_add_state(obj, state);
    else
        lv_obj_remove_state(obj, state);
}

void setClickable(lv_obj_t* obj, bool on) {
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE) == on)
        return;
    if (on)
        lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    else
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
}

// A callback owned by a widget: freed on LV_EVENT_DELETE, so a control's
// handle can be copied around without owning anything.
template <typename F>
struct Owned {
    F fn;
};

template <typename F>
void deleteOwned(lv_event_t* e) {
    delete static_cast<Owned<F>*>(lv_event_get_user_data(e));
}

// A flat button with no theme baggage: the caller adds styles.
lv_obj_t* plainButton(lv_obj_t* parent) {
    lv_obj_t* btn = lv_button_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    return btn;
}

}  // namespace

// ---------------------------------------------------------------------------

bool labelSet(lv_obj_t* label, const char* text) {
    if (!label || !text || std::strcmp(lv_label_get_text(label), text) == 0)
        return false;
    lv_label_set_text(label, text);
    return true;
}

namespace {
void setLocalColor(lv_obj_t* obj, lv_style_prop_t prop, lv_color_t color) {
    lv_style_value_t value{};
    if (!obj ||
        (lv_obj_get_local_style_prop(obj, prop, &value, LV_PART_MAIN) == LV_STYLE_RES_FOUND &&
         lv_color_eq(value.color, color)))
        return;
    value.color = color;
    lv_obj_set_local_style_prop(obj, prop, value, LV_PART_MAIN);
}
}  // namespace

void styleSetBgColor(lv_obj_t* obj, lv_color_t color) {
    setLocalColor(obj, LV_STYLE_BG_COLOR, color);
}

void styleSetTextColor(lv_obj_t* obj, lv_color_t color) {
    setLocalColor(obj, LV_STYLE_TEXT_COLOR, color);
}

lv_obj_t* cardCreate(lv_obj_t* parent, int x, int y, int w, int h) {
    const UIStyles& s = uiStyles();
    lv_obj_t* card = lv_obj_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_add_style(card, &s.card, 0);
    lv_obj_add_style(card, &s.card_focus, LV_STATE_CHECKED);
    lv_obj_set_pos(card, x, y);
    lv_obj_set_size(card, w, h);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    return card;
}

void cardSetFocus(lv_obj_t* card, bool focused) {
    if (card)
        setState(card, LV_STATE_CHECKED, focused);
}

lv_obj_t* capsLabelCreate(lv_obj_t* parent, const char* text, int x, int y) {
    lv_obj_t* label = lv_label_create(parent);
    lv_obj_add_style(label, &uiStyles().label_caps, 0);
    lv_label_set_text(label, text);
    lv_obj_set_pos(label, x, y);
    return label;
}

lv_obj_t* badgeCreate(lv_obj_t* parent, const char* text, int inset_x, int inset_y) {
    const UIStyles& s = uiStyles();
    lv_obj_t* badge = lv_label_create(parent);
    lv_obj_remove_style_all(badge);
    lv_obj_add_style(badge, &s.chip, 0);
    lv_obj_add_style(badge, &s.chip_checked, LV_STATE_CHECKED);
    lv_label_set_text(badge, text);
    lv_obj_align(badge, LV_ALIGN_TOP_RIGHT, -inset_x, inset_y);
    return badge;
}

void badgeSetActive(lv_obj_t* badge, bool active) {
    if (badge)
        setState(badge, LV_STATE_CHECKED, active);
}

// ---------------------------------------------------------------------------
// Segmented

namespace {

struct SegmentData {
    const char* map[kPageStripMax + 1]{};
    char text[kPageStripMax][20]{};
    uint8_t count = 0;
    int checked = -1;
    std::function<void(int)> on_select;
};

void segmentEvent(lv_event_t* e) {
    auto* d = static_cast<SegmentData*>(lv_event_get_user_data(e));
    auto* matrix = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (!d)
        return;
    if (lv_event_get_code(e) == LV_EVENT_DELETE) {
        delete d;
        return;
    }
    const uint32_t id = lv_buttonmatrix_get_selected_button(matrix);
    if (id != LV_BUTTONMATRIX_BUTTON_NONE && id < d->count && d->on_select)
        d->on_select(static_cast<int>(id));
}

SegmentData* segmentData(const Segmented& seg) {
    return seg.matrix ? static_cast<SegmentData*>(lv_obj_get_user_data(seg.matrix)) : nullptr;
}

}  // namespace

namespace {
Segmented segmentedBuild(lv_obj_t* parent,
                         int x,
                         int y,
                         int w,
                         int h,
                         const char* const* labels,
                         uint8_t count,
                         uint8_t limit) {
    const UIStyles& s = uiStyles();
    Segmented seg;
    if (count > limit)
        count = limit;

    seg.well = lv_obj_create(parent);
    lv_obj_remove_style_all(seg.well);
    lv_obj_add_style(seg.well, &s.well, 0);
    lv_obj_set_pos(seg.well, x, y);
    lv_obj_set_size(seg.well, w, h);
    lv_obj_remove_flag(seg.well, LV_OBJ_FLAG_SCROLLABLE);

    // The map lives with the matrix: lv_buttonmatrix keeps the pointer, and
    // the handle a page holds may be a copy.
    auto* d = new SegmentData;
    d->count = count;
    for (uint8_t i = 0; i < count; ++i) {
        std::strncpy(d->text[i], labels[i] ? labels[i] : "", sizeof(d->text[i]) - 1);
        d->map[i] = d->text[i];
    }
    d->map[count] = "";

    seg.matrix = lv_buttonmatrix_create(seg.well);
    lv_obj_remove_style_all(seg.matrix);
    lv_obj_set_style_pad_all(seg.matrix, 0, 0);
    lv_obj_set_style_pad_gap(seg.matrix, 4, 0);
    lv_obj_set_style_bg_opa(seg.matrix, LV_OPA_TRANSP, 0);
    lv_obj_add_style(seg.matrix, &s.seg, LV_PART_ITEMS);
    lv_obj_add_style(seg.matrix,
                     &s.seg_checked,
                     LV_PART_ITEMS | static_cast<lv_style_selector_t>(LV_STATE_CHECKED));
    lv_obj_add_style(seg.matrix,
                     &s.seg_pressed,
                     LV_PART_ITEMS | static_cast<lv_style_selector_t>(LV_STATE_PRESSED));
    lv_obj_add_style(seg.matrix,
                     &s.seg_disabled,
                     LV_PART_ITEMS | static_cast<lv_style_selector_t>(LV_STATE_DISABLED));
    lv_obj_set_size(seg.matrix, lv_pct(100), lv_pct(100));
    lv_buttonmatrix_set_map(seg.matrix, d->map);
    // Momentary, not checkable: the page checks the confirmed segment.
    lv_buttonmatrix_set_button_ctrl_all(seg.matrix, LV_BUTTONMATRIX_CTRL_NO_REPEAT);
    lv_obj_set_user_data(seg.matrix, d);
    lv_obj_add_event_cb(seg.matrix, segmentEvent, LV_EVENT_VALUE_CHANGED, d);
    lv_obj_add_event_cb(seg.matrix, segmentEvent, LV_EVENT_DELETE, d);
    return seg;
}
}  // namespace

Segmented segmentedCreate(
    lv_obj_t* parent, int x, int y, int w, int h, const char* const* labels, uint8_t count) {
    return segmentedBuild(parent, x, y, w, h, labels, count, kSegmentMax);
}

Segmented pageStripCreate(lv_obj_t* parent, int x, int y, int w, int h, uint8_t count) {
    char text[kPageStripMax][4];
    const char* labels[kPageStripMax];
    if (count > kPageStripMax)
        count = kPageStripMax;
    for (uint8_t i = 0; i < count; ++i) {
        std::snprintf(text[i], sizeof(text[i]), "%u", static_cast<unsigned>(i + 1));
        labels[i] = text[i];
    }
    return segmentedBuild(parent, x, y, w, h, labels, count, kPageStripMax);
}

void segmentedSetChecked(Segmented& seg, int index) {
    SegmentData* d = segmentData(seg);
    if (!d || index >= d->count || index == d->checked)
        return;
    if (d->checked >= 0)
        lv_buttonmatrix_clear_button_ctrl(
            seg.matrix, static_cast<uint32_t>(d->checked), LV_BUTTONMATRIX_CTRL_CHECKED);
    if (index >= 0)
        lv_buttonmatrix_set_button_ctrl(
            seg.matrix, static_cast<uint32_t>(index), LV_BUTTONMATRIX_CTRL_CHECKED);
    d->checked = index;
}

int segmentedChecked(const Segmented& seg) {
    SegmentData* d = segmentData(seg);
    return d ? d->checked : -1;
}

void segmentedSetOnSelect(Segmented& seg, std::function<void(int)> on_select) {
    if (SegmentData* d = segmentData(seg))
        d->on_select = std::move(on_select);
}

void segmentedSetEnabled(Segmented& seg, bool enabled) {
    if (seg.matrix)
        setState(seg.matrix, LV_STATE_DISABLED, !enabled);
}

void segmentedSetItemEnabled(Segmented& seg, int index, bool enabled) {
    SegmentData* d = segmentData(seg);
    if (!d || index < 0 || index >= d->count)
        return;
    const auto id = static_cast<uint32_t>(index);
    const bool disabled =
        lv_buttonmatrix_has_button_ctrl(seg.matrix, id, LV_BUTTONMATRIX_CTRL_DISABLED);
    if (disabled == !enabled)
        return;
    if (enabled)
        lv_buttonmatrix_clear_button_ctrl(seg.matrix, id, LV_BUTTONMATRIX_CTRL_DISABLED);
    else
        lv_buttonmatrix_set_button_ctrl(seg.matrix, id, LV_BUTTONMATRIX_CTRL_DISABLED);
}

// ---------------------------------------------------------------------------
// Toggle

namespace {

using ToggleFn = Owned<std::function<void(bool)>>;

void toggleEvent(lv_event_t* e) {
    auto* d = static_cast<ToggleFn*>(lv_event_get_user_data(e));
    auto* sw = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (d && d->fn)
        d->fn(lv_obj_has_state(sw, LV_STATE_CHECKED));
}

}  // namespace

Toggle toggleCreate(lv_obj_t* parent, int x, int y) {
    Toggle t;
    t.sw = lv_switch_create(parent);
    lv_obj_remove_style_all(t.sw);
    lv_obj_set_pos(t.sw, x, y);
    lv_obj_set_size(t.sw, UI_TOGGLE_WIDTH, UI_TOGGLE_HEIGHT);
    // Track, then the knob: pill shapes in the line colour, accent when on.
    lv_obj_set_style_bg_color(t.sw, UI_COLOR_LINE, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(t.sw, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(t.sw, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(
        t.sw,
        UI_COLOR_ACCENT,
        LV_PART_INDICATOR | static_cast<lv_style_selector_t>(LV_STATE_CHECKED));
    lv_obj_set_style_bg_opa(
        t.sw, LV_OPA_COVER, LV_PART_INDICATOR | static_cast<lv_style_selector_t>(LV_STATE_CHECKED));
    lv_obj_set_style_radius(t.sw, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(t.sw, UI_COLOR_DIM, LV_PART_KNOB);
    lv_obj_set_style_bg_color(t.sw,
                              UI_COLOR_ACCENT_FG,
                              LV_PART_KNOB | static_cast<lv_style_selector_t>(LV_STATE_CHECKED));
    lv_obj_set_style_bg_opa(t.sw, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(t.sw, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(t.sw, -6, LV_PART_KNOB);
    lv_obj_set_style_bg_color(
        t.sw, UI_COLOR_DIMMER, LV_PART_KNOB | static_cast<lv_style_selector_t>(LV_STATE_DISABLED));
    // No animation: the knob jumps, like every other value on this panel,
    // and a service tick that reverts a refused edit cannot leave it mid-way.
    lv_obj_set_style_anim_duration(t.sw, 0, 0);
    auto* d = new ToggleFn{};
    lv_obj_add_event_cb(t.sw, toggleEvent, LV_EVENT_VALUE_CHANGED, d);
    lv_obj_add_event_cb(t.sw, deleteOwned<std::function<void(bool)>>, LV_EVENT_DELETE, d);
    lv_obj_set_user_data(t.sw, d);
    return t;
}

void toggleSet(Toggle& toggle, bool on) {
    if (toggle.sw)
        setState(toggle.sw, LV_STATE_CHECKED, on);
}

bool toggleGet(const Toggle& toggle) {
    return toggle.sw && lv_obj_has_state(toggle.sw, LV_STATE_CHECKED);
}

void toggleSetOnChange(Toggle& toggle, std::function<void(bool)> on_change) {
    if (toggle.sw)
        static_cast<ToggleFn*>(lv_obj_get_user_data(toggle.sw))->fn = std::move(on_change);
}

void toggleSetEnabled(Toggle& toggle, bool enabled) {
    if (toggle.sw)
        setState(toggle.sw, LV_STATE_DISABLED, !enabled);
}

// ---------------------------------------------------------------------------
// Stepper

namespace {

struct StepData {
    std::function<void(int)> on_step;
};

void stepEvent(lv_event_t* e) {
    auto* d = static_cast<StepData*>(lv_event_get_user_data(e));
    auto* btn = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_DELETE) {
        // Owned by the box; the buttons only borrow it.
        return;
    }
    if (!d || !d->on_step)
        return;
    if (code == LV_EVENT_SHORT_CLICKED || code == LV_EVENT_LONG_PRESSED_REPEAT) {
        const auto dir = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(btn)));
        d->on_step(dir);
    }
}

void stepDelete(lv_event_t* e) {
    delete static_cast<StepData*>(lv_event_get_user_data(e));
}

lv_obj_t* stepButton(lv_obj_t* box, const char* glyph, int dir, StepData* d) {
    lv_obj_t* btn = plainButton(box);
    lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(btn, UI_COLOR_LINE, LV_STATE_PRESSED);
    lv_obj_set_style_radius(btn, UI_RADIUS_CONTROL, 0);
    lv_obj_set_style_text_color(btn, UI_COLOR_DIM, 0);
    lv_obj_set_style_text_color(btn, UI_COLOR_DIMMER, LV_STATE_DISABLED);
    lv_obj_set_style_text_font(btn, UI_FONT_DISPLAY, 0);
    lv_obj_set_user_data(btn, reinterpret_cast<void*>(static_cast<intptr_t>(dir)));
    lv_obj_add_event_cb(btn, stepEvent, LV_EVENT_SHORT_CLICKED, d);
    lv_obj_add_event_cb(btn, stepEvent, LV_EVENT_LONG_PRESSED_REPEAT, d);
    lv_obj_t* label = lv_label_create(btn);
    lv_label_set_text(label, glyph);
    lv_obj_center(label);
    return btn;
}

}  // namespace

Stepper stepperCreate(lv_obj_t* parent, int x, int y, int w, int h) {
    Stepper st;
    st.box = lv_obj_create(parent);
    lv_obj_remove_style_all(st.box);
    lv_obj_set_pos(st.box, x, y);
    lv_obj_set_size(st.box, w, h);
    lv_obj_set_style_bg_color(st.box, UI_COLOR_CARD_ALT, 0);
    lv_obj_set_style_bg_opa(st.box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(st.box, UI_RADIUS_CONTROL, 0);
    lv_obj_remove_flag(st.box, LV_OBJ_FLAG_SCROLLABLE);

    auto* d = new StepData;
    lv_obj_set_user_data(st.box, d);
    lv_obj_add_event_cb(st.box, stepDelete, LV_EVENT_DELETE, d);

    // ASCII, not U+2212: the compiled Montserrat tables cover printable
    // ASCII only, and a minus sign outside it draws as a box.
    st.minus = stepButton(st.box, "-", -1, d);
    lv_obj_set_size(st.minus, h, h);
    lv_obj_align(st.minus, LV_ALIGN_LEFT_MID, 0, 0);
    st.plus = stepButton(st.box, "+", +1, d);
    lv_obj_set_size(st.plus, h, h);
    lv_obj_align(st.plus, LV_ALIGN_RIGHT_MID, 0, 0);

    st.value = lv_label_create(st.box);
    lv_obj_set_style_text_font(st.value, UI_FONT_MONO_VALUE, 0);
    lv_obj_set_style_text_color(st.value, UI_COLOR_FG, 0);
    lv_obj_set_style_text_align(st.value, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(st.value, w - 2 * h);
    lv_label_set_long_mode(st.value, LV_LABEL_LONG_CLIP);
    lv_label_set_text(st.value, "");
    lv_obj_align(st.value, LV_ALIGN_CENTER, 0, 0);
    return st;
}

void stepperSetValue(Stepper& stepper, const char* text) {
    labelSet(stepper.value, text);
}

void stepperSetValueFont(Stepper& stepper, const lv_font_t* font) {
    if (stepper.value && font && lv_obj_get_style_text_font(stepper.value, LV_PART_MAIN) != font)
        lv_obj_set_style_text_font(stepper.value, font, 0);
}

void stepperSetOnStep(Stepper& stepper, std::function<void(int)> on_step) {
    if (stepper.box)
        static_cast<StepData*>(lv_obj_get_user_data(stepper.box))->on_step = std::move(on_step);
}

void stepperSetEnabled(Stepper& stepper, bool enabled) {
    for (auto* btn: {stepper.minus, stepper.plus}) {
        if (!btn)
            continue;
        setState(btn, LV_STATE_DISABLED, !enabled);
        setClickable(btn, enabled);
    }
    if (stepper.value) {
        const auto colour = enabled ? UI_COLOR_FG : UI_COLOR_DIMMER;
        if (!lv_color_eq(lv_obj_get_style_text_color(stepper.value, LV_PART_MAIN), colour))
            lv_obj_set_style_text_color(stepper.value, colour, 0);
    }
}

// ---------------------------------------------------------------------------
// Cycle

namespace {

using CycleFn = Owned<std::function<void()>>;

void cycleEvent(lv_event_t* e) {
    auto* d = static_cast<CycleFn*>(lv_event_get_user_data(e));
    if (d && d->fn)
        d->fn();
}

constexpr int kDotW = 14;
constexpr int kDotH = 4;
constexpr int kDotGap = 4;

}  // namespace

Cycle cycleCreate(lv_obj_t* parent, int x, int y, int w, int h, uint8_t count) {
    Cycle c;
    if (count > kCycleMax)
        count = kCycleMax;
    c.count = count;
    c.box = plainButton(parent);
    lv_obj_set_pos(c.box, x, y);
    lv_obj_set_size(c.box, w, h);
    lv_obj_set_style_bg_color(c.box, UI_COLOR_CARD_ALT, 0);
    lv_obj_set_style_bg_opa(c.box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c.box, UI_COLOR_LINE, LV_STATE_PRESSED);
    lv_obj_set_style_radius(c.box, UI_RADIUS_CONTROL, 0);
    lv_obj_set_style_pad_hor(c.box, 16, 0);
    auto* d = new CycleFn{};
    lv_obj_set_user_data(c.box, d);
    lv_obj_add_event_cb(c.box, cycleEvent, LV_EVENT_SHORT_CLICKED, d);
    lv_obj_add_event_cb(c.box, deleteOwned<std::function<void()>>, LV_EVENT_DELETE, d);

    c.value = lv_label_create(c.box);
    lv_obj_set_style_text_font(c.value, UI_FONT_MONO_SMALL, 0);
    lv_obj_set_style_text_color(c.value, UI_COLOR_FG, 0);
    lv_label_set_text(c.value, "");
    lv_obj_align(c.value, LV_ALIGN_TOP_LEFT, 0, 8);

    // The position dots: one lit. Small enough that relighting two of them
    // costs less than a label write.
    for (uint8_t i = 0; i < count; ++i) {
        c.dots[i] = lv_obj_create(c.box);
        lv_obj_remove_style_all(c.dots[i]);
        lv_obj_set_size(c.dots[i], kDotW, kDotH);
        lv_obj_set_style_radius(c.dots[i], kDotH / 2, 0);
        lv_obj_set_style_bg_opa(c.dots[i], LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(c.dots[i], UI_COLOR_LINE, 0);
        lv_obj_set_style_bg_color(c.dots[i], UI_COLOR_ACCENT, LV_STATE_CHECKED);
        lv_obj_align(c.dots[i], LV_ALIGN_BOTTOM_LEFT, i * (kDotW + kDotGap), -8);
        lv_obj_remove_flag(c.dots[i], LV_OBJ_FLAG_CLICKABLE);
    }
    return c;
}

void cycleSet(Cycle& cycle, uint8_t index, const char* text) {
    labelSet(cycle.value, text);
    for (uint8_t i = 0; i < cycle.count; ++i)
        if (cycle.dots[i])
            setState(cycle.dots[i], LV_STATE_CHECKED, i == index);
}

void cycleSetOnAdvance(Cycle& cycle, std::function<void()> on_advance) {
    if (cycle.box)
        static_cast<CycleFn*>(lv_obj_get_user_data(cycle.box))->fn = std::move(on_advance);
}

void cycleSetEnabled(Cycle& cycle, bool enabled) {
    if (!cycle.box)
        return;
    setState(cycle.box, LV_STATE_DISABLED, !enabled);
    setClickable(cycle.box, enabled);
    const auto colour = enabled ? UI_COLOR_FG : UI_COLOR_DIMMER;
    if (!lv_color_eq(lv_obj_get_style_text_color(cycle.value, LV_PART_MAIN), colour))
        lv_obj_set_style_text_color(cycle.value, colour, 0);
}

// ---------------------------------------------------------------------------
// Hint

lv_obj_t* hintCreate(lv_obj_t* parent) {
    lv_obj_t* hint = lv_label_create(parent);
    lv_obj_set_style_text_font(hint, UI_FONT_SMALL, 0);
    lv_obj_set_style_text_color(hint, UI_COLOR_DIMMER, 0);
    lv_obj_set_width(hint, UI_CONTENT_WIDTH - 2 * (UI_PAGE_PAD + 8));
    lv_label_set_long_mode(hint, LV_LABEL_LONG_DOT);
    lv_label_set_text(hint, "");
    lv_obj_align(hint,
                 LV_ALIGN_BOTTOM_LEFT,
                 UI_PAGE_PAD + 8,
                 -(UI_HINT_HEIGHT - lv_font_get_line_height(UI_FONT_SMALL)) / 2);
    return hint;
}

}  // namespace wavex_ui
