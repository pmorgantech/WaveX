#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "esp_random.h"
#include "inter_mcu.h"
#include "ui/card_cleanup_model.h"
#include "ui/card_format_model.h"
#include "ui/ui_navigator.h"
#include "ui/ui_page.h"
#include "ui/ui_system_pages.h"

#include <cstdio>
#include <cstring>

namespace wavex_ui {
using namespace WaveX::Protocol;
namespace {
uint32_t nextId() {
    static uint32_t id = esp_random();
    if (++id == 0)
        ++id;
    return id;
}
// "512 B", "12 KB", "3.4 MB".
void formatBytes(uint32_t bytes, char* out, size_t cap) {
    if (bytes < 1024u)
        std::snprintf(out, cap, "%lu B", static_cast<unsigned long>(bytes));
    else if (bytes < 1024u * 1024u)
        std::snprintf(out, cap, "%lu KB", static_cast<unsigned long>((bytes + 512u) / 1024u));
    else
        std::snprintf(out, cap, "%.1f MB", bytes / (1024.0 * 1024.0));
}
class UIStoragePage : public UIPage {
   public:
    const char* name() const override { return "Storage"; }
    void onEnter(lv_obj_t* parent) override {
        model_ = {};
        cleanup_ = {};
        received_ = lv_tick_get();
        offline_ = true;
        root_ = lv_obj_create(parent);
        ui_theme_apply_container_style(root_, false);
        lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
        lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_all(root_, UI_PADDING_LARGE, 0);
        lv_obj_set_style_pad_row(root_, UI_PADDING_LARGE, 0);
        auto* title = makeLabel("SD CARD", UI_FONT_TITLE);
        (void)title;
        makeLabel("Format Card erases all card data and creates the WaveX folders.", UI_FONT_BODY);
        makeLabel(
            "Back up your samples and saved work first. Playback stops during formatting. "
            "Keep the card inserted and power on until formatting finishes.",
            UI_FONT_BODY);
        status_ = makeLabel("Checking card...", UI_FONT_BODY);
        makeLabel(
            "Clean up removes the temporary files and partial WAVs that interrupted saves leave. "
            "It scans the card first and asks before deleting anything.",
            UI_FONT_BODY);
        cleanupStatus_ = makeLabel("", UI_FONT_BODY);
        send(CARD_GET);
        sendCleanup(CLEANUP_GET);
        timer_ = lv_timer_create(
            [](lv_timer_t* timer) {
                static_cast<UIStoragePage*>(lv_timer_get_user_data(timer))->poll();
            },
            100,
            this);
    }
    void onExit() override {
        if (timer_) {
            lv_timer_delete(timer_);
            timer_ = nullptr;
        }
        if (model_.Armed())
            inter_mcu_send_card_op(model_.Request(CARD_CANCEL, nextId()));
        // A scan or an unanswered confirmation ends with the page; deleting
        // that the user confirmed runs on.
        if (cleanup_.Armed())
            inter_mcu_send_card_cleanup_op(cleanup_.Request(CLEANUP_CANCEL, nextId()));
        status_ = cleanupStatus_ = nullptr;
        if (root_) {
            lv_obj_delete(root_);
            root_ = nullptr;
        }
    }
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        keys[1] = {"USB import", [] { UINavigator::instance().push(createUsbStoragePage()); }};
        const bool busy = model_.Pending() || model_.State().state == CARD_FORMATTING;
        const auto cleaning = cleanup_.State().state;
        if (cleanup_.Armed() || (cleanup_.Ours() && cleaning == CLEANUP_CLEANING)) {
            if (cleaning == CLEANUP_CLEANING)
                keys[0] = {"Stop", [this] { sendCleanup(CLEANUP_CANCEL); }};
            else
                keys[0] = {"Cancel", [this] { sendCleanup(CLEANUP_CANCEL); }};
            keys[5] = {
                "Delete files",
                [this] { sendCleanup(CLEANUP_CONFIRM); },
                cleanup_.CanConfirm() && !offline_,
                cleaning == CLEANUP_SCANNING ? "Scanning the card" : "Waiting for the scan result"};
            keys[5].role = SoftkeyRole::Destructive;
            return keys;
        }
        keys[4] = {"Clean up...",
                   [this] { sendCleanup(CLEANUP_SCAN); },
                   !busy && !model_.Armed() && !cleanup_.Busy() && !offline_,
                   model_.Armed()    ? "Cancel the format first"
                   : cleanup_.Busy() ? "Clean up is running"
                                     : "Waiting for the audio engine"};
        if (model_.Armed()) {
            keys[0] = {"Cancel", [this] { send(CARD_CANCEL); }};
            keys[5] = {"Erase all data",
                       [this] { send(CARD_CONFIRM_FORMAT); },
                       model_.CanConfirm() && !offline_,
                       "Waiting for confirmation from the card"};
        } else {
            keys[5] = {"Format Card...",
                       [this] { send(CARD_PREPARE_FORMAT); },
                       !busy && !cleanup_.Busy() && !offline_,
                       cleanup_.Busy() ? "Clean up is running" : "Waiting for the audio engine"};
        }
        return keys;
    }

