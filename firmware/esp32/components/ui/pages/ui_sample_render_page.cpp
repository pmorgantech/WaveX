#include "ui/ui_sample_render_page.h"

#include <esp_random.h>

#include "inter_mcu.h"
#include "ui/browser_reply_mailbox.h"
#include "ui/sample_load_failure.h"
#include "ui/ui_navigator.h"
#include "ui/ui_pad_map_page.h"
#include "ui_controls.h"
#include "ui_theme.h"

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
class SampleRenderPage : public UIPage {
   public:
    SampleRenderPage(uint16_t source, const char* path) : source_(source) {
        detail::CopyWireString(path_, sizeof(path_), path);
    }
    const char* name() const override { return "Review sample render"; }
    void onEnter(lv_obj_t* parent) override {
        root_ = lv_obj_create(parent);
        ui_theme_apply_container_style(root_, false);
        lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
        lv_obj_set_style_pad_all(root_, 0, 0);
        lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
        constexpr int width = (UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - UI_GUTTER_WIDE) / 2;
        auto* a = cardCreate(root_, UI_PAGE_PAD, UI_PAGE_PAD, width, 240);
        auto* b = cardCreate(root_, UI_PAGE_PAD + width + UI_GUTTER_WIDE, UI_PAGE_PAD, width, 240);
        capsLabelCreate(a, "A / SOURCE", UI_PADDING_LARGE, UI_PADDING_LARGE);
        capsLabelCreate(b, "B / SAVED RESULT", UI_PADDING_LARGE, UI_PADDING_LARGE);
        char text[80];
        SampleMetadata metadata;
        const bool known = inter_mcu_get_sample_meta(source_, &metadata);
        std::snprintf(text,
                      sizeof(text),
                      "%.60s\nCurrent edits",
                      known && metadata.name[0] ? metadata.name : "Sample Edit source");
        content(a, text, width);
        content(b, path_, width);
        auto* info = lv_label_create(root_);
        ui_theme_apply_label_style(info, false);
        lv_obj_set_pos(info, UI_PAGE_PAD, UI_PAGE_PAD + 270);
        lv_obj_set_width(info, UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD);
        lv_label_set_text(info,
                          "Load the result into the Pool to compare A/B. It stays in the Pool "
                          "when you leave. To Voice opens the cursor Voice's assignment editor; "
                          "choose a destination there before applying.");
        hint_ = hintCreate(root_);
        alive_ = inter_mcu_backend_link_alive();
        source_valid_ = source_valid_ && alive_;
        inter_mcu_set_sample_load_listener(receive, this);
        timer_ = lv_timer_create(
            [](lv_timer_t* t) {
                static_cast<SampleRenderPage*>(lv_timer_get_user_data(t))->service();
            },
            100,
            this);
        keys_ = UINT32_MAX;
        message("Load result to begin. Track assignments are unchanged.");
    }
    void onExit() override {
        inter_mcu_set_sample_load_listener(nullptr, nullptr);
        replies_.Expect(0);
        pending_ = 0;
        if (timer_)
            lv_timer_delete(timer_);
        timer_ = nullptr;
        stop();
        // Another page can load a Project or reconnect the backend while this
        // one is hidden. Re-entry must load the result explicitly again.
        result_ = 0;
        source_valid_ = false;
        if (root_)
            lv_obj_delete(root_);
        root_ = hint_ = nullptr;
    }
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        const bool ready = alive_ && !pending_;
        keys[1] = {"A: Source",
                   [this] { audition(source_); },
                   ready && source_valid_,
                   "Source unavailable or result loading"};
        keys[2] = {result_ ? "B: Result" : "Load result",
                   [this] {
                       if (result_)
                           audition(result_);
                       else
                           load();
                   },
                   ready,
                   "Disconnected or result loading"};
        keys[3] = {"Stop", [this] { stop(true); }, alive_, "Audio engine disconnected"};
        // One destination, as on the Record page: the cursor Voice's map, following that
        // Voice's pads/keys kind.
        // It is the page's commit, so slot 5.
        keys[5] = {
            "To Voice", [this] { assign(); }, ready && result_, "Load the saved result first"};
        keys[5].role = SoftkeyRole::Primary;
        return keys;
    }
    size_t consoleState(char* out, size_t cap, size_t len) override {
        if (len >= cap)
            return len;
        const int n = std::snprintf(out + len,
                                    cap - len,
                                    " rendersource=%u renderresult=%u renderpending=%lu",
                                    source_,
                                    result_,
                                    static_cast<unsigned long>(pending_));
        return n > 0 ? len + static_cast<size_t>(n) : len;
    }

   private:
    static void content(lv_obj_t* parent, const char* text, int width) {
        auto* label = lv_label_create(parent);
        ui_theme_apply_label_style(label, false);
        lv_obj_set_pos(label, UI_PADDING_LARGE, 64);
        lv_obj_set_size(label, width - 2 * UI_PADDING_LARGE, 150);
        lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
        lv_label_set_text(label, text);
    }
    static void receive(const SampleLoadReply& reply, void* user) {
        if (!IsValidSampleLoadReply(reply))
            return;
        auto& self = *static_cast<SampleRenderPage*>(user);
        self.replies_.Publish(
            reply.request_id, reply, reply.status.state != SAMPLE_STATUS_LOAD_PROGRESS);
    }
    void message(const char* text) {
        if (hint_)
            labelSet(hint_, text);
    }
    void load() {
        if (!alive_ || pending_ || !path_[0])
            return;
        SampleLoadRequest request;
        request.request_id = nextId();
        detail::CopyWireString(request.sample.path, sizeof(request.sample.path), path_);
        replies_.Expect(request.request_id);
        if (inter_mcu_send_sample_load(request) == ESP_OK) {
            pending_ = request.request_id;
            started_ = lv_tick_get();
            message("Loading saved result into the Pool...");
        } else {
            replies_.Expect(0);
            message("Could not send load. Try Load result again.");
        }
        refresh();
    }
    void audition(uint16_t sample) {
        if (!alive_ || pending_ || !sample || (sample == source_ && !source_valid_))
            return;
        if (inter_mcu_send_sample_audition(sample) == ESP_OK) {
            preview_requested_ = true;
            message(sample == source_ ? "Source preview requested." : "Result preview requested.");
        } else
            message("Could not send audition request.");
    }
    void stop(bool explicit_request = false) {
        if ((preview_requested_ || explicit_request) && inter_mcu_backend_link_alive()) {
            if (inter_mcu_send_sample_stop_req() != ESP_OK) {
                message("Could not send Stop. Try again.");
                return;
            }
            preview_requested_ = false;
            message("Preview stop requested.");
        }
    }
    void assign() {
        if (!alive_ || pending_ || !result_)
            return;
        UINavigator::instance().push(createSampleAssignmentPage(result_));
    }
    void refresh() {
        const uint32_t keys = uint32_t(alive_) | uint32_t(bool(pending_)) << 1 |
                              uint32_t(bool(result_)) << 2 | uint32_t(source_valid_) << 3;
        if (keys != keys_) {
            keys_ = keys;
            UINavigator::instance().refreshSoftkeys();
        }
    }
    void service() {
        const bool alive = inter_mcu_backend_link_alive();
        if (alive != alive_) {
            alive_ = alive;
            if (!alive) {
                source_valid_ = false;
                result_ = 0;
                pending_ = 0;
                preview_requested_ = false;
                replies_.Expect(0);
                message("Disconnected. Source identity expired; no load or audition will replay.");
            } else
                message("Reconnected. Load result explicitly; reload the source in Sample Edit.");
        }
        SampleLoadReply reply;
        if (alive_ && replies_.Take(reply) && reply.request_id == pending_) {
            char text[160];
            if (reply.status.state == SAMPLE_STATUS_LOAD_COMPLETE) {
                result_ = reply.status.sample_id;
                pending_ = 0;
                message("Result is in the Pool. Compare A/B, then choose To Voice.");
            } else if (reply.status.state == SAMPLE_STATUS_LOAD_FAILED) {
                pending_ = 0;
                std::snprintf(text,
                              sizeof(text),
                              "Review load failed: %s. Check the file in Samples > Card.",
                              sampleLoadFailureText(reply.status.frames_played));
                message(text);
            } else {
                std::snprintf(text,
                              sizeof(text),
                              "Loading result... %lu%%",
                              static_cast<unsigned long>(reply.status.frames_played));
                message(text);
            }
        }
        if (pending_ && lv_tick_get() - started_ >= 30000u) {
            pending_ = 0;
            replies_.Expect(0);
            message("Load outcome unconfirmed. Check the Pool or explicitly retry Load result.");
        }
        refresh();
    }
    uint16_t source_, result_ = 0;
    bool alive_ = false, source_valid_ = true, preview_requested_ = false;
    uint32_t pending_ = 0, started_ = 0, keys_ = UINT32_MAX;
    char path_[BROWSE_PATH_MAX]{};
    BrowserReplyMailbox<SampleLoadReply> replies_;
    lv_obj_t* hint_ = nullptr;
    lv_timer_t* timer_ = nullptr;
};
}  // namespace
std::shared_ptr<UIPage> createSampleRenderPage(uint16_t source, const char* path) {
    return std::make_shared<SampleRenderPage>(source, path);
}
}  // namespace wavex_ui
