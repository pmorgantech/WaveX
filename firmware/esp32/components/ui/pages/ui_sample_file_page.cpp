#include "ui/ui_sample_file_page.h"

#include <esp_random.h>

#include "inter_mcu.h"
#include "ui/ui_navigator.h"
#include "ui/ui_sample_render_page.h"
#include "ui_name_sheet.h"
#include "ui_theme.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

namespace wavex_ui {
namespace {
using namespace WaveX::Protocol;
uint32_t nextId() {
    static uint32_t id = esp_random();
    if (!++id)
        ++id;
    return id;
}
const char* errorText(uint8_t error) {
    switch (error) {
        case SAMPLE_FILE_OK:
            return "Saved";
        case SAMPLE_FILE_BUSY:
            return "Storage is busy. Wait for the current operation.";
        case SAMPLE_FILE_BAD_SAMPLE:
            return "Sample unavailable or unsupported. Level/fades/loop render need PCM16. "
                   "Loop render needs an enabled loop of at least 256 frames; fade print needs "
                   "crossfade off.";
        case SAMPLE_FILE_BAD_NAME:
            return "Use letters, numbers, spaces, hyphens or underscores; no outer spaces.";
        case SAMPLE_FILE_EXISTS:
            return "Name or temporary file already exists. Choose another name.";
        case SAMPLE_FILE_NO_SPACE:
            return "Not enough free card space.";
        case SAMPLE_FILE_CHANGED:
            return "WAV or saved edits have changed. Reload and check the sample.";
        case SAMPLE_FILE_CANCELLED:
            return "Operation cancelled. Source sample is unchanged.";
        default:
            return "Card operation failed. Check the card and retry; use a new name for a copy.";
    }
}
class SampleFilePage : public UIPage {
   public:
    SampleFilePage(uint16_t id, bool copy) : sample_id_(id), copy_(copy) {}
    const char* name() const override { return copy_ ? "Save Sample As" : "Save Sample Edits"; }
    const char* contextLine() const override {
        if (!copy_)
            return nullptr;
        std::snprintf(context_,
                      sizeof(context_),
                      "%s | %s | %s | %s",
                      range_ == Range::All    ? "All"
                      : range_ == Range::Trim ? "Trim"
                                              : "Loop",
                      range_ == Range::Loop || level_mode_ == 0 ? "Keep gain"
                      : level_mode_ == 1                        ? "Print gain"
                                                                : "Normalize",
                      range_ == Range::Loop ? "Clear fades"
                      : render_fades_       ? "Print fades"
                                            : "Keep fades",
                      reverse_ ? "Reverse" : "Forward");
        return context_;
    }
    void onEnter(lv_obj_t* parent) override {
        root_ = lv_obj_create(parent);
        ui_theme_apply_container_style(root_, false);
        lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
        lv_obj_set_style_pad_all(root_, 0, 0);
        lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
        hint_ = lv_label_create(root_);
        ui_theme_apply_label_style(hint_, false);
        lv_obj_set_pos(hint_, UI_MARGIN_X, UI_PADDING_SMALL);
        lv_obj_set_width(hint_, UI_CONTENT_WIDTH - 2 * UI_MARGIN_X);
        lv_obj_set_height(hint_, UI_PROJECT_FILE_INPUT_Y - UI_PADDING_SMALL);
        lv_label_set_long_mode(hint_, LV_LABEL_LONG_DOT);
        if (copy_) {
            field_ = lv_label_create(root_);
            ui_theme_apply_label_style(field_, false);
            lv_obj_set_pos(field_, UI_MARGIN_X, UI_PROJECT_FILE_INPUT_Y);
            lv_obj_set_size(field_, UI_CONTENT_WIDTH - 2 * UI_MARGIN_X, UI_PROJECT_FILE_INPUT_H);
            lv_label_set_text(field_, "New sample name (without .wav)");
            lv_label_set_long_mode(field_, LV_LABEL_LONG_DOT);
            lv_obj_set_style_bg_color(field_, UI_COLOR_CARD, 0);
            lv_obj_set_style_bg_opa(field_, LV_OPA_COVER, 0);
            lv_obj_set_style_text_color(field_, UI_COLOR_FG, 0);
            lv_obj_set_style_text_font(field_, UI_FONT_BODY, 0);
            lv_obj_set_style_pad_hor(field_, 12, 0);
            lv_obj_set_style_pad_ver(
                field_, (UI_PROJECT_FILE_INPUT_H - lv_font_get_line_height(UI_FONT_BODY)) / 2, 0);
            lv_obj_add_flag(field_, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(
                field_,
                [](lv_event_t* e) {
                    auto* self = static_cast<SampleFilePage*>(lv_event_get_user_data(e));
                    self->row_ = 0;
                    if (self->ready())
                        self->openNameSheet();
                },
                LV_EVENT_CLICKED,
                this);
        }
        if (copy_) {
            // The options are rows under the name: the left encoder chooses the row, the
            // right one (or a tap, or a push) changes it. The name row opens its sheet.
            rows_[0] = field_;
            for (unsigned i = 1; i < kRows; ++i) {
                rows_[i] = lv_label_create(root_);
                lv_obj_set_pos(rows_[i], UI_MARGIN_X, UI_PROJECT_FILE_INPUT_Y + int(i) * kRowPitch);
                lv_obj_set_size(
                    rows_[i], UI_CONTENT_WIDTH - 2 * UI_MARGIN_X, UI_PROJECT_FILE_INPUT_H);
                lv_label_set_long_mode(rows_[i], LV_LABEL_LONG_DOT);
                lv_obj_set_style_bg_color(rows_[i], UI_COLOR_CARD, 0);
                lv_obj_set_style_bg_opa(rows_[i], LV_OPA_COVER, 0);
                lv_obj_set_style_text_color(rows_[i], UI_COLOR_FG, 0);
                lv_obj_set_style_text_font(rows_[i], UI_FONT_BODY, 0);
                lv_obj_set_style_pad_hor(rows_[i], 12, 0);
                lv_obj_set_style_pad_ver(
                    rows_[i],
                    (UI_PROJECT_FILE_INPUT_H - lv_font_get_line_height(UI_FONT_BODY)) / 2,
                    0);
                lv_obj_add_flag(rows_[i], LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_user_data(rows_[i], reinterpret_cast<void*>(static_cast<intptr_t>(i)));
                lv_obj_add_event_cb(
                    rows_[i],
                    [](lv_event_t* e) {
                        auto* self = static_cast<SampleFilePage*>(lv_event_get_user_data(e));
                        const auto row = static_cast<unsigned>(reinterpret_cast<intptr_t>(
                            lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(e)))));
                        self->row_ = static_cast<uint8_t>(row);
                        self->change(1);
                    },
                    LV_EVENT_CLICKED,
                    this);
            }
            for (auto* row: rows_) {
                lv_obj_set_style_border_color(row, UI_COLOR_ACCENT, 0);
                lv_obj_set_style_border_width(row, 0, 0);
            }
        }
        std::snprintf(message_,
                      sizeof(message_),
                      "%s",
                      copy_
                          ? "Copy the complete WAV and its edits to a new name in the same folder."
                          : "Save sample-wide defaults: trim, loop, gain, fades and channels. "
                            "Saved Projects keep their own edits.");
        alive_ = inter_mcu_backend_link_alive();
        read();
        timer_ = lv_timer_create(
            [](lv_timer_t* t) {
                static_cast<SampleFilePage*>(lv_timer_get_user_data(t))->service();
            },
            100,
            this);
        render();
    }
    void onExit() override {
        if (timer_)
            lv_timer_delete(timer_);
        timer_ = nullptr;
        nameSheetClose(sheet_);
        if (root_)
            lv_obj_delete(root_);
        root_ = field_ = hint_ = nullptr;
        rows_ = {};
        valid_ = false;
        pending_ = 0;
    }
    // The encoders choose and change the options, so the keys are only actions: Review copy (1,
    // the next step of the copy workflow, live once this copy has saved), Cancel job (4,
    // while one runs) and the commit (5: Save edits, Save copy or Render loop). Shift is empty.
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        if (sheet_.open()) {
            keys[0] = {"Cancel", [this] { nameSheetCancel(sheet_); }};
            keys[5] = {"Confirm",
                       [this] { nameSheetConfirm(sheet_); },
                       true,
                       "",
                       false,
                       SoftkeyRole::Primary};
            return keys;
        }
        if (copy_)
            keys[1] = {"Review copy",
                       [this] {
                           if (ready() && review_path_[0])
                               UINavigator::instance().push(
                                   createSampleRenderPage(sample_id_, review_path_));
                       },
                       ready() && review_path_[0],
                       "Save a copy successfully first"};
        if (pending_)
            keys[4] = {cancel_requested_ ? "Cancelling..." : "Cancel job",
                       [this] { cancel(); },
                       alive_ && status_.busy && status_.active_request_id == pending_ &&
                           !cancel_requested_,
                       "Waiting for active job status"};
        keys[5] = {!copy_                  ? "Save edits"
                   : range_ == Range::Loop ? "Render loop"
                                           : "Save copy",
                   [this] { save(); },
                   ready(),
                   "Waiting for file status",
                   false,
                   SoftkeyRole::Primary};
        return keys;
    }
    void onInput(const InputEvent& e) override {
        if (!copy_ || sheet_.open())
            return;
        if (e.type == InputType::EncoderLeft || e.type == InputType::EncoderRight) {
            row_ = static_cast<uint8_t>(
                std::clamp(int(row_) + (e.steps() > 0 ? 1 : -1), 0, int(kRows) - 1));
            render();
        } else if (e.isNavBTurn()) {
            if (row_ > 0)
                change(e.steps() > 0 ? 1 : -1);
        } else if (e.isPush()) {
            change(1);
        }
    }
    size_t consoleState(char* out, size_t cap, size_t len) override {
        if (len >= cap)
            return len;
        const int n = std::snprintf(
            out + len,
            cap - len,
            " samplefileid=%u fileready=%u filebusy=%u fileprogress=%u filepending=%lu "
            "fileerror=%u filecompleted=%lu filerange=%u",
            sample_id_,
            ready(),
            status_.busy,
            status_.progress,
            static_cast<unsigned long>(pending_),
            status_.error,
            static_cast<unsigned long>(status_.completed_request_id),
            static_cast<unsigned>(range_));
        return n > 0 ? len + static_cast<size_t>(n) : len;
    }
    bool consoleCommand(const char* args, char* reply, size_t cap) override {
        if (copy_ && field_ && !std::strncmp(args, "NAME ", 5)) {
            if (sheet_.open())
                lv_textarea_set_text(sheet_.input, args + 5);
            else {
                std::snprintf(field_text_, sizeof(field_text_), "%s", args + 5);
                render();
            }
        } else if (!std::strcmp(args, "SAVE")) {
            save();
        } else
            return false;
        std::snprintf(reply, cap, "ok");
        return true;
    }

