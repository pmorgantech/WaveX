#include "debug/console_command.h"
#include "spi_protocol/protocol.h"
#include "ui/ui_main_menu.h"
#include "ui/ui_navigator.h"
#include "ui/ui_page.h"
#include "ui_theme.h"
#include "usb_sample_import.h"

#include <array>
#include <cstdio>
#include <cstring>

namespace wavex_ui {
namespace {
using namespace WaveX::Protocol;
class UsbImportPage : public UIPage {
   public:
    const char* name() const override { return "USB import"; }
    void onEnter(lv_obj_t* parent) override {
        drawn_ = false;
        root_ = lv_obj_create(parent);
        ui_theme_apply_container_style(root_, false);
        lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
        lv_obj_set_style_pad_all(root_, UI_PADDING_MEDIUM, 0);
        lv_obj_set_style_pad_row(root_, UI_PADDING_SMALL, 0);
        lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
        path_ = label(root_, "USB /", UI_FONT_BODY);
        lv_label_set_long_mode(path_, LV_LABEL_LONG_DOT);
        status_ =
            label(root_, "Select Storage mode in Settings > MIDI, then restart", UI_FONT_SMALL);
        lv_obj_set_height(status_, UI_HEADER_HEIGHT);
        lv_label_set_long_mode(status_, LV_LABEL_LONG_DOT);
        auto* grid = lv_obj_create(root_);
        ui_theme_apply_container_style(grid, false);
        lv_obj_set_width(grid, lv_pct(100));
        lv_obj_set_flex_grow(grid, 1);
        lv_obj_set_style_pad_all(grid, 0, 0);
        lv_obj_set_style_pad_gap(grid, UI_PADDING_SMALL, 0);
        static const int32_t columns[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
        static const int32_t rows[] = {
            LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
        lv_obj_set_grid_dsc_array(grid, columns, rows);
        for (unsigned i = 0; i < rows_.size(); ++i) {
            auto& row = rows_[i];
            row.owner = this;
            row.index = static_cast<uint8_t>(i);
            row.button = lv_button_create(grid);
            ui_theme_apply_button_style(row.button, false);
            lv_obj_set_grid_cell(
                row.button, LV_GRID_ALIGN_STRETCH, i % 2, 1, LV_GRID_ALIGN_STRETCH, i / 2, 1);
            row.text = label(row.button, "--", UI_FONT_BODY);
            lv_obj_center(row.text);
            lv_obj_add_event_cb(
                row.button,
                [](lv_event_t* e) {
                    auto& row = *static_cast<Row*>(lv_event_get_user_data(e));
                    row.owner->selected_ = row.index;
                    wavex_usb::SelectImport(row.owner->shown_.revision, row.index);
                    row.owner->showSelection();
                },
                LV_EVENT_CLICKED,
                &row);
        }
        refresh();
        timer_ = lv_timer_create(
            [](lv_timer_t* t) {
                static_cast<UsbImportPage*>(lv_timer_get_user_data(t))->refresh();
            },
            100,
            this);
    }
    void onExit() override {
        if (timer_)
            lv_timer_delete(timer_);
        timer_ = nullptr;
        if (root_)
            lv_obj_delete(root_);
        root_ = path_ = status_ = nullptr;
        for (auto& row: rows_)
            row = {};
    }
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        keys[0] = {"Back", [] { UINavigator::instance().pop(); }};
        const bool available =
            shown_.state == wavex_usb::State::Ready || shown_.state == wavex_usb::State::Done ||
            shown_.state == wavex_usb::State::Failed || shown_.state == wavex_usb::State::Unknown;
        keys[1] = {"Up",
                   [this] {
                       char path[sizeof(shown_.path)];
                       std::strcpy(path, shown_.path);
                       auto* slash = std::strrchr(path, '/');
                       if (slash == path)
                           path[1] = 0;
                       else if (slash)
                           *slash = 0;
                       wavex_usb::BrowseImport(path);
                   },
                   available && std::strcmp(shown_.path, "/"),
                   "At root or busy"};
        keys[2] = {"Previous",
                   [this] { wavex_usb::BrowseImport(shown_.path, shown_.page - 1); },
                   available && shown_.page > 0,
                   "First page or busy"};
        keys[3] = {"Next",
                   [this] { wavex_usb::BrowseImport(shown_.path, shown_.page + 1); },
                   available && shown_.more,
                   "Last page or busy"};
        keys[4] = {"Refresh",
                   [this] { wavex_usb::BrowseImport(shown_.path); },
                   available,
                   "USB unavailable or busy"};
        keys[5] = {"Cancel import",
                   [] { wavex_usb::CancelImport(); },
                   shown_.state == wavex_usb::State::Importing,
                   "No import running"};
        return keys;
    }
    void onInput(const InputEvent& event) override {
        if (event.type == InputType::EncoderRight || event.type == InputType::EncoderLeft) {
            if (shown_.count)
                selected_ = static_cast<uint8_t>(
                    (selected_ + shown_.count + (event.type == InputType::EncoderRight ? 1 : -1)) %
                    shown_.count);
            showSelection();
        } else if (event.type == InputType::EncoderClick) {
            wavex_usb::SelectImport(shown_.revision, selected_);
        } else
            UIPage::onInput(event);
    }
    size_t consoleState(char* out, size_t cap, size_t len) override {
        len = WaveX::Debug::AppendKvInt(out, cap, len, "usbimport", static_cast<int>(shown_.state));
        return WaveX::Debug::AppendKvInt(out, cap, len, "importbytes", shown_.received);
    }

   private:
    struct Row {
        UsbImportPage* owner = nullptr;
        uint8_t index = 0;
        lv_obj_t* button = nullptr;
        lv_obj_t* text = nullptr;
    };
    lv_obj_t* label(lv_obj_t* parent, const char* value, const lv_font_t* font) {
        auto* out = lv_label_create(parent);
        ui_theme_apply_label_style(out, false);
        lv_obj_set_style_text_font(out, font, 0);
        lv_obj_set_width(out, lv_pct(100));
        lv_label_set_long_mode(out, LV_LABEL_LONG_WRAP);
        lv_label_set_text(out, value);
        return out;
    }
    void text(lv_obj_t* label, const char* value) {
        if (std::strcmp(lv_label_get_text(label), value))
            lv_label_set_text(label, value);
    }
    void showSelection() {
        for (unsigned i = 0; i < rows_.size(); ++i) {
            const bool selected = i == selected_ && i < shown_.count;
            const auto color = (selected ? UI_COLOR_ACCENT : UI_COLOR_BORDER);
            if (!lv_color_eq(lv_obj_get_style_border_color(rows_[i].button, LV_PART_MAIN), color))
                lv_obj_set_style_border_color(rows_[i].button, color, 0);
        }
    }
    void refresh() {
        const auto state = wavex_usb::ReadImport();
        if (drawn_ && std::memcmp(&state, &shown_, sizeof(state)) == 0)
            return;
        shown_ = state;
        drawn_ = true;
        if (selected_ >= shown_.count)
            selected_ = 0;
        text(path_, state.path[0] ? state.path : "/");
        char message[160];
        using State = wavex_usb::State;
        switch (state.state) {
            case State::Disabled:
                std::snprintf(message, sizeof(message), "Select Storage USB mode and restart");
                break;
            case State::Waiting:
                std::snprintf(message, sizeof(message), "Connect a FAT USB stick");
                break;
            case State::Scanning:
                std::snprintf(message, sizeof(message), "Reading folder...");
                break;
            case State::Ready:
                std::snprintf(message, sizeof(message), "Select a WAV to copy to /wavex/imports");
                break;
            case State::Importing:
                std::snprintf(message,
                              sizeof(message),
                              "%s: %lu / %lu bytes",
                              state.filename,
                              static_cast<unsigned long>(state.received),
                              static_cast<unsigned long>(state.total));
                break;
            case State::Done:
                std::snprintf(message,
                              sizeof(message),
                              "Imported %s. Open Sample Browse to load.",
                              state.filename);
                break;
            case State::Unknown:
                std::snprintf(
                    message, sizeof(message), "Result unknown. Check SD imports before retrying.");
                break;
            case State::Failed: {
                const char* reason =
                    state.error == IMPORT_EXISTS     ? "Name exists: rename source before importing"
                    : state.error == IMPORT_BAD_FILE ? "Unsupported WAV: use PCM16 mono or stereo"
                    : state.error == IMPORT_BUSY     ? "Audio engine storage busy; retry later"
                    : state.error == IMPORT_NO_SPACE ? "SD card is full"
                    : state.error == IMPORT_CANCELLED ? "Import cancelled"
                    : state.error == IMPORT_TIMEOUT
                        ? "Import timed out; check card and link"
                        : "USB / SD / link error; reconnect and refresh";
                std::snprintf(message, sizeof(message), "%s", reason);
                break;
            }
        }
        text(status_, message);
        for (unsigned i = 0; i < wavex_usb::kPageEntries; ++i) {
            std::snprintf(message,
                          sizeof(message),
                          "%s%s",
                          i < state.count ? state.entries[i].name : "--",
                          i < state.count && state.entries[i].directory ? " /" : "");
            text(rows_[i].text, message);
            const bool disabled = i >= state.count || state.state == State::Importing ||
                                  state.state == State::Scanning || state.state == State::Waiting ||
                                  state.state == State::Disabled;
            if (lv_obj_has_state(rows_[i].button, LV_STATE_DISABLED) != disabled) {
                if (disabled)
                    lv_obj_add_state(rows_[i].button, LV_STATE_DISABLED);
                else
                    lv_obj_remove_state(rows_[i].button, LV_STATE_DISABLED);
            }
        }
        showSelection();
        UINavigator::instance().refreshSoftkeys();
    }
    std::array<Row, wavex_usb::kPageEntries> rows_{};
    lv_obj_t *path_ = nullptr, *status_ = nullptr;
    wavex_usb::Snapshot shown_{};
    lv_timer_t* timer_ = nullptr;
    uint8_t selected_ = 0;
    bool drawn_ = false;
};
}  // namespace
std::shared_ptr<UIPage> createUsbImportPage() {
    return std::make_shared<UsbImportPage>();
}
}  // namespace wavex_ui
