#include "esp_random.h"
#include "inter_mcu.h"
#include "ui/ui_navigator.h"
#include "ui/ui_system_pages.h"
#include "ui_theme.h"

#include <array>
#include <cstdio>
#include <cstring>
namespace wavex_ui {
namespace {
using namespace WaveX::Protocol;
class UsbStoragePage : public UIPage {
   public:
    const char* name() const override { return "Daisy USB import"; }
    void onEnter(lv_obj_t* parent) override {
        known_ = false;
        pending_ = query_ = expected_ = 0;
        unknown_ = false;
        root_ = lv_obj_create(parent);
        ui_theme_apply_container_style(root_, false);
        lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
        lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(root_, UI_PADDING_SMALL, 0);
        path_ = label(root_, "Daisy USB", UI_FONT_BODY);
        lv_label_set_long_mode(path_, LV_LABEL_LONG_DOT);
        message_ = label(root_, "Reading status...", UI_FONT_SMALL);
        lv_obj_set_height(message_, UI_HEADER_HEIGHT);
        lv_label_set_long_mode(message_, LV_LABEL_LONG_DOT);
        auto* grid = lv_obj_create(root_);
        ui_theme_apply_container_style(grid, false);
        lv_obj_set_width(grid, lv_pct(100));
        lv_obj_set_flex_grow(grid, 1);
        lv_obj_set_style_pad_all(grid, 0, 0);
        lv_obj_set_style_pad_gap(grid, UI_PADDING_SMALL, 0);
        static const int32_t cols[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
        static const int32_t rows[] = {
            LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
        lv_obj_set_grid_dsc_array(grid, cols, rows);
        for (unsigned i = 0; i < cards_.size(); ++i) {
            auto& card = cards_[i];
            card.owner = this;
            card.index = i;
            card.button = lv_button_create(grid);
            ui_theme_apply_button_style(card.button, false);
            lv_obj_set_grid_cell(
                card.button, LV_GRID_ALIGN_STRETCH, i % 2, 1, LV_GRID_ALIGN_STRETCH, i / 2, 1);
            card.text = label(card.button, "--", UI_FONT_BODY);
            lv_obj_center(card.text);
            lv_obj_add_event_cb(
                card.button,
                [](lv_event_t* e) {
                    auto* c = static_cast<Card*>(lv_event_get_user_data(e));
                    c->owner->select(c->index);
                },
                LV_EVENT_CLICKED,
                &card);
        }
        get();
        render();
        timer_ = lv_timer_create(
            [](lv_timer_t* t) { static_cast<UsbStoragePage*>(lv_timer_get_user_data(t))->poll(); },
            100,
            this);
    }
    void onExit() override {
        if (timer_)
            lv_timer_delete(timer_);
        timer_ = nullptr;
        if (root_)
            lv_obj_delete(root_);
        root_ = path_ = message_ = nullptr;
        for (auto& c: cards_)
            c = {};
    }
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        const bool available = known_ && !pending_ && !busy();
        keys[1] = {"Parent",
                   [this] {
                       char path[160];
                       std::strcpy(path, folder_);
                       auto* slash = std::strrchr(path, '/');
                       if (slash == path + 2)
                           path[3] = 0;
                       else if (slash)
                           *slash = 0;
                       browse(path, 0);
                   },
                   available && std::strcmp(folder_, "1:/"),
                   "At root or busy"};
        keys[4] = {"Refresh",
                   [this] {
                       if (!known_ || unknown_) {
                           unknown_ = false;
                           known_ = false;
                           get();
                           render();
                       } else
                           browse(folder_, 0);
                   },
                   !pending_ && !busy(),
                   "Wait for current operation"};
        keys[5] = {"Cancel copy",
                   [this] {
                       UsbStorageOpMessage m;
                       m.op = USB_STORAGE_CANCEL;
                       m.target_id = state_.operation_id;
                       send(m);
                   },
                   known_ && busy() && !pending_,
                   "No operation running"};
        return keys;
    }
    // NAV_A walks the entries on this page and NAV_B turns the pages of the listing; a push
    // opens the folder or imports the file. There are no Previous / Next keys.
    void onInput(const InputEvent& e) override {
        if (e.isNavBTurn()) {
            const bool available =
                known_ && !pending_ && !busy() && state_.state == USB_STORAGE_READY;
            if (available && e.steps() < 0 && state_.page > 0)
                browse(folder_, state_.page - 1);
            else if (available && e.steps() > 0 && state_.more && state_.page < UINT16_MAX)
                browse(folder_, state_.page + 1);
        } else if (e.type == InputType::EncoderRight || e.type == InputType::EncoderLeft) {
            if (state_.count)
                selected_ = static_cast<uint8_t>(
                    (selected_ + state_.count + (e.type == InputType::EncoderRight ? 1 : -1)) %
                    state_.count);
            render();
        } else if (e.isPush())
            select(selected_);
        else
            UIPage::onInput(e);
    }

   private:
    struct Card {
        UsbStoragePage* owner = nullptr;
        unsigned index = 0;
        lv_obj_t* button = nullptr;
        lv_obj_t* text = nullptr;
    };
    std::array<Card, USB_STORAGE_ENTRIES> cards_{};
    UsbStorageStatusMessage state_{};
    lv_obj_t *path_ = nullptr, *message_ = nullptr;
    lv_timer_t* timer_ = nullptr;
    uint32_t pending_ = 0, query_ = 0, expected_ = 0, sent_ = 0, polled_ = 0, seen_ = 0;
    uint8_t selected_ = 0;
    bool known_ = false, unknown_ = false;
    char folder_[160] = "1:/";
    bool busy() const {
        return known_ &&
               (state_.state == USB_STORAGE_WAITING || state_.state == USB_STORAGE_SCANNING ||
                state_.state == USB_STORAGE_COPYING || state_.state == USB_STORAGE_PREPARING ||
                state_.state == USB_STORAGE_FINALIZING);
    }
    static uint32_t nextId() {
        uint32_t id;
        do {
            id = esp_random();
        } while (!id);
        return id;
    }
    lv_obj_t* label(lv_obj_t* parent, const char* text, const lv_font_t* font) {
        auto* l = lv_label_create(parent);
        ui_theme_apply_label_style(l, false);
        lv_obj_set_style_text_font(l, font, 0);
        lv_obj_set_width(l, lv_pct(100));
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_label_set_text(l, text);
        return l;
    }
    static void text(lv_obj_t* l, const char* s) {
        if (std::strcmp(lv_label_get_text(l), s))
            lv_label_set_text(l, s);
    }
    void get() {
        UsbStorageOpMessage m;
        m.request_id = nextId();
        if (inter_mcu_send_usb_storage(m) == ESP_OK) {
            query_ = m.request_id;
            polled_ = lv_tick_get();
        }
    }
    void send(UsbStorageOpMessage m) {
        m.request_id = nextId();
        if (inter_mcu_send_usb_storage(m) == ESP_OK) {
            query_ = 0;
            pending_ = m.request_id;
            expected_ = m.op == USB_STORAGE_CANCEL ? m.target_id : m.request_id;
            sent_ = lv_tick_get();
            unknown_ = false;
        }
        render();
    }
    void browse(const char* path, uint16_t page) {
        UsbStorageOpMessage m;
        m.op = USB_STORAGE_BROWSE;
        m.page = page;
        std::strcpy(m.path, path);
        send(m);
    }
    void select(unsigned index) {
        if (!known_ || unknown_ || pending_ || state_.error || state_.state != USB_STORAGE_READY ||
            index >= state_.count)
            return;
        selected_ = index;
        const auto& e = state_.entries[index];
        UsbStorageOpMessage m;
        m.op = e.directory ? USB_STORAGE_BROWSE : USB_STORAGE_COPY;
        m.media = state_.media;
        const int n = std::snprintf(m.path,
                                    sizeof(m.path),
                                    "%s%s%s",
                                    state_.path,
                                    std::strcmp(state_.path, "1:/") ? "/" : "",
                                    e.name);
        if (n < 0 || static_cast<size_t>(n) >= sizeof(m.path)) {
            text(message_, "Path too long");
            return;
        }
        send(m);
    }
    void poll() {
        const auto now = lv_tick_get();
        UsbStorageStatusMessage s;
        bool changed = false;
        if (inter_mcu_get_usb_storage(&s) && IsValidUsbStorageStatus(s) &&
            (s.request_id == query_ || (pending_ && s.request_id == pending_))) {
            changed = pending_ != 0;
            if (pending_) {
                unknown_ = s.request_id != pending_ && s.operation_id != expected_;
                pending_ = 0;
            }
            auto visual = s;
            visual.request_id = state_.request_id;
            changed = changed || !known_ || std::memcmp(&visual, &state_, sizeof(s));
            known_ = true;
            seen_ = now;
            state_ = s;
            if (state_.state == USB_STORAGE_READY && !state_.error)
                std::strcpy(folder_, state_.path);
            if (s.request_id == query_)
                query_ = 0;
        }
        if (pending_ && now - sent_ >= 5000) {
            pending_ = 0;
            known_ = false;
            unknown_ = true;
            changed = true;
        }
        if (known_ && now - seen_ >= 5000) {
            known_ = false;
            unknown_ = true;
            changed = true;
        }
        if (now - polled_ >= 500) {
            get();
        }
        if (changed)
            render();
    }
    void render() {
        if (!root_)
            return;
        text(path_, known_ && state_.path[0] ? state_.path : "Daisy USB");
        char message[192];
        const char* hint = "Stop playback, then Refresh to browse the Daisy USB stick";
        if (unknown_)
            hint = "Result unconfirmed. Refresh status before trying again.";
        else if (pending_)
            hint = "Request sent...";
        else if (!known_)
            hint = "Reading Daisy USB status...";
        else if (state_.error) {
            switch (state_.error) {
                case USB_STORAGE_STOP_FIRST:
                    hint = "Stop playback and release notes, then Refresh";
                    break;
                case USB_STORAGE_NOT_READY:
                    hint = "Insert a writable Daisy SD card, then Refresh";
                    break;
                case USB_STORAGE_BUSY:
                    hint = "Storage busy; retry later";
                    break;
                case USB_STORAGE_STALE:
                    hint = "USB media changed; Refresh before selecting";
                    break;
                case USB_STORAGE_BAD_FILE:
                    hint = "Use a PCM16 mono/stereo WAV";
                    break;
                case USB_STORAGE_EXISTS:
                    hint = "Name already exists on SD; rename the source";
                    break;
                case USB_STORAGE_NO_SPACE:
                    hint = "SD card is full";
                    break;
                case USB_STORAGE_CANCELLED:
                    hint = "Cancelled. Refresh to browse.";
                    break;
                case USB_STORAGE_RESTART_REQUIRED:
                    hint = "Transfer failed; stop playback, then restart Daisy before retrying";
                    break;
                case USB_STORAGE_TIMEOUT:
                    hint = "USB not ready. Connect a powered stick to Daisy and Refresh.";
                    break;
                default:
                    hint = "USB/SD error. Check media, then Refresh.";
                    break;
            }
        } else if (state_.state == USB_STORAGE_WAITING)
            hint = "Waiting for Daisy USB media; playback paused";
        else if (state_.state == USB_STORAGE_SCANNING)
            hint = "Reading USB folder; playback paused";
        else if (state_.state == USB_STORAGE_PREPARING)
            hint = "Preparing file; playback paused";
        else if (state_.state == USB_STORAGE_FINALIZING)
            hint = "Stop transport, release notes and clear arp latch to finish";
        else if (state_.state == USB_STORAGE_READY)
            hint = "Select a WAV to copy locally to SD /wavex/imports";
        else if (state_.state == USB_STORAGE_DONE)
            hint = "Imported. Open Samples > Card to load; Refresh for another file.";
        if (known_ && !unknown_ && !pending_ && state_.state == USB_STORAGE_COPYING &&
            !state_.error) {
            std::snprintf(message,
                          sizeof(message),
                          "Copying: %lu / %lu bytes; resident playback available",
                          static_cast<unsigned long>(state_.copied),
                          static_cast<unsigned long>(state_.total));
            hint = message;
        }
        text(message_, hint);
        if (selected_ >= state_.count)
            selected_ = 0;
        for (unsigned i = 0; i < cards_.size(); ++i) {
            auto& c = cards_[i];
            const bool present = known_ && state_.state == USB_STORAGE_READY && i < state_.count;
            std::snprintf(message,
                          sizeof(message),
                          "%s%s",
                          present ? state_.entries[i].name : "--",
                          present && state_.entries[i].directory ? " /" : "");
            text(c.text, message);
            const bool disabled = !present || pending_ || unknown_ || state_.error;
            if (lv_obj_has_state(c.button, LV_STATE_DISABLED) != disabled) {
                if (disabled)
                    lv_obj_add_state(c.button, LV_STATE_DISABLED);
                else
                    lv_obj_remove_state(c.button, LV_STATE_DISABLED);
            }
            const auto color = i == selected_ && present ? UI_COLOR_ACCENT : UI_COLOR_BORDER;
            if (!lv_color_eq(lv_obj_get_style_border_color(c.button, LV_PART_MAIN), color))
                lv_obj_set_style_border_color(c.button, color, 0);
        }
        UINavigator::instance().refreshSoftkeys();
    }
};
}  // namespace
std::shared_ptr<UIPage> createUsbStoragePage() {
    return std::make_shared<UsbStoragePage>();
}
}  // namespace wavex_ui