   private:
    static constexpr unsigned kRows = 5;  // name, range, level, fades, reverse
    static constexpr int kRowPitch = UI_PROJECT_FILE_INPUT_H + 10;
    enum class Range { All, Trim, Loop };
    /// Change the focused row: the name row opens its sheet, an option moves `direction`.
    void change(int direction) {
        if (!copy_ || sheet_.open())
            return;
        if (row_ == 0) {
            if (ready())
                openNameSheet();
            return;
        }
        if (row_ == 1) {
            if (!ready())
                return;
            range_ = static_cast<Range>((static_cast<unsigned>(range_) + 3u + direction) % 3u);
            if (range_ == Range::Loop) {
                level_mode_ = 0;
                reverse_ = render_fades_ = false;
            }
            std::snprintf(message_,
                          sizeof(message_),
                          "%s",
                          range_ == Range::Loop
                              ? "Render the repeating loop as PCM16, including its "
                                "crossfade. Omit attack/release; keep gain and channels."
                          : range_ == Range::Trim ? "Render only START to END into the new WAV."
                                                  : "Copy the complete WAV and its edits.");
        } else {
            if (!optionsReady())
                return;
            if (row_ == 2) {
                level_mode_ = static_cast<uint8_t>((level_mode_ + 3 + direction) % 3);
                std::snprintf(message_,
                              sizeof(message_),
                              "%s",
                              level_mode_ == 0   ? "Keep gain as non-destructive metadata."
                              : level_mode_ == 1 ? "Print saved gain into PCM16."
                                                 : "Normalize PCM16 peak to full scale.");
            } else if (row_ == 3) {
                render_fades_ = !render_fades_;
                std::snprintf(message_,
                              sizeof(message_),
                              "%s",
                              render_fades_ ? "Print saved fades into PCM16; clear fade metadata."
                                            : "Keep fades as non-destructive metadata.");
            } else {
                reverse_ = !reverse_;
                std::snprintf(
                    message_,
                    sizeof(message_),
                    "%s",
                    reverse_ ? "Reverse frames in the new WAV." : "Keep the original frame order.");
            }
        }
        render();
        UINavigator::instance().refreshSoftkeys();
    }
    void renderRows() {
        if (!copy_ || !rows_[1])
            return;
        const bool loop = range_ == Range::Loop;
        char text[96];
        const char* shown[kRows - 1] = {range_ == Range::All    ? "All"
                                        : range_ == Range::Trim ? "Trim"
                                                                : "Loop",
                                        loop || level_mode_ == 0 ? "Keep gain"
                                        : level_mode_ == 1       ? "Print gain"
                                                                 : "Normalize",
                                        loop            ? "Clear fades"
                                        : render_fades_ ? "Print fades"
                                                        : "Keep fades",
                                        reverse_ && !loop ? "On" : "Off"};
        const char* names[kRows - 1] = {"Range", "Level", "Fades", "Reverse"};
        for (unsigned i = 1; i < kRows; ++i) {
            std::snprintf(text, sizeof(text), "%s:  %s", names[i - 1], shown[i - 1]);
            if (std::strcmp(lv_label_get_text(rows_[i]), text))
                lv_label_set_text(rows_[i], text);
            lv_obj_set_style_text_color(rows_[i], i > 1 && loop ? UI_COLOR_DIM : UI_COLOR_FG, 0);
        }
        for (unsigned i = 0; i < kRows; ++i) {
            const int width = i == row_ ? 3 : 0;
            if (lv_obj_get_style_border_width(rows_[i], LV_PART_MAIN) != width)
                lv_obj_set_style_border_width(rows_[i], width, 0);
        }
    }
    bool optionsReady() const { return ready() && range_ != Range::Loop; }
    const char* optionsWhy() const {
        return range_ == Range::Loop ? "Loop render uses its own range and crossfade settings"
                                     : "Waiting for file status";
    }
    bool ready() const {
        return alive_ && valid_ && !pending_ && !status_.busy &&
               uint32_t(lv_tick_get() - received_) < 1500;
    }
    void read() {
        if (!alive_)
            return;
        SampleFileOpMessage request;
        request.request_id = read_id_ = nextId();
        requested_ = lv_tick_get();
        inter_mcu_send_sample_file_op(request);
    }
    void openNameSheet() {
        if (sheet_.open())
            return;
        NameSheetConfig cfg;
        cfg.initial = field_text_;
        cfg.placeholder = "New sample name (without .wav)";
        cfg.accepted = kNameSheetFileChars;
        cfg.max_len = sizeof(field_text_) - 1;
        sheet_ = nameSheetOpen(
            root_,
            cfg,
            [this](const char* confirmed_text) {
                std::snprintf(field_text_, sizeof(field_text_), "%s", confirmed_text);
                nameSheetClose(sheet_);
                render();
                UINavigator::instance().refreshSoftkeys();
            },
            [this] {
                nameSheetClose(sheet_);
                UINavigator::instance().refreshSoftkeys();
            });
        render();
        UINavigator::instance().refreshSoftkeys();
    }
    void save() {
        if (!ready())
            return;
        SampleFileOpMessage request;
        request.request_id = nextId();
        request.sample_id = sample_id_;
        const bool render_trim = range_ == Range::Trim;
        const bool normalize = level_mode_ == 2;
        request.op = !copy_                            ? SAMPLE_FILE_SAVE
                     : range_ == Range::Loop           ? SAMPLE_FILE_RENDER_LOOP
                     : render_trim && normalize        ? SAMPLE_FILE_RENDER_TRIM_NORMALIZE
                     : render_trim && level_mode_ == 1 ? SAMPLE_FILE_RENDER_TRIM_GAIN
                     : render_trim                     ? SAMPLE_FILE_RENDER_TRIM
                     : normalize                       ? SAMPLE_FILE_RENDER_NORMALIZE
                     : level_mode_ == 1                ? SAMPLE_FILE_RENDER_GAIN
                                                       : SAMPLE_FILE_COPY;
        if (copy_ && range_ != Range::Loop && render_fades_)
            request.reserved = SAMPLE_FILE_FLAG_PRINT_FADES;
        if (copy_ && range_ != Range::Loop && reverse_)
            request.reserved |= SAMPLE_FILE_FLAG_REVERSE;
        if (copy_)
            std::snprintf(request.name, sizeof(request.name), "%s", field_text_);
        if (inter_mcu_send_sample_file_op(request) != ESP_OK) {
            std::snprintf(message_, sizeof(message_), "Could not send save request.");
        } else {
            review_path_[0] = 0;
            pending_ = request.request_id;
            std::snprintf(message_, sizeof(message_), "Saving...");
            read();
        }
        render();
        keys_ready_ = ready();
        UINavigator::instance().refreshSoftkeys();
    }
    void cancel() {
        if (!pending_ || !alive_ || cancel_requested_ || status_.active_request_id != pending_)
            return;
        SampleFileOpMessage request;
        request.request_id = pending_;
        request.sample_id = sample_id_;
        request.op = SAMPLE_FILE_CANCEL;
        if (inter_mcu_send_sample_file_op(request) == ESP_OK) {
            cancel_requested_ = true;
            std::snprintf(message_, sizeof(message_), "Cancelling...");
        } else
            std::snprintf(message_, sizeof(message_), "Could not send cancel. Check job status.");
        render();
        UINavigator::instance().refreshSoftkeys();
    }
    void service() {
        const bool alive = inter_mcu_backend_link_alive();
        if (alive != alive_) {
            alive_ = alive;
            valid_ = false;
            if (!alive) {
                review_path_[0] = 0;
                std::snprintf(message_,
                              sizeof(message_),
                              "Disconnected. Save outcome is unconfirmed; it will not be retried "
                              "automatically.");
            }
            if (alive)
                read();
        }
        SampleFileStatusMessage received;
        if (alive_ && inter_mcu_get_sample_file_status(&received) &&
            received.request_id == read_id_ && received.request_id != seen_ &&
            IsValidSampleFileStatus(received)) {
            seen_ = received.request_id;
            status_ = received;
            received_ = lv_tick_get();
            valid_ = true;
            if (pending_ && received.completed_request_id == pending_) {
                pending_ = 0;
                cancel_requested_ = false;
                if (received.error == SAMPLE_FILE_OK) {
                    if (copy_)
                        detail::CopyWireString(review_path_, sizeof(review_path_), received.path);
                    std::snprintf(message_,
                                  sizeof(message_),
                                  "Saved: %s%s",
                                  received.path,
                                  copy_ ? ". Review copy is on the keys." : "");
                } else
                    std::snprintf(message_, sizeof(message_), "%s", errorText(received.error));
            } else if (received.busy && !cancel_requested_ &&
                       (!pending_ || received.active_request_id == pending_)) {
                std::snprintf(message_, sizeof(message_), "Saving... %u%%", received.progress);
            }
        }
        if (alive_ && uint32_t(lv_tick_get() - requested_) >= 300)
            read();
        render();
        const bool enabled = ready();
        const bool can_cancel = pending_ && alive_ && status_.busy &&
                                status_.active_request_id == pending_ && !cancel_requested_;
        if (enabled != keys_ready_ || can_cancel != cancel_ready_) {
            keys_ready_ = enabled;
            cancel_ready_ = can_cancel;
            UINavigator::instance().refreshSoftkeys();
        }
    }
    void render() {
        UINavigator::instance().refreshContext();
        if (hint_ && std::strcmp(lv_label_get_text(hint_), message_))
            lv_label_set_text(hint_, message_);
        renderRows();
        if (field_) {
            const char* shown = field_text_[0] ? field_text_ : "New sample name (without .wav)";
            if (std::strcmp(lv_label_get_text(field_), shown))
                lv_label_set_text(field_, shown);
        }
    }
    uint16_t sample_id_;
    bool copy_, render_fades_ = false, reverse_ = false;
    Range range_ = Range::All;
    uint8_t level_mode_ = 0;
    bool alive_ = false, valid_ = false, keys_ready_ = false, cancel_ready_ = false;
    bool cancel_requested_ = false;
    lv_obj_t* hint_ = nullptr;
    lv_obj_t* field_ = nullptr;
    std::array<lv_obj_t*, kRows> rows_{};
    uint8_t row_ = 0;
    lv_timer_t* timer_ = nullptr;
    NameSheet sheet_;
    char field_text_[FILE_NAME_MAX]{};
    char review_path_[BROWSE_PATH_MAX]{};
    uint32_t pending_ = 0, read_id_ = 0, requested_ = 0, received_ = 0, seen_ = 0;
    SampleFileStatusMessage status_;
    char message_[BROWSE_PATH_MAX + 80]{};
    mutable char context_[96]{};
};
}  // namespace
std::shared_ptr<UIPage> createSampleFilePage(uint16_t sample_id, bool copy) {
    return std::make_shared<SampleFilePage>(sample_id, copy);
}
}  // namespace wavex_ui
