// WaveX UI Menu Page Implementation
#include "ui/ui_menu_page.h"

#include <esp_log.h>

#include "../components/ui_controls.h"
#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "esp_lvgl_port.h"
#include "ui/current_track.h"

#include <cstdio>

// LVGL locking macros
#define LV_LOCK() lvgl_port_lock(portMAX_DELAY)
#define LV_UNLOCK() lvgl_port_unlock()

static const char* TAG = "UI_MENU_PAGE";

namespace wavex_ui {
namespace {

// 4x2 grid filling the 1280x637 content area: UI_PAGE_PAD insets,
// UI_GUTTER_WIDE gaps between cards. Columns divide evenly (305 px each);
// rows leave a few px of unused slack at the very bottom rather than an
// asymmetric off-by-one row height.
constexpr int kCols = 4;
constexpr int kRows = 2;
constexpr int kCardW = (UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - (kCols - 1) * UI_GUTTER_WIDE) / kCols;
constexpr int kCardH = (UI_CONTENT_HEIGHT - 2 * UI_PAGE_PAD - (kRows - 1) * UI_GUTTER_WIDE) / kRows;

int colX(int col) {
    return UI_PAGE_PAD + col * (kCardW + UI_GUTTER_WIDE);
}
int rowY(int row) {
    return UI_PAGE_PAD + row * (kCardH + UI_GUTTER_WIDE);
}

// Card internals, matching the padding ui_value_tile.cpp established for the
// v2 cards ("design turn 2d") rather than inventing a second inset.
constexpr int kCardPadX = 20;
constexpr int kCardPadY = 16;
constexpr int kChipSize = 48;
constexpr int kDotSize = 10;

}  // namespace

UIMenuPage::CardRect UIMenuPage::cardRect(size_t index) const {
    const int col = static_cast<int>(index) % kCols;
    const int line = static_cast<int>(index) / kCols;
    return {colX(col), rowY(line), kCardW, kCardH, false};
}

void UIMenuPage::onEnter(lv_obj_t* parent) {
    root_ = lv_obj_create(parent);
    lv_obj_remove_style_all(root_);
    lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(root_, UI_COLOR_BG, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_align(root_, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    // Title is rendered by navigator header; omit internal title. The grid
    // always fits the content area (<= 8 items), so cards are absolutely
    // positioned children of root_ rather than a scrolling container.
    rebuildGrid();

    updateContextLine();

    // One second is fast enough for "is the link up" and slow enough that the
    // menu costs nothing to leave sitting on screen. Each tick writes a label
    // only when its text actually changed, so a steady state does not
    // invalidate a card at all.
    context_timer_ = lv_timer_create(
        [](lv_timer_t* t) {
            static_cast<UIMenuPage*>(lv_timer_get_user_data(t))->refreshContext();
        },
        1000,
        this);
}

void UIMenuPage::onExit() {
    if (context_timer_) {
        lv_timer_delete(context_timer_);
        context_timer_ = nullptr;
    }
    if (root_) {
        lv_obj_del(root_);
        root_ = nullptr;
    }
    // The Row pointers belong to the tree just deleted; keeping them would
    // leave applyRowState() writing styles into freed objects on re-entry.
    rows_.clear();
}

void UIMenuPage::onInput(const InputEvent& evt) {
    switch (evt.type) {
        case InputType::EncoderLeft:
            moveSelection(-1);
            break;
        case InputType::EncoderRight:
            moveSelection(+1);
            break;
        case InputType::ButtonPress:
        case InputType::EncoderClick:
            activateSelection();
            break;
        default:
            break;
    }
}

void UIMenuPage::onTrackChanged() {
    updateContextLine();
    UINavigator::instance().refreshContext();
}

void UIMenuPage::updateContextLine() {
    snprintf(
        context_line_, sizeof(context_line_), "Track %u", trackDisplayNumber(getCurrentTrack()));
}

std::array<Softkey, NUM_SOFTKEYS> UIMenuPage::getSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};

    if (UINavigator::instance().canPop()) {
        keys[0] = {"Back", []() { UINavigator::instance().pop(); }};
    }

    keys[1] = {"Select", [this]() { activateSelection(); }};

    return keys;
}

void UIMenuPage::rebuildGrid() {
    if (!root_)
        return;
    lv_obj_clean(root_);
    rows_.clear();
    rows_.resize(items_.size());

    for (size_t i = 0; i < items_.size() && i < static_cast<size_t>(kCols * kRows); ++i) {
        const MenuItem& item = items_[i];
        Row& row = rows_[i];
        const CardRect rect = cardRect(i);
        const int cardW = rect.w;

        row.card = cardCreate(root_, rect.x, rect.y, rect.w, rect.h);
        lv_obj_add_flag(row.card, LV_OBJ_FLAG_CLICKABLE);

        // Number chip: accent-filled when this card is the selection,
        // line-filled otherwise. applyRowState() below sets its colours.
        // A compact card has none: the title takes the chip's place.
        const int titleY = rect.compact ? kCardPadY : kCardPadY + kChipSize + UI_PADDING_MEDIUM;
        if (!rect.compact) {
            row.chip = lv_obj_create(row.card);
            lv_obj_remove_style_all(row.chip);
            lv_obj_set_size(row.chip, kChipSize, kChipSize);
            lv_obj_set_pos(row.chip, kCardPadX, kCardPadY);
            lv_obj_set_style_bg_opa(row.chip, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(row.chip, UI_RADIUS_CHIP, 0);
            lv_obj_remove_flag(row.chip, LV_OBJ_FLAG_SCROLLABLE);

            row.chip_label = lv_label_create(row.chip);
            char number[4];
            snprintf(number, sizeof(number), "%02u", static_cast<unsigned>(i + 1));
            lv_label_set_text(row.chip_label, number);
            lv_obj_set_style_text_font(row.chip_label, UI_FONT_MONO_SMALL, 0);
            lv_obj_center(row.chip_label);
        }

        // The panel jump-key name, when this group really has one
        // (createMainMenu() passes it through addItem()'s hint); left blank
        // rather than showing a key that does not exist.
        if (!item.hint.empty()) {
            lv_obj_t* hint = lv_label_create(row.card);
            lv_label_set_text(hint, item.hint.c_str());
            lv_obj_set_style_text_font(hint, UI_FONT_MONO_MICRO, 0);
            lv_obj_set_style_text_color(hint, UI_COLOR_DIMMER, 0);
            lv_obj_align(hint, LV_ALIGN_TOP_RIGHT, -kCardPadX, kCardPadY);
        }

        lv_obj_t* title = lv_label_create(row.card);
        lv_label_set_text(title, item.label.c_str());
        lv_obj_set_style_text_font(title, UI_FONT_HEADING, 0);
        lv_obj_set_style_text_color(title, UI_COLOR_FG, 0);
        lv_obj_set_pos(title, kCardPadX, titleY);

        if (!item.purpose.empty()) {
            lv_obj_t* purpose = lv_label_create(row.card);
            lv_label_set_text(purpose, item.purpose.c_str());
            lv_obj_set_style_text_font(purpose, UI_FONT_SMALL, 0);
            lv_obj_set_style_text_color(purpose, UI_COLOR_DIM, 0);
            lv_obj_set_width(purpose, cardW - 2 * kCardPadX);
            lv_label_set_long_mode(purpose, LV_LABEL_LONG_WRAP);
            lv_obj_align_to(purpose, title, LV_ALIGN_OUT_BOTTOM_LEFT, 0, UI_PADDING_SMALL);
        }

        // Health dot, then the live context line - bottom-left, in that
        // reading order. Both are static once placed: the dot's presence
        // (not its text) decides the context label's x, so neither needs
        // repositioning as the context text changes on refresh.
        if (item.ok) {
            row.dot = lv_obj_create(row.card);
            lv_obj_remove_style_all(row.dot);
            lv_obj_set_size(row.dot, kDotSize, kDotSize);
            lv_obj_set_style_radius(row.dot, kDotSize / 2, 0);
            lv_obj_set_style_bg_opa(row.dot, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(row.dot, UI_COLOR_DIMMER, 0);
        }
        if (item.context || item.blocked) {
            row.context = lv_label_create(row.card);
            lv_obj_set_style_text_font(row.context, UI_FONT_MONO_SMALL, 0);
            lv_obj_set_style_text_color(row.context, UI_COLOR_DIM, 0);
            lv_label_set_text(row.context, "");
            const int text_x = kCardPadX + (row.dot ? kDotSize + UI_PADDING_SMALL : 0);
            // A name that does not fit is clipped with dots, never wrapped over the
            // card's edge (a Voice or Preset name is up to 23 characters).
            lv_label_set_long_mode(row.context, LV_LABEL_LONG_DOT);
            lv_obj_set_width(row.context, cardW - text_x - kCardPadX);
            lv_obj_align(row.context, LV_ALIGN_BOTTOM_LEFT, text_x, -kCardPadY);
            if (row.dot) {
                lv_obj_align_to(row.dot, row.context, LV_ALIGN_OUT_LEFT_MID, -UI_PADDING_SMALL, 0);
            }
        }

        lv_obj_add_event_cb(
            row.card,
            [](lv_event_t* e) {
                auto* self = static_cast<UIMenuPage*>(lv_event_get_user_data(e));
                lv_obj_t* target = static_cast<lv_obj_t*>(lv_event_get_target(e));
                for (size_t j = 0; j < self->rows_.size(); ++j) {
                    if (self->rows_[j].card != target) {
                        continue;
                    }
                    self->selected_ = static_cast<int>(j);
                    // Deferred: activating pushes a page, which deletes this
                    // card while its own event is still being dispatched.
                    lv_async_call(
                        [](void* ud) { static_cast<UIMenuPage*>(ud)->activateSelection(); }, self);
                    break;
                }
            },
            LV_EVENT_SHORT_CLICKED,
            this);

        applyRowState(i);
    }
    refreshContext();
}

// Focus styling for one card. Split out so moving the selection touches only
// the card losing focus and the card gaining it.
void UIMenuPage::applyRowState(size_t index) {
    if (index >= rows_.size() || !rows_[index].card) {
        return;
    }
    const bool on = static_cast<int>(index) == selected_;
    Row& row = rows_[index];
    // cardSetFocus flips one state (LV_STATE_CHECKED); the card's own
    // card_focus style supplies the 2 px accent border.
    cardSetFocus(row.card, on);
    if (row.chip) {
        lv_obj_set_style_bg_color(row.chip, on ? UI_COLOR_ACCENT : UI_COLOR_LINE, 0);
    }
    if (row.chip_label) {
        lv_obj_set_style_text_color(row.chip_label, on ? UI_COLOR_ACCENT_FG : UI_COLOR_FG, 0);
    }
}

// Polled once a second while the menu is on screen. Writes only on change, so
// a menu nobody is touching costs one comparison per card per second and no
// invalidation at all.
void UIMenuPage::refreshContext() {
    for (size_t i = 0; i < rows_.size() && i < items_.size(); ++i) {
        Row& row = rows_[i];
        const std::string reason = blockedReason(i);
        const bool blocked = !reason.empty();
        if (row.context && (blocked || items_[i].context)) {
            // A blocked card says why instead of what it points at.
            labelSet(row.context, (blocked ? reason : items_[i].context()).c_str());
        }
        if (static_cast<int>(blocked) != row.last_blocked) {
            row.last_blocked = blocked ? 1 : 0;
            // DISABLED is the state a test (and the theme) can read; the opacity is
            // what makes it read as unavailable on the panel.
            if (blocked)
                lv_obj_add_state(row.card, LV_STATE_DISABLED);
            else
                lv_obj_remove_state(row.card, LV_STATE_DISABLED);
            lv_obj_set_style_opa(row.card, blocked ? LV_OPA_50 : LV_OPA_COVER, 0);
        }
        if (row.dot && items_[i].ok) {
            const int ok = items_[i].ok() ? 1 : 0;
            if (ok != row.last_ok) {
                row.last_ok = ok;
                lv_obj_set_style_bg_color(row.dot, ok ? UI_COLOR_OK : UI_COLOR_WARN, 0);
            }
        }
    }
}

// Debug harness: the highlighted item, so a host can steer with the encoder
// from wherever the highlight was left rather than guessing.
size_t UIMenuPage::consoleState(char* out, size_t cap, size_t len) {
    using namespace WaveX::Debug;
    len = AppendKvInt(out, cap, len, "items", static_cast<long>(items_.size()));
    const bool valid = selected_ >= 0 && selected_ < static_cast<int>(items_.size());
    len = AppendKvInt(out, cap, len, "selidx", valid ? selected_ : -1);
    len = AppendKvInt(out,
                      cap,
                      len,
                      "selblocked",
                      valid && !blockedReason(static_cast<size_t>(selected_)).empty());
    return AppendKvText(
        out, cap, len, "sel", valid ? items_[static_cast<size_t>(selected_)].label.c_str() : "-");
}

void UIMenuPage::moveSelection(int delta) {
    if (items_.empty())
        return;

    const size_t previous = static_cast<size_t>(selected_);
    selected_ = static_cast<int>((selected_ + delta + items_.size()) % items_.size());
    // Two cards restyled, not the whole grid rebuilt. The old rebuild ran
    // lv_obj_clean() plus a full reconstruction on every encoder detent, which
    // invalidated the entire content area to move one highlight.
    applyRowState(previous);
    applyRowState(static_cast<size_t>(selected_));

    ESP_LOGD(TAG, "Selection moved to %d: %s", selected_, items_[selected_].label.c_str());
}

std::string UIMenuPage::blockedReason(size_t index) const {
    if (index >= items_.size() || !items_[index].blocked)
        return {};
    return items_[index].blocked();
}

void UIMenuPage::activateSelection() {
    if (selected_ >= 0 && selected_ < (int)items_.size()) {
        if (!blockedReason(static_cast<size_t>(selected_)).empty()) {
            ESP_LOGI(TAG, "Menu item blocked: %s", items_[selected_].label.c_str());
            return;
        }
        ESP_LOGI(TAG, "Activating menu item: %s", items_[selected_].label.c_str());
        if (items_[selected_].onSelect) {
            items_[selected_].onSelect();
        }
    }
}

}  // namespace wavex_ui
