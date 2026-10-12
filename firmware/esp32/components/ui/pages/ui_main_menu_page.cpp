// WaveX main menu (Home)
#include "ui/ui_main_menu_page.h"

#include <strings.h>

#include "../components/ui_controls.h"
#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "ui/current_cursor.h"
#include "ui/current_sample.h"
#include "ui/current_track.h"
#include "ui/ui_mode.h"
#include "ui/ui_navigator.h"
#include "ui/ui_samples_page.h"

#include <cstdio>
#include <cstring>

namespace wavex_ui {
namespace {

// Three cards by two, filling the content area like the other full-screen grids.
constexpr int kCols = 3;
constexpr int kRows = 2;
constexpr int kCardW = (UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - (kCols - 1) * UI_GUTTER_WIDE) / kCols;
constexpr int kCardH = (UI_CONTENT_HEIGHT - 2 * UI_PAGE_PAD - (kRows - 1) * UI_GUTTER_WIDE) / kRows;
constexpr int kCardPad = 20;
constexpr int kCards = static_cast<int>(kModeCount);
static_assert(kCards == kCols * kRows, "one card per mode");

UiMode cardMode(int index) {
    return static_cast<UiMode>(static_cast<int>(UiMode::Sample) + index);
}

// The cursor object the mode acts on, in the header chips' text; empty for a mode with none.
void formatCursor(UiMode mode, char* out, unsigned cap) {
    out[0] = '\0';
    switch (mode) {
        case UiMode::Sample: {
            const unsigned id = getCurrentSampleId();
            if (id != 0)
                std::snprintf(out, cap, "S%u", id);
            break;
        }
        case UiMode::Voice:
            formatVoiceChip(out, cap);
            break;
        case UiMode::Preset:
            formatPresetChip(out, cap);
            break;
        case UiMode::Sequence:
        case UiMode::Play:
            formatTrackChip(out, cap, getCurrentTrack());
            break;
        default:
            break;
    }
}

class UIMainMenuPage : public UIPage {
   public:
    const char* name() const override { return "Home"; }

    void onEnter(lv_obj_t* parent) override {
        root_ = lv_obj_create(parent);
        lv_obj_remove_style_all(root_);
        lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
        lv_obj_set_style_bg_color(root_, UI_COLOR_BG, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
        for (int i = 0; i < kCards; ++i)
            buildCard(i);
        refreshCursors();
        applyFocus();
        // The cursor moves from other tasks' work (a Track change, a binding arriving);
        // a half-second poll that writes only on change costs nothing while idle.
        timer_ = lv_timer_create(
            [](lv_timer_t* t) {
                static_cast<UIMainMenuPage*>(lv_timer_get_user_data(t))->refreshCursors();
            },
            500,
            this);
    }

    void onExit() override {
        if (timer_) {
            lv_timer_delete(timer_);
            timer_ = nullptr;
        }
        // A touch queued its activation for after the event; the page is going.
        lv_async_call_cancel(activateAsync, this);
        if (root_) {
            lv_obj_delete(root_);
            root_ = nullptr;
        }
        for (auto& card: cards_)
            card = Card{};
    }

    void onInput(const InputEvent& evt) override {
        if (evt.steps())
            move(evt.steps());
        else if (evt.isSelect())
            activate();
    }

    void onTrackChanged() override { refreshCursors(); }

    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        keys[0] = {"Load sample",
                   [] {
                       UISamplesPage::setRememberedView(UISamplesPage::View::Card);
                       UINavigator::instance().openModeTab(UiMode::Sample, modetab::kSampleSamples);
                   },
                   true,
                   {},
                   false,
                   SoftkeyRole::Primary};
        keys[1] = {"Play", [] {
                       UINavigator::instance().openModeTab(UiMode::Play, modetab::kPlayPerform);
                   }};
        return keys;
    }

    size_t consoleState(char* out, size_t cap, size_t len) override {
        using namespace WaveX::Debug;
        len = AppendKvInt(out, cap, len, "items", kCards);
        return AppendKv(out, cap, len, "sel", modeName(cardMode(selected_)));
    }

    bool consoleCommand(const char* args, char* reply, size_t cap) override {
        // PAGE open <mode>: the card's action without the touch, for the debug harness.
        char verb[12] = {}, name[16] = {};
        if (std::sscanf(args ? args : "", "%11s %15s", verb, name) != 2 ||
            strcasecmp(verb, "open") != 0) {
            std::snprintf(reply, cap, "usage: open <mode>");
            return false;
        }
        const UiMode mode = modeFromName(name);
        if (mode == UiMode::None)
            return false;
        selected_ = static_cast<int>(mode) - static_cast<int>(UiMode::Sample);
        activate();
        return true;
    }

