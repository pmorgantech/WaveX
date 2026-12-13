#include "ui/ui_sample_process_page.h"

#include <esp_random.h>

#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_sample.h"
#include "ui/sample_process_model.h"
#include "ui/ui_navigator.h"
#include "ui/ui_sample_edit_page.h"
#include "ui_name_sheet.h"
#include "ui_theme.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
namespace wavex_ui {
namespace {
using namespace WaveX::Protocol;
// The operation list, in display order. A row with a group starts a section;
// the list's selection never lands on a header.
struct Entry {
    uint8_t op;
    const char* group;  // non-null on a section's first row
    const char* label;  // the row text within its section
};
constexpr Entry kEntries[] = {
    {SAMPLE_PROCESS_NORMALIZE, "EDIT", "Normalize"},
    {SAMPLE_PROCESS_REVERSE, nullptr, "Reverse"},
    {SAMPLE_PROCESS_TRIM, nullptr, "Trim"},
    {SAMPLE_PROCESS_GAIN, nullptr, "Print gain"},
    {SAMPLE_PROCESS_FADES, nullptr, "Print fades"},
    {SAMPLE_PROCESS_MIRAGE, "ENSONIQ MIRAGE", "29.4 kHz / 8-bit linear"},
    {SAMPLE_PROCESS_EII, "E-MU EMULATOR II", "27.778 kHz / DPCM"},
    {SAMPLE_PROCESS_EMAX_10K, "E-MU EMAX", "10 kHz / log-DPCM"},
    {SAMPLE_PROCESS_EMAX_15K, nullptr, "15.625 kHz / log-DPCM"},
    {SAMPLE_PROCESS_EMAX_20K, nullptr, "20 kHz / log-DPCM"},
    {SAMPLE_PROCESS_EMAX, nullptr, "27.778 kHz / log-DPCM"},
    {SAMPLE_PROCESS_EMAX_31K, nullptr, "31.25 kHz / log-DPCM"},
    {SAMPLE_PROCESS_EMAX_42K, nullptr, "41.667 kHz / log-DPCM"},
    {SAMPLE_PROCESS_DSS1_48K, "KORG DSS-1", "48 kHz / 12-bit"},
    {SAMPLE_PROCESS_DSS1, nullptr, "32 kHz / 12-bit"},
    {SAMPLE_PROCESS_DSS1_24K, nullptr, "24 kHz / 12-bit"},
    {SAMPLE_PROCESS_DSS1_16K, nullptr, "16 kHz / 12-bit"},
    {SAMPLE_PROCESS_DSS1_10, nullptr, "32 kHz / DAC 10-bit"},
    {SAMPLE_PROCESS_DSS1_8, nullptr, "32 kHz / DAC 8-bit"},
    {SAMPLE_PROCESS_DSS1_7, nullptr, "32 kHz / DAC 7-bit"},
    {SAMPLE_PROCESS_DSS1_6, nullptr, "32 kHz / DAC 6-bit"},
};
constexpr int kEntryCount = sizeof(kEntries) / sizeof(kEntries[0]);
int entryOf(uint8_t op) {
    for (int i = 0; i < kEntryCount; ++i)
        if (kEntries[i].op == op)
            return i;
    return 0;
}
bool isEmax(uint8_t op) {
    return op == SAMPLE_PROCESS_EMAX ||
           (op >= SAMPLE_PROCESS_EMAX_10K && op <= SAMPLE_PROCESS_EMAX_42K);
}
uint32_t nextId() {
    static uint32_t id = esp_random();
    if (!++id)
        ++id;
    return id;
}
const char* operation(uint8_t op) {
    switch (op) {
        case SAMPLE_PROCESS_NORMALIZE:
            return "Normalize";
        case SAMPLE_PROCESS_REVERSE:
            return "Reverse";
        case SAMPLE_PROCESS_TRIM:
            return "Trim";
        case SAMPLE_PROCESS_GAIN:
            return "Print gain";
        case SAMPLE_PROCESS_FADES:
            return "Print fades";
        case SAMPLE_PROCESS_EII:
            return "EII prep";
        case SAMPLE_PROCESS_EMAX_10K:
            return "Emax-inspired: 10 kHz / log-DPCM";
        case SAMPLE_PROCESS_EMAX_15K:
            return "Emax-inspired: 15.625 kHz / log-DPCM";
        case SAMPLE_PROCESS_EMAX_20K:
            return "Emax-inspired: 20 kHz / log-DPCM";
        case SAMPLE_PROCESS_EMAX:
            return "Emax-inspired: 27.778 kHz / log-DPCM";
        case SAMPLE_PROCESS_EMAX_31K:
            return "Emax-inspired: 31.25 kHz / log-DPCM";
        case SAMPLE_PROCESS_EMAX_42K:
            return "Emax-inspired: 41.667 kHz / log-DPCM";
        case SAMPLE_PROCESS_DSS1_48K:
            return "DSS-1-inspired: 48 kHz / 12-bit linear";
        case SAMPLE_PROCESS_DSS1:
            return "DSS-1-inspired: 32 kHz / 12-bit linear";
        case SAMPLE_PROCESS_DSS1_24K:
            return "DSS-1-inspired: 24 kHz / 12-bit linear";
        case SAMPLE_PROCESS_DSS1_16K:
            return "DSS-1-inspired: 16 kHz / 12-bit linear";
        case SAMPLE_PROCESS_DSS1_10:
            return "DSS-1-inspired: 32 kHz / DAC 10-bit";
        case SAMPLE_PROCESS_DSS1_8:
            return "DSS-1-inspired: 32 kHz / DAC 8-bit";
        case SAMPLE_PROCESS_DSS1_7:
            return "DSS-1-inspired: 32 kHz / DAC 7-bit";
        case SAMPLE_PROCESS_DSS1_6:
            return "DSS-1-inspired: 32 kHz / DAC 6-bit";
        case SAMPLE_PROCESS_MIRAGE:
            return "Mirage-inspired: 29.4 kHz / 8-bit linear";
        default:
            return "Process";
    }
}
// What the selected operation does, and which Osc playback completes it.
const char* detail(uint8_t op) {
    switch (op) {
        case SAMPLE_PROCESS_MIRAGE:
            return "Capture approximation; preserves level, so normalize separately.\n"
                   "Pair with Osc > Use Mirage for its playback.";
        case SAMPLE_PROCESS_EII:
            return "Capture approximation with peak normalization.\n"
                   "Pair with Osc > Use EII for its playback.";
        default:
            break;
    }
    if (isEmax(op))
        return "Capture approximation with peak normalization.\n"
               "There is no Emax playback mode: use Interp or Held.";
    if (IsSampleProcessCapture(op))
        return "Capture approximation; preserves level, so normalize separately.\n"
               "Pair with Osc > Use DSS-1 for its playback.";
    return "Edits a copy of this zone's sample. The original stays in RAM.";
}
const char* error(uint8_t code) {
    switch (code) {
        case SAMPLE_PROCESS_OK:
            return "Ready. Play the keyboard to hear the current sound.";
        case SAMPLE_PROCESS_BUSY:
            return "Another operation is running.";
        case SAMPLE_PROCESS_STALE:
            return "The sound changed. Read the current state and try again.";
        case SAMPLE_PROCESS_NO_MEMORY:
            return "Not enough sample RAM. Current sound and Undo are retained.";
        case SAMPLE_PROCESS_INVALID:
            return "Unsupported sample, fade/crossfade combination, or save name.";
        case SAMPLE_PROCESS_CANCELLED:
            return "Cancelled. Current sound and Undo are retained.";
        case SAMPLE_PROCESS_EXISTS:
            return "Save name already exists. Choose a different name.";
        default:
            return "Save failed. The edited sample is still available in RAM.";
    }
}
uint8_t s_process_zone = 0;  // the zone Sample -> Process acts on (set by the Voice maps)

class SampleProcessPage : public UIPage {
   public:
    SampleProcessPage(uint8_t voice, uint32_t voice_id, uint8_t zone) {
        address_.voice = voice;
        address_.voice_id = voice_id;
        address_.zone = zone;
    }
    // Sample -> Process: acts on the cursor Voice and the zone last chosen on its map.
    SampleProcessPage() : follow_cursor_(true) { bindCursor(); }
    const char* name() const override { return "Process sample"; }
    void onTrackChanged() override {
        if (!follow_cursor_ || !root_)
            return;
        const CursorObject& voice = getCurrentVoice();
        if (voice.slot == address_.voice && voice.id == address_.voice_id)
            return;
        bindCursor();
        valid_ = false;
        status_ = SampleProcessStatusMessage{};
        accepted_read_id_ = 0;
        if (has_voice_)
            read();
        render();
        UINavigator::instance().refreshSoftkeys();
    }
    void onEnter(lv_obj_t* parent) override {
        if (follow_cursor_)
            bindCursor();
        build(parent);
        valid_ = false;
        if (has_voice_)
            read();
        timer_ = lv_timer_create(
            [](lv_timer_t* t) {
                static_cast<SampleProcessPage*>(lv_timer_get_user_data(t))->service();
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
        root_ = list_ = title_ = detail_ = state_ = memory_ = progress_ = bar_ = percent_ =
            spinner_ = nullptr;
        rows_.fill(nullptr);
        valid_ = false;
    }
    // The encoder walks the list; its click (or Select) runs the selection.
    void onInput(const InputEvent& e) override {
        if (sheet_.open())
            return;
        const bool encoder = e.type == InputType::EncoderLeft ||
                             e.type == InputType::EncoderRight || e.type == InputType::EncoderUp ||
                             e.type == InputType::EncoderDown;
        if (encoder)
            select(entry_ + (e.steps() > 0 ? 1 : -1));
        else if ((e.type == InputType::EncoderClick || e.type == InputType::ButtonPress) && ready())
            send(op_);
    }
    const char* contextLine() const override {
        static char line[32];
        if (!has_voice_)
            return nullptr;
        std::snprintf(line,
                      sizeof(line),
                      "Voice %u / Zone %u",
                      static_cast<unsigned>(address_.voice + 1),
                      static_cast<unsigned>(address_.zone + 1));
        return line;
    }
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        if (sheet_.open()) {
            keys[0] = {"Cancel", [this] { nameSheetCancel(sheet_); }};
            keys[5] = {"Confirm", [this] { nameSheetConfirm(sheet_); }};
            return keys;
        }
        // Slot-0 toggle: the label names the version a press binds.
        keys[0] = {status_.ab == SAMPLE_PROCESS_AB_PROCESSED ? "Hear original" : "Hear processed",
                   [this] { send(SAMPLE_PROCESS_SWAP); },
                   ready() && status_.ab != SAMPLE_PROCESS_AB_NONE,
                   "Process first"};
        // The list picks the operation, so slots 1-2 stay free.
        keys[3] = {status_.busy ? "Cancel process" : "Process",
                   [this] { send(status_.busy ? SAMPLE_PROCESS_CANCEL : op_); },
                   fresh() && (status_.busy || ready()),
                   "Waiting for backend"};
        if (!status_.busy)
            keys[3].role = SoftkeyRole::Primary;
        keys[4] = {"Undo",
                   [this] { send(SAMPLE_PROCESS_UNDO); },
                   ready() && status_.undo,
                   "No Undo for this zone"};
        keys[5] = {"Save sample...",
                   [this] { saveName(); },
                   ready() && status_.unsaved,
                   "Already saved / waiting"};
        return keys;
    }
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override {
        auto keys = getSoftkeys();
        if (!sheet_.open())
            keys[1] = {"Waveform",
                       [this] {
                           setCurrentSampleId(status_.sample_id);
                           UINavigator::instance().openModeTab(UiMode::Sample,
                                                               modetab::kSampleEdit);
                       },
                       ready(),
                       "Waiting / processing"};
        return keys;
    }
    size_t consoleState(char* out, size_t cap, size_t len) override {
        if (len < cap) {
            const int n = std::snprintf(out + len,
                                        cap - len,
                                        " processop=%u processsample=%u processbusy=%u "
                                        "processundo=%u processdirty=%u processerror=%u "
                                        "processab=%u",
                                        op_,
                                        status_.sample_id,
                                        status_.busy,
                                        status_.undo,
                                        status_.unsaved,
                                        status_.error,
                                        status_.ab);
            if (n > 0)
                len += static_cast<size_t>(n);
        }
        return len;
    }
    bool consoleCommand(const char* args, char* out, size_t cap) override {
        unsigned op = 0;
        if (std::sscanf(args, "PROCESS %u", &op) == 1 && op <= UINT8_MAX &&
            IsSampleProcessRender(static_cast<uint8_t>(op))) {
            select(entryOf(static_cast<uint8_t>(op)));
            send(op_);
        } else if (!std::strcmp(args, "UNDO"))
            send(SAMPLE_PROCESS_UNDO);
        else if (!std::strcmp(args, "AB"))
            send(SAMPLE_PROCESS_SWAP);
        else if (!std::strncmp(args, "SAVE ", 5))
            send(SAMPLE_PROCESS_SAVE, args + 5);
        else
            return false;
        std::snprintf(out, cap, "ok");
        return true;
    }

   private:
    bool fresh() const {
        return valid_ && inter_mcu_backend_link_alive() &&
               uint32_t(lv_tick_get() - received_) < 1500;
    }
    bool ready() const {
        return fresh() && status_.sample_id && !status_.busy && !mutation_.Pending();
    }
    void read() {
        auto r = address_;
        r.request_id = read_id_ = nextId();
        r.op = SAMPLE_PROCESS_GET;
        inter_mcu_send_sample_process_op(r);
        requested_ = lv_tick_get();
    }
    void send(uint8_t op, const char* name = "") {
        if (op == SAMPLE_PROCESS_CANCEL ? !fresh() : !ready())
            return;
        auto r = address_;
        r.op = op;
        r.sample_id = status_.sample_id;
        r.revision = status_.revision;
        r.request_id = op == SAMPLE_PROCESS_CANCEL ? status_.active_request_id : nextId();
        detail::CopyWireString(r.name, sizeof(r.name), name);
        if (inter_mcu_send_sample_process_op(r) == ESP_OK) {
            if (op != SAMPLE_PROCESS_CANCEL) {
                mutation_.Sent(r, lv_tick_get());
                running_op_ = op;
            }
            read();
        }
        render();
    }
    void bindCursor() {
        const CursorObject& voice = getCurrentVoice();
        has_voice_ = voice.valid();
        address_.voice = has_voice_ ? voice.slot : 0;
        address_.voice_id = has_voice_ ? voice.id : 0;
        address_.zone = s_process_zone;
    }
    void service() {
        if (!has_voice_) {
            render();
            return;
        }
        const uint32_t now = lv_tick_get();
        mutation_.Check(now);
        SampleProcessStatusMessage s;
        if (!inter_mcu_backend_link_alive()) {
            valid_ = false;
            render();
            return;
        }
        if (inter_mcu_get_sample_process_status(&s) && s.request_id == read_id_ &&
            s.request_id != accepted_read_id_ && s.voice == address_.voice &&
            s.voice_id == address_.voice_id && s.zone == address_.zone) {
            accepted_read_id_ = s.request_id;
            mutation_.Observe(s, now, requested_);
            status_ = s;
            valid_ = true;
            received_ = lv_tick_get();
            if (!s.busy && s.sample_id)
                setCurrentSampleId(s.sample_id);
        }
        if (uint32_t(lv_tick_get() - requested_) >= 300)
            read();
        render();
    }
    // Two columns: the scrolling operation list, and the selection's detail
    // with the job's progress. Built once; render() only updates text.
    void build(lv_obj_t* parent) {
        constexpr int32_t kListW = 520, kHintH = 34;
        constexpr int32_t kBodyH = UI_CONTENT_HEIGHT - 2 * UI_PAGE_PAD - kHintH;
        root_ = lv_obj_create(parent);
        ui_theme_apply_container_style(root_, false);
        lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
        lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

        list_ = lv_obj_create(root_);
        ui_theme_apply_container_style(list_, true);
        lv_obj_set_pos(list_, UI_PAGE_PAD, UI_PAGE_PAD);
        lv_obj_set_size(list_, kListW, kBodyH);
        lv_obj_set_style_pad_all(list_, 8, LV_PART_MAIN);
        lv_obj_set_style_pad_row(list_, 4, LV_PART_MAIN);
        lv_obj_set_flex_flow(list_, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_scroll_dir(list_, LV_DIR_VER);
        for (int i = 0; i < kEntryCount; ++i) {
            if (kEntries[i].group) {
                lv_obj_t* header = lv_label_create(list_);
                lv_label_set_text(header, kEntries[i].group);
                lv_obj_set_style_text_font(header, UI_FONT_LABEL, LV_PART_MAIN);
                lv_obj_set_style_text_color(header, UI_COLOR_DIM, LV_PART_MAIN);
                lv_obj_set_style_pad_top(header, i ? 12 : 2, LV_PART_MAIN);
            }
            lv_obj_t* row = lv_obj_create(list_);
            lv_obj_set_size(row, lv_pct(100), 64);
            lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_style_radius(row, 8, LV_PART_MAIN);
            lv_obj_set_style_border_width(row, 1, LV_PART_MAIN);
            lv_obj_set_style_border_color(row, UI_COLOR_LINE, LV_PART_MAIN);
            lv_obj_set_user_data(row, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
            lv_obj_add_event_cb(
                row,
                [](lv_event_t* e) {
                    auto* page = static_cast<SampleProcessPage*>(lv_event_get_user_data(e));
                    auto* target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
                    page->select(
                        static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(target))));
                },
                LV_EVENT_CLICKED,
                this);
            lv_obj_t* text = lv_label_create(row);
            lv_label_set_text(text, kEntries[i].label);
            lv_obj_set_style_text_font(text, UI_FONT_BODY, LV_PART_MAIN);
            lv_obj_align(text, LV_ALIGN_LEFT_MID, 8, 0);
            rows_[static_cast<size_t>(i)] = row;
            paintRow(i, false);
        }

        const int32_t x = UI_PAGE_PAD * 2 + kListW, w = UI_CONTENT_WIDTH - x - UI_PAGE_PAD;
        const auto text = [&](const lv_font_t* font, lv_color_t color, int32_t y) {
            lv_obj_t* label = lv_label_create(root_);
            lv_obj_set_style_text_font(label, font, LV_PART_MAIN);
            lv_obj_set_style_text_color(label, color, LV_PART_MAIN);
            lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
            lv_obj_set_width(label, w);
            lv_obj_set_pos(label, x, y);
            lv_label_set_text(label, "");
            return label;
        };
        title_ = text(UI_FONT_HEADING, UI_COLOR_FG, UI_PAGE_PAD + 4);
        detail_ = text(UI_FONT_BODY, UI_COLOR_DIM, UI_PAGE_PAD + 56);
        state_ = text(UI_FONT_BODY, UI_COLOR_FG, UI_PAGE_PAD + 176);

        // Progress: a spinner says the job is alive even before its first
        // percentage arrives; the bar and figure follow the Daisy's report.
        progress_ = lv_obj_create(root_);
        ui_theme_apply_container_style(progress_, false);
        lv_obj_remove_flag(progress_, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(progress_, x, UI_PAGE_PAD + 290);
        lv_obj_set_size(progress_, w, 64);
        spinner_ = lv_spinner_create(progress_);
        lv_obj_set_size(spinner_, 48, 48);
        lv_obj_align(spinner_, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_set_style_arc_color(spinner_, UI_COLOR_ACCENT, LV_PART_INDICATOR);
        lv_obj_set_style_arc_width(spinner_, 5, LV_PART_INDICATOR);
        lv_obj_set_style_arc_width(spinner_, 5, LV_PART_MAIN);
        bar_ = lv_bar_create(progress_);
        lv_bar_set_range(bar_, 0, 100);
        lv_obj_set_size(bar_, w - 64 - 112, 16);
        lv_obj_align(bar_, LV_ALIGN_LEFT_MID, 64, 0);
        // The track must read against the page: an opaque line-coloured well.
        lv_obj_set_style_bg_color(bar_, UI_COLOR_LINE, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(bar_, UI_COLOR_ACCENT, LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, LV_PART_INDICATOR);
        lv_obj_remove_flag(bar_, LV_OBJ_FLAG_CLICKABLE);
        percent_ = lv_label_create(progress_);
        lv_obj_set_style_text_font(percent_, UI_FONT_MONO_VALUE, LV_PART_MAIN);
        lv_obj_set_style_text_color(percent_, UI_COLOR_FG, LV_PART_MAIN);
        lv_obj_align_to(percent_, bar_, LV_ALIGN_OUT_RIGHT_MID, 16, 0);
        lv_label_set_text(percent_, "");
        lv_obj_add_flag(progress_, LV_OBJ_FLAG_HIDDEN);

        memory_ = text(UI_FONT_BODY, UI_COLOR_WARN, UI_PAGE_PAD + 370);

        lv_obj_t* hint = lv_label_create(root_);
        lv_obj_set_style_text_font(hint, UI_FONT_SMALL, LV_PART_MAIN);
        lv_obj_set_style_text_color(hint, UI_COLOR_DIM, LV_PART_MAIN);
        lv_obj_set_pos(hint, UI_PAGE_PAD, UI_CONTENT_HEIGHT - UI_PAGE_PAD - kHintH + 8);
        lv_label_set_text(hint,
                          "Turn or tap to choose; click or Process makes a copy. Hear original / "
                          "Hear processed compare; Undo drops the copy.");
        select(entry_);
    }
    void paintRow(int i, bool selected) {
        lv_obj_t* row = rows_[static_cast<size_t>(i)];
        if (!row)
            return;
        lv_obj_set_style_bg_color(row, selected ? UI_COLOR_ACCENT : UI_COLOR_CARD, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_text_color(
            lv_obj_get_child(row, 0), selected ? UI_COLOR_ACCENT_FG : UI_COLOR_FG, LV_PART_MAIN);
    }
    // Lists stop at their ends rather than wrapping.
    void select(int entry) {
        entry = entry < 0 ? 0 : entry >= kEntryCount ? kEntryCount - 1 : entry;
        if (entry != entry_)
            paintRow(entry_, false);
        entry_ = entry;
        op_ = kEntries[entry].op;
        paintRow(entry_, true);
        if (lv_obj_t* row = rows_[static_cast<size_t>(entry_)])
            lv_obj_scroll_to_view(row, LV_ANIM_ON);
        render();
    }
    static void setText(lv_obj_t* label, const char* text) {
        if (label && std::strcmp(lv_label_get_text(label), text))
            lv_label_set_text(label, text);
    }
    static void setHidden(lv_obj_t* obj, bool hidden) {
        if (obj && lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) != hidden) {
            if (hidden)
                lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
            else
                lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
        }
    }
    void render() {
        if (!root_)
            return;
        setText(title_, operation(op_));
        setText(detail_, detail(op_));
        if (!has_voice_) {
            setText(state_, kNoVoice);
            setHidden(progress_, true);
            setText(memory_, "");
            return;
        }
        // Replaced PCM is freed only when nothing plays; say so when memory is short.
        char memory[96] = "";
        wavex_sample_mem_summary_t mem{};
        if ((UINavigator::instance().sampleMemoryLow() ||
             status_.error == SAMPLE_PROCESS_NO_MEMORY) &&
            inter_mcu_get_sample_mem_summary(&mem) && mem.retired_bytes) {
            const uint32_t tenths = (mem.retired_bytes / 1024u * 10u + 512u) / 1024u;
            std::snprintf(memory,
                          sizeof(memory),
                          "Sample memory is low. Stop playback to free %u.%u MB of replaced "
                          "samples.",
                          static_cast<unsigned>(tenths / 10u),
                          static_cast<unsigned>(tenths % 10u));
        } else if (UINavigator::instance().sampleMemoryLow()) {
            std::snprintf(memory, sizeof(memory), "Sample memory is low.");
        }
        setText(memory_, memory);

        char state[320];
        if (status_.busy) {
            std::snprintf(state,
                          sizeof(state),
                          "%s %s...",
                          running_op_ == SAMPLE_PROCESS_SAVE ? "Saving" : "Processing",
                          running_op_ == SAMPLE_PROCESS_SAVE ? "the copy" : operation(running_op_));
        } else {
            std::snprintf(state,
                          sizeof(state),
                          "%s%s%s",
                          mutation_.Unconfirmed()
                              ? (mutation_.Pending()
                                     ? "Outcome unconfirmed. Reading current state..."
                                     : "Outcome unconfirmed. Current state refreshed; check the "
                                       "sound before retrying.")
                              : (fresh() ? error(status_.error) : "Waiting for backend..."),
                          status_.ab == SAMPLE_PROCESS_AB_ORIGINAL ? "\nHearing the original."
                          : status_.ab == SAMPLE_PROCESS_AB_PROCESSED
                              ? "\nHearing the processed copy."
                              : "",
                          status_.unsaved ? " The copy is unsaved." : "");
        }
        setText(state_, state);
        setHidden(progress_, !status_.busy);
        if (status_.busy) {
            const int32_t value = status_.progress > 100 ? 100 : status_.progress;
            if (lv_bar_get_value(bar_) != value)
                lv_bar_set_value(bar_, value, LV_ANIM_OFF);
            char percent[8];
            std::snprintf(percent, sizeof(percent), "%d%%", static_cast<int>(value));
            setText(percent_, percent);
        }
        const uint32_t key = (fresh() ? 1 : 0) | (ready() ? 2 : 0) | (status_.busy ? 4 : 0) |
                             (status_.undo ? 8 : 0) | (status_.unsaved ? 16 : 0) |
                             (sheet_.open() ? 32 : 0) | (uint32_t(status_.ab) << 6);
        if (key != keys_) {
            keys_ = key;
            UINavigator::instance().refreshSoftkeys();
        }
    }
    void saveName() {
        NameSheetConfig cfg;
        // The copy's name ("<source> <operation>") from its published metadata.
        SampleMetadata meta;
        static char initial[FILE_NAME_MAX];
        std::snprintf(initial, sizeof(initial), "Edited sample");
        if (inter_mcu_get_sample_meta(status_.sample_id, &meta) && meta.name[0]) {
            std::snprintf(initial, sizeof(initial), "%s", meta.name);
            for (char* c = initial; *c; ++c)
                if (!std::strchr(kNameSheetFileChars, *c))
                    *c = '-';
        }
        cfg.initial = initial;
        cfg.placeholder = "New sample name";
        cfg.accepted = kNameSheetFileChars;
        cfg.max_len = FILE_NAME_MAX - 1;
        sheet_ = nameSheetOpen(
            root_,
            cfg,
            [this](const char* name) {
                send(SAMPLE_PROCESS_SAVE, name);
                nameSheetClose(sheet_);
                render();
            },
            [this] {
                nameSheetClose(sheet_);
                render();
            });
        render();
    }
    lv_obj_t *list_ = nullptr, *title_ = nullptr, *detail_ = nullptr, *state_ = nullptr;
    lv_obj_t *memory_ = nullptr, *progress_ = nullptr, *bar_ = nullptr, *percent_ = nullptr;
    lv_obj_t* spinner_ = nullptr;
    std::array<lv_obj_t*, kEntryCount> rows_{};
    lv_timer_t* timer_ = nullptr;
    NameSheet sheet_;
    SampleProcessOpMessage address_;
    SampleProcessStatusMessage status_;
    uint32_t read_id_ = 0, requested_ = 0, received_ = 0, accepted_read_id_ = 0, keys_ = UINT32_MAX;
    SampleProcessModel mutation_;
    uint8_t op_ = SAMPLE_PROCESS_NORMALIZE, running_op_ = SAMPLE_PROCESS_NORMALIZE;
    int entry_ = 0;
    bool valid_ = false;
    const bool follow_cursor_ = false;
    bool has_voice_ = true;
    static constexpr const char* kNoVoice =
        "No Voice selected. Choose one on Voice > Voices, then pick a zone on Voice > Map.";
};
}  // namespace
std::shared_ptr<UIPage> createSampleProcessPage(uint8_t voice, uint32_t voice_id, uint8_t zone) {
    return std::make_shared<SampleProcessPage>(voice, voice_id, zone);
}
std::shared_ptr<UIPage> createSampleProcessTab() {
    return std::make_shared<SampleProcessPage>();
}
void setSampleProcessZone(uint8_t zone) {
    s_process_zone = zone;
}
}  // namespace wavex_ui
