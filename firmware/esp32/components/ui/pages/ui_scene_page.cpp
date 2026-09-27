#include "ui/ui_scene_page.h"

#include <esp_random.h>

#include "debug/console_command.h"
#include "inter_mcu.h"
#include "ui/ui_navigator.h"
#include "ui/ui_project_files_page.h"
#include "ui_controls.h"
#include "ui_name_sheet.h"
#include "ui_theme.h"

#include "wxcf/pattern_file.hpp"
#include <algorithm>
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
void text(lv_obj_t* label, const char* value) {
    if (std::strcmp(lv_label_get_text(label), value))
        lv_label_set_text(label, value);
}
class ScenePage : public UIPage {
   public:
    const char* name() const override { return "Scenes"; }
    const char* contextLine() const override {
        return "Project snapshots / Track level, pan and mute";
    }
    void onEnter(lv_obj_t* parent) override {
        root_ = lv_obj_create(parent);
        ui_theme_apply_container_style(root_, false);
        lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
        lv_obj_set_style_pad_all(root_, 0, 0);
        lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
        constexpr int width = (UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - 3 * UI_GUTTER_WIDE) / 4;
        for (uint8_t i = 0; i < SCENE_CAPACITY; ++i) {
            auto& row = rows_[i];
            row.owner = this;
            row.slot = i;
            row.card = cardCreate(root_,
                                  UI_PAGE_PAD + (i % 4) * (width + UI_GUTTER_WIDE),
                                  UI_PAGE_PAD + (i / 4) * 160,
                                  width,
                                  144);
            lv_obj_add_flag(row.card, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(
                row.card,
                [](lv_event_t* e) {
                    auto& row = *static_cast<Row*>(lv_event_get_user_data(e));
                    row.owner->select(row.slot);
                },
                LV_EVENT_CLICKED,
                &row);
            row.label = lv_label_create(row.card);
            ui_theme_apply_label_style(row.label, false);
            lv_obj_set_pos(row.label, UI_PADDING_LARGE, UI_PADDING_LARGE);
            lv_obj_set_width(row.label, width - 2 * UI_PADDING_LARGE);
            lv_label_set_long_mode(row.label, LV_LABEL_LONG_WRAP);
        }
        draft_label_ = lv_label_create(root_);
        ui_theme_apply_label_style(draft_label_, false);
        lv_obj_set_pos(draft_label_, UI_PAGE_PAD, UI_PAGE_PAD + 340);
        lv_obj_set_width(draft_label_, UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD);
        auto* scope = lv_label_create(root_);
        ui_theme_apply_label_style(scope, false);
        lv_obj_set_pos(scope, UI_PAGE_PAD, UI_PAGE_PAD + 400);
        lv_obj_set_width(scope, UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD);
        lv_label_set_text(scope,
                          "Store captures the current mix. Save the Project to keep Scenes.\n"
                          "Recall: next bar while playing, next block when stopped. Stop cancels a "
                          "queued recall.");
        hint_ = hintCreate(root_);
        valid_ = false;
        pending_ = 0;
        armed_ = SCENE_GET;
        keys_ = UINT32_MAX;
        alive_ = inter_mcu_backend_link_alive();
        message_ = "Select a Scene; Name edits the next Store name.";
        read();
        timer_ = lv_timer_create(
            [](lv_timer_t* t) { static_cast<ScenePage*>(lv_timer_get_user_data(t))->service(); },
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
        root_ = nullptr;
        valid_ = false;
        pending_ = 0;
    }
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        const bool enabled = ready() && !sheet_.open();
        keys[0] = {"Back", [] { UINavigator::instance().pop(); }};
        keys[1] = {"Name", [this] { openName(); }, enabled, "Waiting for Scene status"};
        keys[2] = {armed_ == SCENE_STORE ? "Confirm replace" : "Store mix",
                   [this] { send(SCENE_STORE); },
                   enabled,
                   "Waiting for Scene status"};
        keys[3] = {"Recall",
                   [this] { send(SCENE_RECALL); },
                   enabled && used(),
                   "Select an occupied Scene; wait for any queued recall"};
        keys[4] = {armed_ == SCENE_CLEAR ? "Confirm clear" : "Clear",
                   [this] { send(SCENE_CLEAR); },
                   enabled && used(),
                   "Select an occupied Scene"};
        keys[5] = {"Project files",
                   [] { UINavigator::instance().push(createProjectFilesPage()); },
                   !pending_ && !sheet_.open(),
                   "Wait for the Scene operation"};
        return keys;
    }
    void onInput(const InputEvent& e) override {
        if (sheet_.open())
            return;
        if (e.type == InputType::EncoderLeft)
            select(static_cast<uint8_t>(std::max(0, int(slot_) - 1)));
        if (e.type == InputType::EncoderRight)
            select(static_cast<uint8_t>(std::min(7, int(slot_) + 1)));
    }
    size_t consoleState(char* out, size_t cap, size_t len) override {
        using namespace WaveX::Debug;
        len = AppendKvInt(out, cap, len, "scene", slot_ + 1);
        len = AppendKvInt(out, cap, len, "sceneready", ready());
        len = AppendKvInt(out, cap, len, "scenevalid", confirmed());
        len = AppendKvInt(out, cap, len, "scenebusy", status_.busy);
        len = AppendKvInt(out, cap, len, "sceneused", status_.used_mask);
        len = AppendKvInt(out, cap, len, "sceneactive", status_.active_scene);
        len = AppendKvInt(out, cap, len, "scenequeued", status_.queued_scene);
        len = AppendKvInt(out, cap, len, "scenecompleted", status_.completed_request_id);
        return AppendKvInt(out, cap, len, "sceneerror", status_.error);
    }
    bool consoleCommand(const char* args, char* reply, size_t cap) override {
        int slot = 0;
        char extra;
        if (!args || !root_)
            return false;
        if (!std::strncmp(args, "NAME ", 5) && ready() && !sheet_.open()) {
            std::snprintf(draft_, sizeof(draft_), "%s", args + 5);
            armed_ = SCENE_GET;
        } else if (std::sscanf(args, "SCENE %d %c", &slot, &extra) == 1 && slot >= 1 && slot <= 8)
            select(static_cast<uint8_t>(slot - 1));
        else
            return false;
        render();
        std::snprintf(reply, cap, "ok");
        return true;
    }

   private:
    struct Row {
        ScenePage* owner;
        lv_obj_t* card;
        lv_obj_t* label;
        uint8_t slot;
    } rows_[SCENE_CAPACITY]{};
    bool confirmed() const {
        return alive_ && valid_ && uint32_t(lv_tick_get() - received_at_) < 1500;
    }
    bool ready() const { return confirmed() && !status_.busy && !pending_; }
    bool used() const { return status_.used_mask & (1u << slot_); }
    void select(uint8_t slot) {
        if (pending_ || sheet_.open())
            return;
        slot_ = slot;
        draft_[0] = 0;
        armed_ = SCENE_GET;
        render();
    }
    void openName() {
        if (!ready() || sheet_.open())
            return;
        NameSheetConfig cfg;
        cfg.initial = draft_[0] ? draft_ : used() ? status_.names[slot_] : "";
        cfg.placeholder = "Scene name";
        cfg.accepted = kNameSheetFileChars;
        cfg.max_len = SCENE_NAME_BYTES - 1;
        armed_ = SCENE_GET;
        sheet_ = nameSheetOpen(
            root_,
            cfg,
            [this](const char* value) {
                std::snprintf(draft_, sizeof(draft_), "%s", value);
                nameSheetClose(sheet_);
                render();
            },
            [this] {
                nameSheetClose(sheet_);
                render();
            });
        render();
    }
    void read() {
        if (!alive_)
            return;
        SceneOpMessage request;
        request.request_id = read_id_ = nextId();
        sent_at_ = lv_tick_get();
        if (inter_mcu_send_scene_op(request) != ESP_OK)
            valid_ = false;
    }
    void send(uint8_t op) {
        if (!ready() || sheet_.open() || ((op == SCENE_CLEAR || op == SCENE_RECALL) && !used()))
            return;
        if (op != SCENE_RECALL && used() && armed_ != op) {
            armed_ = op;
            message_ = op == SCENE_STORE
                           ? "Press Confirm replace to overwrite this Scene with the current mix."
                           : "Press Confirm clear to remove this Scene from the Project.";
            render();
            return;
        }
        SceneOpMessage request;
        request.request_id = nextId();
        request.slot = slot_;
        request.op = op;
        if (op == SCENE_STORE) {
            std::snprintf(request.name,
                          sizeof(request.name),
                          "%s",
                          draft_[0] ? draft_
                          : used()  ? status_.names[slot_]
                                    : "");
            if (!request.name[0])
                std::snprintf(request.name, sizeof(request.name), "Scene %u", slot_ + 1);
            if (!WaveX::PatternFile::ValidName(request.name)) {
                message_ =
                    "Use 1-23 letters/numbers, spaces, hyphens or underscores; no outer spaces.";
                render();
                return;
            }
        }
        armed_ = SCENE_GET;
        if (inter_mcu_send_scene_op(request) == ESP_OK) {
            pending_ = read_id_ = request.request_id;
            pending_op_ = op;
            pending_at_ = sent_at_ = lv_tick_get();
            message_ = "Applying Scene operation...";
        } else
            message_ = "Link busy. Try again.";
        render();
    }
    void service() {
        if (!confirmed())
            armed_ = SCENE_GET;
        const bool alive = inter_mcu_backend_link_alive();
        if (alive != alive_) {
            alive_ = alive;
            valid_ = false;
            pending_ = 0;
            armed_ = SCENE_GET;
            nameSheetClose(sheet_);
            message_ =
                "Connection changed. Inspect the Scene before retrying; no operation was replayed.";
            if (alive_)
                read();
        }
        SceneStatusMessage received;
        if (alive_ && inter_mcu_get_scene_status(&received) && IsValidSceneStatus(received) &&
            received.request_id == read_id_ && received.request_id != seen_) {
            seen_ = received.request_id;
            if (received.used_mask != status_.used_mask ||
                std::memcmp(received.names[slot_], status_.names[slot_], SCENE_NAME_BYTES))
                armed_ = SCENE_GET;
            status_ = received;
            valid_ = true;
            received_at_ = lv_tick_get();
            if (pending_ && status_.completed_request_id == pending_ &&
                status_.completed_op == pending_op_) {
                pending_ = 0;
                switch (status_.error) {
                    case SCENE_OK:
                        message_ =
                            status_.completed_op == SCENE_RECALL
                                ? "Scene recalled. Live edits leave the stored snapshot unchanged."
                                : "Done. Save the Project to keep these Scenes.";
                        draft_[0] = 0;
                        break;
                    case SCENE_CANCELLED:
                        message_ = "Recall cancelled by Stop or a transport position change.";
                        break;
                    case SCENE_BUSY:
                        message_ = "Project operation or Song playback active. Stop and try again.";
                        break;
                    case SCENE_EMPTY:
                        message_ = "This Scene is empty. Store a mix first.";
                        break;
                    case SCENE_BAD_NAME:
                        message_ = "Invalid Scene name. Edit Name and try again.";
                        break;
                    case SCENE_NO_MEMORY:
                        message_ = "Not enough sample memory for a Project document.";
                        break;
                    default:
                        message_ = "This Scene operation is not available yet.";
                        break;
                }
            }
        }
        if (pending_ && uint32_t(lv_tick_get() - pending_at_) >= 10000 &&
            !(confirmed() && status_.busy && status_.active_request_id == pending_)) {
            pending_ = 0;
            valid_ = false;
            message_ =
                "Operation unconfirmed. Refreshing status; inspect the Scene before retrying.";
            read();
        }
        if (alive_ && uint32_t(lv_tick_get() - sent_at_) >= 500)
            read();
        render();
    }
    void render() {
        char value[96];
        for (uint8_t i = 0; i < SCENE_CAPACITY; ++i) {
            std::snprintf(value,
                          sizeof(value),
                          "%u%s\n%.23s",
                          i + 1,
                          confirmed() && status_.queued_scene == i   ? " / queued"
                          : confirmed() && status_.active_scene == i ? " / recalled"
                                                                     : "",
                          !confirmed()                      ? "Checking..."
                          : (status_.used_mask & (1u << i)) ? status_.names[i]
                                                            : "Empty");
            text(rows_[i].label, value);
            cardSetFocus(rows_[i].card, slot_ == i);
        }
        char fallback[SCENE_NAME_BYTES];
        std::snprintf(fallback, sizeof(fallback), "Scene %u", slot_ + 1);
        std::snprintf(value,
                      sizeof(value),
                      "Store name: %.23s",
                      draft_[0]               ? draft_
                      : confirmed() && used() ? status_.names[slot_]
                                              : fallback);
        text(draft_label_, value);
        if (confirmed() && status_.busy)
            std::snprintf(value,
                          sizeof(value),
                          "Scene %u queued. Waiting for the next bar; Stop cancels.",
                          status_.queued_scene + 1);
        text(hint_,
             !alive_        ? "Audio engine disconnected"
             : !confirmed() ? "Waiting for fresh Scene status..."
             : status_.busy ? value
                            : message_);
        const uint32_t keys = ready() | (uint32_t(used()) << 1) | (uint32_t(armed_) << 2) |
                              (uint32_t(bool(pending_)) << 8) | (uint32_t(sheet_.open()) << 9);
        if (keys != keys_) {
            keys_ = keys;
            UINavigator::instance().refreshSoftkeys();
        }
    }
    lv_obj_t *draft_label_ = nullptr, *hint_ = nullptr;
    lv_timer_t* timer_ = nullptr;
    NameSheet sheet_;
    SceneStatusMessage status_;
    uint32_t read_id_ = 0, seen_ = 0, pending_ = 0, sent_at_ = 0, received_at_ = 0, pending_at_ = 0;
    uint32_t keys_ = UINT32_MAX;
    uint8_t slot_ = 0, armed_ = SCENE_GET, pending_op_ = SCENE_GET;
    bool alive_ = false, valid_ = false;
    char draft_[SCENE_NAME_BYTES]{};
    const char* message_ = "";
};
}  // namespace
std::shared_ptr<UIPage> createScenePage() {
    return std::make_shared<ScenePage>();
}
}  // namespace wavex_ui