   private:
    struct Card {
        lv_obj_t* obj = nullptr;
        lv_obj_t* cursor = nullptr;
        char cursor_text[48] = {};
    };

    void buildCard(int i) {
        const UiMode mode = cardMode(i);
        const int col = i % kCols, row = i / kCols;
        Card& card = cards_[i];
        card.obj = cardCreate(root_,
                              UI_PAGE_PAD + col * (kCardW + UI_GUTTER_WIDE),
                              UI_PAGE_PAD + row * (kCardH + UI_GUTTER_WIDE),
                              kCardW,
                              kCardH);
        lv_obj_add_flag(card.obj, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t* title = lv_label_create(card.obj);
        lv_label_set_text(title, modeName(mode));
        lv_obj_set_style_text_font(title, UI_FONT_HEADING, 0);
        lv_obj_set_style_text_color(title, UI_COLOR_FG, 0);
        lv_obj_set_pos(title, kCardPad, kCardPad);

        // The mode's tab names, from the one table so the card and the header strip agree.
        const ModeTabRow tabs = modeTabs(mode);
        char hint[160] = {};
        size_t n = 0;
        for (uint8_t t = 0; t < tabs.count && n + 2 < sizeof(hint); ++t)
            n += static_cast<size_t>(
                std::snprintf(hint + n, sizeof(hint) - n, t ? " / %s" : "%s", tabs.titles[t]));
        lv_obj_t* tabs_label = lv_label_create(card.obj);
        lv_label_set_text(tabs_label, hint);
        lv_obj_set_style_text_font(tabs_label, UI_FONT_SMALL, 0);
        lv_obj_set_style_text_color(tabs_label, UI_COLOR_DIM, 0);
        lv_obj_set_width(tabs_label, kCardW - 2 * kCardPad);
        lv_label_set_long_mode(tabs_label, LV_LABEL_LONG_WRAP);
        lv_obj_align_to(tabs_label, title, LV_ALIGN_OUT_BOTTOM_LEFT, 0, UI_PADDING_MEDIUM);

        // The cursor object, bottom-left, clipped with dots rather than wrapped.
        card.cursor = lv_label_create(card.obj);
        lv_obj_set_style_text_font(card.cursor, UI_FONT_MONO_SMALL, 0);
        lv_obj_set_style_text_color(card.cursor, UI_COLOR_FG, 0);
        lv_label_set_long_mode(card.cursor, LV_LABEL_LONG_DOT);
        lv_obj_set_width(card.cursor, kCardW - 2 * kCardPad);
        lv_label_set_text(card.cursor, "");
        lv_obj_align(card.cursor, LV_ALIGN_BOTTOM_LEFT, kCardPad, -kCardPad);

        lv_obj_add_event_cb(
            card.obj,
            [](lv_event_t* e) {
                auto* self = static_cast<UIMainMenuPage*>(lv_event_get_user_data(e));
                auto* target = static_cast<lv_obj_t*>(lv_event_get_target(e));
                for (int j = 0; j < kCards; ++j)
                    if (self->cards_[j].obj == target) {
                        self->selected_ = j;
                        self->applyFocus();
                        // Deferred: opening the mode deletes this card while its own
                        // event is still being dispatched.
                        lv_async_call(activateAsync, self);
                        break;
                    }
            },
            LV_EVENT_SHORT_CLICKED,
            this);
    }

    static void activateAsync(void* self) { static_cast<UIMainMenuPage*>(self)->activate(); }

    void refreshCursors() {
        for (int i = 0; i < kCards; ++i) {
            Card& card = cards_[i];
            if (!card.cursor)
                continue;
            char text[sizeof(card.cursor_text)];
            formatCursor(cardMode(i), text, sizeof(text));
            if (std::strcmp(text, card.cursor_text) != 0) {
                std::memcpy(card.cursor_text, text, sizeof(text));
                lv_label_set_text(card.cursor, card.cursor_text);
            }
        }
    }

    void applyFocus() {
        for (int i = 0; i < kCards; ++i)
            if (cards_[i].obj)
                cardSetFocus(cards_[i].obj, i == selected_);
    }

    void move(int delta) {
        selected_ = ((selected_ + delta) % kCards + kCards) % kCards;
        applyFocus();
    }

    // The same call as the mode key: the mode opens at its remembered tab.
    void activate() { UINavigator::instance().selectMode(cardMode(selected_)); }

    Card cards_[kCards]{};
    int selected_ = 0;
    lv_timer_t* timer_ = nullptr;
};

}  // namespace

std::shared_ptr<UIPage> createMainMenuPage() {
    return std::make_shared<UIMainMenuPage>();
}

}  // namespace wavex_ui