    size_t consoleState(char* out, size_t cap, size_t len) override {
        using namespace WaveX::Debug;
        const auto& s = cleanup_.State();
        len = AppendKvInt(out, cap, len, "cleanstate", s.state);
        len = AppendKvInt(out, cap, len, "cleanerror", s.error);
        len = AppendKvInt(out, cap, len, "cleanours", cleanup_.Ours());
        len = AppendKvInt(out, cap, len, "cleanpending", cleanup_.Pending());
        len = AppendKvInt(out, cap, len, "cleanconfirm", cleanup_.CanConfirm());
        len = AppendKvInt(out, cap, len, "cleantemps", s.temporaries);
        len = AppendKvInt(out, cap, len, "cleanwavs", s.partial_wavs);
        len = AppendKvInt(
            out, cap, len, "cleanbytes", s.bytes > 0x7fffffffu ? 0x7fffffffL : long(s.bytes));
        len = AppendKvInt(out, cap, len, "cleandeleted", s.deleted);
        len = AppendKvInt(out, cap, len, "cleanfailed", s.failed);
        return AppendKvInt(out, cap, len, "storageoffline", offline_);
    }

   private:
    CardFormatModel model_;
    CardCleanupModel cleanup_;
    lv_obj_t* status_ = nullptr;
    lv_obj_t* cleanupStatus_ = nullptr;
    lv_timer_t* timer_ = nullptr;
    uint32_t polled_ = 0, received_ = 0, cleanupPolled_ = 0;
    bool offline_ = true;
    lv_obj_t* makeLabel(const char* text, const lv_font_t* font) {
        auto* object = lv_label_create(root_);
        ui_theme_apply_label_style(object, false);
        lv_obj_set_style_text_font(object, font, 0);
        lv_obj_set_width(object, lv_pct(100));
        lv_label_set_long_mode(object, LV_LABEL_LONG_WRAP);
        lv_label_set_text(object, text);
        return object;
    }
    static void setText(lv_obj_t* label, const char* value) {
        if (label && std::strcmp(lv_label_get_text(label), value))
            lv_label_set_text(label, value);
    }
    void text(const char* value) { setText(status_, value); }
    void sendCleanup(uint8_t op) {
        const auto request = cleanup_.Request(op, nextId());
        if (!IsValidCardCleanupOp(request))
            return;
        if (inter_mcu_send_card_cleanup_op(request) != ESP_OK) {
            cleanup_.SendFailed();
            setText(cleanupStatus_, "Could not contact the audio engine. Nothing was deleted.");
        } else if (op == CLEANUP_SCAN) {
            setText(cleanupStatus_, "Scanning card...");
        } else if (op == CLEANUP_CONFIRM) {
            setText(cleanupStatus_, "Deleting files...");
        } else if (op == CLEANUP_CANCEL) {
            setText(cleanupStatus_, "Clean up cancelled.");
        }
        cleanupPolled_ = lv_tick_get();
        UINavigator::instance().refreshSoftkeys();
    }
    void showCleanup() {
        const auto& s = cleanup_.State();
        char size[16], line[200];
        formatBytes(s.bytes, size, sizeof(size));
        if (cleanup_.UnknownResult()) {
            setText(cleanupStatus_,
                    "Clean up result is unknown after reconnection. Scan again to check the card.");
            return;
        }
        if (!cleanup_.Ours()) {  // another visit's walk; a finished one keeps this page's text
            if (s.state == CLEANUP_SCANNING)
                setText(cleanupStatus_, "Clean up is scanning the card...");
            else if (s.state == CLEANUP_CLEANING)
                setText(cleanupStatus_, "Clean up is deleting files...");
            return;
        }
        switch (s.state) {
            case CLEANUP_SCANNING:
                std::snprintf(line,
                              sizeof(line),
                              "Scanning card... %u temporary files and %u partial WAVs so far.",
                              s.temporaries,
                              s.partial_wavs);
                break;
            case CLEANUP_CONFIRMATION:
                if (!cleanup_.CanConfirm())
                    return;
                std::snprintf(line,
                              sizeof(line),
                              "Found %u temporary files and %u partial WAVs (%s). Delete files "
                              "removes them; nothing else on the card changes.",
                              s.temporaries,
                              s.partial_wavs,
                              size);
                break;
            case CLEANUP_CLEANING:
                std::snprintf(line, sizeof(line), "Deleting files... %u deleted.", s.deleted);
                break;
            case CLEANUP_DONE:
                if (!cleanup_.Confirmed())
                    std::snprintf(line,
                                  sizeof(line),
                                  s.failed ? "Nothing to clean up. %u entries could not be read."
                                           : "Nothing to clean up.",
                                  s.failed);
                else if (s.failed)
                    std::snprintf(line,
                                  sizeof(line),
                                  "Deleted %u files (%s). %u could not be read or deleted.",
                                  s.deleted,
                                  size,
                                  s.failed);
                else
                    std::snprintf(line, sizeof(line), "Deleted %u files (%s).", s.deleted, size);
                break;
            case CLEANUP_FAILED:
                if (s.error == CARD_BUSY)
                    std::snprintf(
                        line, sizeof(line), "A file operation is busy. Wait, then try again.");
                else if (s.error == CARD_BAD_CONFIRMATION)
                    std::snprintf(
                        line, sizeof(line), "The scan expired or the card changed. Scan again.");
                else if (s.error == CARD_NOT_READY && cleanup_.Confirmed())
                    std::snprintf(line,
                                  sizeof(line),
                                  "The card was removed or changed. %u files were deleted first.",
                                  s.deleted);
                else if (s.error == CARD_NOT_READY)
                    std::snprintf(
                        line, sizeof(line), "No card is ready. Insert a card and try again.");
                else
                    std::snprintf(
                        line, sizeof(line), "The card could not be read. Nothing was deleted.");
                break;
            default:
                return;
        }
        setText(cleanupStatus_, line);
    }
    void send(uint8_t op) {
        const auto request = model_.Request(op, nextId());
        if (!IsValidCardOp(request))
            return;
        if (inter_mcu_send_card_op(request) != ESP_OK) {
            model_.SendFailed();
            text("Could not contact the audio engine. No format was retried.");
        } else if (op == CARD_PREPARE_FORMAT) {
            text("Preparing confirmation...");
        } else if (op == CARD_CONFIRM_FORMAT) {
            text("Format requested. Waiting for the result; do not remove the card.");
        } else if (op == CARD_CANCEL) {
            text("Formatting cancelled.");
        }
        polled_ = lv_tick_get();
        UINavigator::instance().refreshSoftkeys();
    }
    void poll() {
        CardStateMessage reply;
        const uint32_t now = lv_tick_get();
        if (inter_mcu_get_card_state(&reply) && model_.Accept(reply)) {
            received_ = now;
            offline_ = false;
            if (model_.UnknownResult()) {
                text(
                    "Format result is unknown after reconnection. Check the card before starting "
                    "again.");
            } else
                switch (reply.state) {
                    case CARD_CONFIRMATION:
                        text(model_.CanConfirm()
                                 ? "ALL CARD DATA WILL BE LOST. This cannot be undone. Choose "
                                   "Cancel or Erase all data."
                                 : "Format confirmation is not active on this page.");
                        break;
                    case CARD_FORMATTING:
                        text("Formatting card... Do not remove the card or power off.");
                        break;
                    case CARD_DONE:
                        text("Card formatted. WaveX folders are ready.");
                        break;
                    case CARD_FAILED:
                        text(reply.error == CARD_BUSY
                                 ? "A file operation is busy. Wait, then try again."
                             : reply.error == CARD_NOT_READY
                                 ? "No card is ready. Insert a card and try again."
                             : reply.error == CARD_BAD_CONFIRMATION
                                 ? "Confirmation expired or the card changed. Start again."
                             : reply.error == CARD_AUDIO_BUSY
                                 ? "Audio could not stop safely. Formatting was not started."
                                 : "Card preparation failed. The card may be erased or only partly "
                                   "initialized. Retry after checking it.");
                        break;
                    default:
                        text(reply.mounted ? "Card mounted. Format Card requires confirmation."
                                           : "Card not mounted. Insert a card to format it.");
                        break;
                }
            UINavigator::instance().refreshSoftkeys();
        }
        if (now - received_ > 5000u && !offline_) {
            offline_ = true;
            text(
                "Waiting for the audio engine. If formatting was confirmed, keep power on and the "
                "card inserted.");
            UINavigator::instance().refreshSoftkeys();
        }
        if (now - polled_ >= 1000u)
            send(CARD_GET);  // read-only recovery; never resend FORMAT
        CardCleanupStateMessage cleaned;
        if (inter_mcu_get_card_cleanup_state(&cleaned) && cleanup_.Accept(cleaned)) {
            showCleanup();
            UINavigator::instance().refreshSoftkeys();
        }
        // Counts while a walk runs, and recovery from a lost reply; never resends SCAN or CONFIRM.
        // Armed too: a Daisy restart or the 60 s confirmation expiry disarms.
        if ((cleanup_.Busy() || cleanup_.Armed()) && now - cleanupPolled_ >= 500u)
            sendCleanup(CLEANUP_GET);
    }
};
}  // namespace
std::shared_ptr<UIPage> createStorageSettingsPage() {
    return std::make_shared<UIStoragePage>();
}
}  // namespace wavex_ui
