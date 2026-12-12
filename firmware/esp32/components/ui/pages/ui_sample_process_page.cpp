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

#include <cstdio>
#include <cstring>
namespace wavex_ui {
namespace {
using namespace WaveX::Protocol;
constexpr uint8_t kOperations[] = {SAMPLE_PROCESS_NORMALIZE,
                                   SAMPLE_PROCESS_REVERSE,
                                   SAMPLE_PROCESS_TRIM,
                                   SAMPLE_PROCESS_GAIN,
                                   SAMPLE_PROCESS_FADES,
                                   SAMPLE_PROCESS_EII,
                                   SAMPLE_PROCESS_EMAX_10K,
                                   SAMPLE_PROCESS_EMAX_15K,
                                   SAMPLE_PROCESS_EMAX_20K,
                                   SAMPLE_PROCESS_EMAX,
                                   SAMPLE_PROCESS_EMAX_31K,
                                   SAMPLE_PROCESS_EMAX_42K,
                                   SAMPLE_PROCESS_DSS1,
                                   SAMPLE_PROCESS_DSS1_10,
                                   SAMPLE_PROCESS_DSS1_8,
                                   SAMPLE_PROCESS_DSS1_7,
                                   SAMPLE_PROCESS_DSS1_6,
                                   SAMPLE_PROCESS_MIRAGE};
uint8_t nextOperation(uint8_t current, int delta) {
    constexpr int count = sizeof(kOperations) / sizeof(kOperations[0]);
    for (int i = 0; i < count; ++i)
        if (kOperations[i] == current)
            return kOperations[(i + count + delta) % count];
    return kOperations[0];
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
        case SAMPLE_PROCESS_DSS1:
            return "DSS-1-inspired: 32 kHz / 12-bit linear";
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
        root_ = lv_obj_create(parent);
        ui_theme_apply_container_style(root_, false);
        lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
        lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
        label_ = lv_label_create(root_);
        ui_theme_apply_label_style(label_, false);
        lv_obj_set_pos(label_, UI_MARGIN_X, UI_PADDING_LARGE);
        lv_obj_set_width(label_, UI_CONTENT_WIDTH - 2 * UI_MARGIN_X);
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
        root_ = label_ = nullptr;
        valid_ = false;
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
        keys[1] = {"< Operation",
                   [this] {
                       op_ = nextOperation(op_, -1);
                       render();
                   },
                   ready(),
                   "Waiting / processing"};
        keys[2] = {"Operation >",
                   [this] {
                       op_ = nextOperation(op_, 1);
                       render();
                   },
                   ready(),
                   "Waiting / processing"};
        keys[3] = {status_.busy ? "Cancel process" : "Process",
                   [this] { send(status_.busy ? SAMPLE_PROCESS_CANCEL : op_); },
                   fresh() && (status_.busy || ready()),
                   "Waiting for backend"};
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
            op_ = op;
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
            if (op != SAMPLE_PROCESS_CANCEL)
                mutation_.Sent(r, lv_tick_get());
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
    void render() {
        if (!has_voice_) {
            if (label_ && std::strcmp(lv_label_get_text(label_), kNoVoice))
                lv_label_set_text(label_, kNoVoice);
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
                          "\n\nSample memory is low. Stop playback to free %u.%u MB of replaced "
                          "samples.",
                          static_cast<unsigned>(tenths / 10u),
                          static_cast<unsigned>(tenths % 10u));
        } else if (UINavigator::instance().sampleMemoryLow()) {
            std::snprintf(memory, sizeof(memory), "\n\nSample memory is low.");
        }
        char text[896];
        std::snprintf(
            text,
            sizeof(text),
            "Voice %u / Zone %u\n\n%s\n%s\n\n%s%s\n\n%s%s%s\n%s",
            address_.voice + 1,
            address_.zone + 1,
            operation(op_),
            IsSampleProcessCapture(op_) ? (op_ == SAMPLE_PROCESS_EII || isEmax(op_)
                                               ? "Capture approximation with peak normalization. "
                                                 "Playback is selected in Osc."
                                               : "Capture approximation preserves level; normalize "
                                                 "separately. Playback is selected in Osc.")
                                        : "",
            mutation_.Unconfirmed()
                ? (mutation_.Pending() ? "Outcome unconfirmed. Reading current state..."
                                       : "Outcome unconfirmed. Current state refreshed; check the "
                                         "sound before retrying.")
                : (fresh() ? error(status_.error) : "Waiting for backend..."),
            memory,
            status_.busy ? "Processing... " : "",
            status_.ab == SAMPLE_PROCESS_AB_ORIGINAL    ? "Hearing the original. "
            : status_.ab == SAMPLE_PROCESS_AB_PROCESSED ? "Hearing the processed copy. "
                                                        : "",
            status_.unsaved ? "Edited sample is unsaved." : "",
            "Processing puts a new copy on this zone and keeps the original in RAM; "
            "Hear original / Hear processed switch between them for the next notes. "
            "Undo returns to the original and drops the copy. Processing again starts "
            "from the version you hear.\nOther zones keep their samples. Save stores the "
            "copy in /wavex/edits.");
        if (label_ && std::strcmp(lv_label_get_text(label_), text))
            lv_label_set_text(label_, text);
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
    lv_obj_t* label_ = nullptr;
    lv_timer_t* timer_ = nullptr;
    NameSheet sheet_;
    SampleProcessOpMessage address_;
    SampleProcessStatusMessage status_;
    uint32_t read_id_ = 0, requested_ = 0, received_ = 0, accepted_read_id_ = 0, keys_ = UINT32_MAX;
    SampleProcessModel mutation_;
    uint8_t op_ = SAMPLE_PROCESS_NORMALIZE;
    bool valid_ = false;
    const bool follow_cursor_ = false;
    bool has_voice_ = true;
    static constexpr const char* kNoVoice =
        "No Voice selected.\n\nChoose one on Voice > Voices, then pick a zone on Voice > Map.";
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
