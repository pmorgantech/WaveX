// WaveX UI Softkey Bar Implementation
#include "ui/ui_softkey_bar.h"

#include <esp_log.h>

#include "../styles/ui_styles.h"
#include "../styles/ui_theme.h"
#include "esp_lvgl_port.h"
#include "ui/ui_navigator.h"

// LVGL locking macros
#define LV_LOCK() lvgl_port_lock(portMAX_DELAY)
#define LV_UNLOCK() lvgl_port_unlock()

static const char* TAG = "SOFTKEY_BAR";

namespace wavex_ui {
namespace {

// The base/pressed style pair for one look. Text properties live on the card
// and the label inherits them, so relooking a slot is two style swaps and
// no label writes.
struct LookStyles {
    const lv_style_t* base;
    const lv_style_t* pressed;  // may be null for a look that cannot be pressed
};

}  // namespace

void SoftkeyBar::create(lv_obj_t* parent) {
    // The navigator keeps the same screen across page changes. Preserve its
    // fixed bar so a transition only invalidates keys whose appearance changes.
    if (container_ && lv_obj_get_parent(container_) == parent) {
        return;
    }
    // A different parent needs a fresh tree and visual cache.
    if (container_) {
        lv_obj_del(container_);
        container_ = nullptr;
    }
    drawn_.fill(Look::None);
    const UIStyles& s = uiStyles();

    container_ = lv_obj_create(parent);
    lv_obj_remove_style_all(container_);
    lv_obj_add_style(container_, &s.chrome, 0);
    lv_obj_set_size(container_, lv_pct(100), UI_HOTKEY_HEIGHT);
    lv_obj_align(container_, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_remove_flag(container_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_top(container_, UI_SOFTKEY_PAD_TOP, 0);
    lv_obj_set_style_pad_bottom(container_, UI_SOFTKEY_PAD_BOTTOM, 0);
    lv_obj_set_style_pad_left(container_, UI_SOFTKEY_PAD_X, 0);
    lv_obj_set_style_pad_right(container_, UI_SOFTKEY_PAD_X, 0);
    lv_obj_set_style_pad_column(container_, UI_SOFTKEY_GAP, 0);

    // START, not SPACE_EVENLY: every card grows equally, so the six cells are
    // identical and fixed. SPACE_EVENLY distributes slack around the children,
    // which moves them whenever a label's content width changes.
    lv_obj_set_flex_flow(container_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(
        container_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    for (int i = 0; i < NUM_SOFTKEYS; ++i) {
        btns_[i] = lv_btn_create(container_);
        // Everything a card looks like comes from one shared style per look
        // (ui_styles.h), added in applyLook(). The default button theme
        // carries a drop shadow - six software-blurred shadows per frame on
        // a target where that is the expensive operation to avoid.
        lv_obj_remove_style_all(btns_[i]);
        lv_obj_set_size(btns_[i], LV_SIZE_CONTENT, UI_SOFTKEY_CARD_HEIGHT);
        lv_obj_set_flex_grow(btns_[i], 1);
        lv_obj_remove_flag(btns_[i], LV_OBJ_FLAG_SCROLLABLE);

        labels_[i] = lv_label_create(btns_[i]);
        lv_obj_center(labels_[i]);

        lv_obj_add_event_cb(btns_[i], event_cb, LV_EVENT_CLICKED, this);
    }
}

SoftkeyBar::Look SoftkeyBar::lookFor(const Softkey& key, bool shifted) {
    if (key.label.empty())
        return Look::Empty;
    if (!key.enabled)
        return Look::Disabled;
    // The shifted tint is a row-level signal - which row is showing - and
    // outranks a key's own role while it is up.
    if (shifted)
        return Look::Shifted;
    switch (key.role) {
        case SoftkeyRole::Primary:
            return Look::Primary;
        case SoftkeyRole::Destructive:
            return Look::Destructive;
        case SoftkeyRole::Normal:
        default:
            return Look::Normal;
    }
}

void SoftkeyBar::applyLook(int index, Look look) {
    const UIStyles& s = uiStyles();
    auto styles = [&s](Look l) -> LookStyles {
        switch (l) {
            case Look::Empty:
                return {&s.key_ghost, nullptr};
            case Look::Disabled:
                return {&s.key_disabled, nullptr};
            case Look::Primary:
                return {&s.key_primary, &s.key_primary_pressed};
            case Look::Destructive:
                return {&s.key_destructive, &s.key_pressed};
            case Look::Shifted:
                return {&s.key_shift, &s.key_shift_pressed};
            case Look::Normal:
            default:
                return {&s.key, &s.key_pressed};
        }
    };
    lv_obj_t* btn = btns_[index];
    if (drawn_[index] != Look::None) {
        const LookStyles old = styles(drawn_[index]);
        lv_obj_remove_style(btn, const_cast<lv_style_t*>(old.base), 0);
        if (old.pressed)
            lv_obj_remove_style(btn, const_cast<lv_style_t*>(old.pressed), LV_STATE_PRESSED);
    }
    const LookStyles next = styles(look);
    lv_obj_add_style(btn, const_cast<lv_style_t*>(next.base), 0);
    if (next.pressed)
        lv_obj_add_style(btn, const_cast<lv_style_t*>(next.pressed), LV_STATE_PRESSED);
    // Every slot stays visible and the same width. Hiding a disabled key
    // collapses the flex row and moves every other key, so muscle memory
    // for "Back is bottom-left" breaks the moment one becomes unavailable.
    // An empty slot is an outline and a disabled one a dimmed card: different
    // things that should not look the same.
    const bool live = next.pressed != nullptr;
    if (live)
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    else
        lv_obj_remove_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    drawn_[index] = look;
}

void SoftkeyBar::setSoftkeys(const std::array<Softkey, NUM_SOFTKEYS>& keys, bool shifted) {
    for (int i = 0; i < NUM_SOFTKEYS; ++i) {
        const bool label_changed = drawn_[i] == Look::None || keys_[i].label != keys[i].label;
        const Look look = lookFor(keys[i], shifted);
        // Always replace actions/metadata, even when the visible key is identical.
        keys_[i] = keys[i];
        if (label_changed)
            lv_label_set_text(labels_[i], keys_[i].label.c_str());
        if (look != drawn_[i])
            applyLook(i, look);
    }
}

bool SoftkeyBar::press(int index) {
    if (index < 0 || index >= NUM_SOFTKEYS || !keys_[index].enabled || keys_[index].label.empty()) {
        return false;
    }
    ESP_LOGI(TAG, "Softkey %d pressed: %s", index, keys_[index].label.c_str());
    // Take the callback BEFORE unsticking Shift: notifySoftkeyUsed() swaps
    // the row back to the unshifted one, and reading keys_[index] after that
    // fires the unshifted key in the same slot - "Track +" became "Unload"
    // (found by the HIL suite, 2026-09-05; the touch path had it all along).
    auto cb = keys_[index].onPress;
    // Before the callback, not after: the callback may push a page, and
    // clearing Shift on the page we just left is the intent.
    UINavigator::instance().notifySoftkeyUsed();
    if (cb) {
        if (!pending_.push(std::move(cb))) {
            return false;
        }
        if (!pending_scheduled_) {
            if (lv_async_call(runPending, this) != LV_RESULT_OK) {
                pending_.clear();
                return false;
            }
            pending_scheduled_ = true;
        }
    }
    return true;
}

void SoftkeyBar::cancelPending() {
    pending_.clear();
    if (pending_scheduled_) {
        lv_async_call_cancel(runPending, this);
        pending_scheduled_ = false;
    }
}

void SoftkeyBar::runPending(void* data) {
    auto& bar = *static_cast<SoftkeyBar*>(data);
    bar.pending_scheduled_ = false;
    // Bounded even if an action queues another action.
    for (size_t i = 0; i < PendingActions::kCapacity; ++i) {
        auto action = bar.pending_.pop();
        if (!action) {
            break;
        }
        action();
    }
}

bool SoftkeyBar::buttonCenter(int index, int32_t* x, int32_t* y) const {
    if (index < 0 || index >= NUM_SOFTKEYS || !btns_[index]) {
        return false;
    }
    lv_obj_update_layout(btns_[index]);
    lv_area_t a;
    lv_obj_get_coords(btns_[index], &a);
    *x = (a.x1 + a.x2) / 2;
    *y = (a.y1 + a.y2) / 2;
    return true;
}

void SoftkeyBar::event_cb(lv_event_t* e) {
    auto* bar = static_cast<SoftkeyBar*>(lv_event_get_user_data(e));
    lv_obj_t* target = static_cast<lv_obj_t*>(lv_event_get_target(e));

    for (int i = 0; i < NUM_SOFTKEYS; ++i) {
        if (target == bar->btns_[i]) {
            bar->press(i);
            break;
        }
    }
}

}  // namespace wavex_ui
