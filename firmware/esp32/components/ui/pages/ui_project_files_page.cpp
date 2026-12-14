#include "ui/ui_project_files_page.h"

#include <esp_random.h>

#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "inter_mcu.h"
#include "ui/ui_navigator.h"
#include "ui/ui_saved_file_list_page.h"

#include "spi_protocol/project_flow.hpp"
#include "wxcf/pattern_file.hpp"
#include <cstdio>
#include <cstring>

namespace wavex_ui {
using namespace WaveX::Protocol;
namespace {
uint32_t nextId() {
    static uint32_t id = 0;
    if (!id)
        id = esp_random();
    if (++id == 0)
        ++id;
    return id;
}
void label(lv_obj_t* object, const char* text) {
    if (object && std::strcmp(lv_label_get_text(object), text))
        lv_label_set_text(object, text);
}
const char* errorText(uint8_t error) {
    switch (error) {
        case PROJECT_OK:
            return "Done. Project saved or restored. Load / New leaves playback stopped.";
        case PROJECT_BUSY:
            return "Another storage operation is busy. Try again when it finishes.";
        case PROJECT_BAD_NAME:
            return "Use 1-23 letters/numbers, spaces, hyphens or underscores; no outer spaces.";
        case PROJECT_NOT_FOUND:
            return "Project not found. Choose one from the Load list.";
        case PROJECT_EXISTS:
            return "That name already exists. Choose a new name for this copy.";
        case PROJECT_BAD_FILE:
            return "Invalid Project, or saved by an older WaveX version (recreate it). Your "
                   "current "
                   "session is retained.";
        case PROJECT_CAPTURE_BUSY:
            return "Capture could not finish. Pause editing and save again.";
        case PROJECT_NO_SPACE:
            return "Not enough free space on the card. Free space and try again.";
        case PROJECT_NO_MEMORY:
            return "Not enough sample memory to stage this Project. The current session is "
                   "retained.";
        case PROJECT_DEPENDENCY:
            return "A Voice, WAV or Bank is missing, changed or unsupported. The current "
                   "session is retained.";
        case PROJECT_AUDIO_BUSY:
            return "Audio stop was not acknowledged. The current session is retained.";
        case PROJECT_UNSAVED:
            return "There are unsaved changes. Choose Save, Discard or Cancel.";
        case PROJECT_SOUNDS_MISSING:
            return "This Project's sounds (sounds.wxb) are missing from its folder. Nothing was "
                   "changed.";
        case PROJECT_SOUNDS_REFUSED:
            return "The Project's sounds Bank is damaged or from an older WaveX version "
                   "(recreate it). Nothing was changed.";
        case PROJECT_PARTIAL:
            return "Loaded, but some sounds or sample edits could not be restored.";
        default:
            return "Card operation failed. Check the card; the previous Project file is preserved.";
    }
}
}  // namespace
void UIProjectFilesPage::onEnter(lv_obj_t* parent) {
    root_ = lv_obj_create(parent);
    ui_theme_apply_container_style(root_, false);
    lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
    last_ = lv_label_create(root_);
    ui_theme_apply_label_style(last_, false);
    lv_obj_set_pos(last_, UI_MARGIN_X, UI_PADDING_SMALL);
    lv_obj_set_width(last_, UI_CONTENT_WIDTH - 2 * UI_MARGIN_X);
    field_ = lv_label_create(root_);
    ui_theme_apply_label_style(field_, false);
    lv_obj_set_pos(field_, UI_MARGIN_X, UI_PROJECT_FILE_INPUT_Y);
    lv_obj_set_size(field_, UI_CONTENT_WIDTH - 2 * UI_MARGIN_X, UI_PROJECT_FILE_INPUT_H);
    lv_label_set_text(field_, "Project name");
    lv_label_set_long_mode(field_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_bg_color(field_, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(field_, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(field_, UI_COLOR_FG, 0);
    lv_obj_set_style_text_font(field_, UI_FONT_BODY, 0);
    lv_obj_set_style_border_color(field_, UI_COLOR_LINE, 0);
    lv_obj_set_style_border_width(field_, 1, 0);
    lv_obj_set_style_pad_hor(field_, 12, 0);
    lv_obj_set_style_pad_ver(
        field_, (UI_PROJECT_FILE_INPUT_H - lv_font_get_line_height(UI_FONT_BODY)) / 2, 0);
    lv_obj_add_flag(field_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(field_, fieldEvent, LV_EVENT_CLICKED, this);
    hint_ = lv_label_create(root_);
    ui_theme_apply_label_style(hint_, false);
    lv_obj_set_style_text_font(hint_, UI_FONT_SMALL, 0);
    lv_obj_set_pos(hint_, UI_MARGIN_X, UI_PROJECT_FILE_HINT_Y);
    lv_obj_set_width(hint_, UI_CONTENT_WIDTH - 2 * UI_MARGIN_X);
    lv_label_set_long_mode(hint_, LV_LABEL_LONG_WRAP);
    std::snprintf(
        message_,
        sizeof(message_),
        "A Project is its sequence plus its sounds, kept as sounds.wxb in the Project's folder. "
        "WAV files stay at their card paths. Edits pause during file operations.");
    alive_ = inter_mcu_backend_link_alive();
    read();
    timer_ = lv_timer_create(tick, 100, this);
    render();
}
void UIProjectFilesPage::onExit() {
    if (timer_)
        lv_timer_delete(timer_);
    timer_ = nullptr;
    nameSheetClose(sheet_);
    if (root_)
        lv_obj_delete(root_);
    root_ = field_ = hint_ = last_ = nullptr;
    pending_id_ = 0;
    valid_ = false;
    confirm_ = unsaved_ = after_save_ = 0;
    naming_for_save_ = false;
}
bool UIProjectFilesPage::ready() const {
    return alive_ && valid_ && static_cast<uint32_t>(lv_tick_get() - received_at_) < 1500 &&
           !status_.busy && !pending_id_;
}
void UIProjectFilesPage::read() {
    if (!alive_)
        return;
    ProjectOpMessage request;
    request.request_id = read_id_ = nextId();
    requested_at_ = lv_tick_get();
    inter_mcu_send_project_op(request);
}
void UIProjectFilesPage::service() {
    const bool alive = inter_mcu_backend_link_alive();
    if (alive != alive_) {
        alive_ = alive;
        valid_ = false;
        confirm_ = unsaved_ = after_save_ = 0;
        naming_for_save_ = false;
        std::snprintf(message_,
                      sizeof(message_),
                      "%s",
                      alive
                          ? "Reading file status. Check the last file if an earlier operation was "
                            "unconfirmed."
                          : "Audio engine disconnected. Pending operation outcome is unconfirmed.");
        if (alive)
            read();
        UINavigator::instance().refreshSoftkeys();
    }
    ProjectStatusMessage received;
    if (alive_ && inter_mcu_get_project_status(&received) && received.request_id == read_id_ &&
        received.request_id != seen_read_id_ && IsValidProjectStatus(received)) {
        seen_read_id_ = received.request_id;
        received_at_ = lv_tick_get();
        const bool changed = !valid_ || std::memcmp(&status_, &received, sizeof(status_));
        status_ = received;
        valid_ = true;
        if (pending_id_ && received.completed_request_id == pending_id_) {
            pending_id_ = 0;
            const uint8_t waiting = after_save_;
            after_save_ = 0;
            if (received.failed_track < 16 && received.error != PROJECT_OK)
                std::snprintf(message_,
                              sizeof(message_),
                              "Track %u: %s",
                              received.failed_track + 1,
                              errorText(received.error));
            else
                std::snprintf(message_, sizeof(message_), "%s", errorText(received.error));
            if (received.error == PROJECT_UNSAVED &&
                (received.completed_op == PROJECT_LOAD || received.completed_op == PROJECT_NEW)) {
                // Edits arrived after the view was read: ask again rather than guess.
                unsaved_ = received.completed_op;
            } else if (waiting && ProjectSaveAllowsContinuing(received.error)) {
                // The Save the Load / New waited for has finished: the Project is clean now.
                send(waiting, 0);
            } else if (waiting) {
                std::snprintf(message_,
                              sizeof(message_),
                              "Save failed, so nothing was %s. %s",
                              waiting == PROJECT_LOAD ? "loaded" : "cleared",
                              errorText(received.error));
            }
        }
        if (changed)
            UINavigator::instance().refreshSoftkeys();
    }
    if (valid_ && static_cast<uint32_t>(lv_tick_get() - received_at_) >= 1500) {
        valid_ = false;
        UINavigator::instance().refreshSoftkeys();
    }
    if (pending_id_ && valid_ && !status_.busy &&
        static_cast<uint32_t>(lv_tick_get() - pending_at_) > 10000) {
        pending_id_ = 0;
        std::snprintf(message_,
                      sizeof(message_),
                      "Operation not confirmed. Check the last file before retrying.");
        UINavigator::instance().refreshSoftkeys();
    }
    if (picked_ && ready()) {
        // Back from the list with a fresh status: ask about unsaved changes, then load.
        picked_ = false;
        choose(PROJECT_LOAD);
    } else if (picked_ && static_cast<uint32_t>(lv_tick_get() - picked_at_) > 5000) {
        picked_ = false;
        std::snprintf(message_, sizeof(message_), "Load not started. Choose the Project again.");
        UINavigator::instance().refreshSoftkeys();
    }
    if (alive_ && static_cast<uint32_t>(lv_tick_get() - requested_at_) >= 300)
        read();
    render();
}
void UIProjectFilesPage::render() {
    char last[128];
    std::snprintf(last,
                  sizeof(last),
                  "Last saved/loaded: %s%s",
                  valid_ && status_.name[0] ? status_.name : "none",
                  !valid_ || !status_.dirty               ? ""
                  : status_.dirty == PROJECT_DIRTY_SOUNDS ? "   (unsaved sound changes)"
                  : status_.dirty == PROJECT_DIRTY_SEQUENCE
                      ? "   (unsaved sequence changes)"
                      : "   (unsaved sound and sequence changes)");
    label(last_, last);
    char progress[192];
    if (valid_ && status_.busy) {
        std::snprintf(progress,
                      sizeof(progress),
                      "%s Project... %u%%. Please wait.",
                      status_.active_op == PROJECT_SAVE_COPY || status_.active_op == PROJECT_SAVE
                          ? "Saving"
                          : "Loading",
                      status_.progress);
        label(hint_, progress);
    } else
        label(hint_, !alive_ ? "Audio engine disconnected" : message_);
    label(field_, field_text_[0] ? field_text_ : "Project name");
    if (confirm_ || unsaved_ || pending_id_ || (valid_ && status_.busy)) {
        lv_obj_add_state(field_, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(field_, LV_STATE_DISABLED);
    }
}
void UIProjectFilesPage::choose(uint8_t op) {
    if (!ready())
        return;
    if (op == PROJECT_SAVE) {
        // Overwrite the Project the session is: only a named Project can be saved in place.
        if (!ProjectIsNamed(status_)) {
            std::snprintf(
                message_, sizeof(message_), "This Project has no name yet. Use Save as...");
            render();
            return;
        }
        std::snprintf(name_, sizeof(name_), "%s", status_.name);
        send(op, 0);
        return;
    }
    if (op == PROJECT_LOAD) {
        // Load takes the name the saved-Project list gave, not the typed field.
        std::snprintf(name_, sizeof(name_), "%s", picked_name_);
    } else if (op != PROJECT_NEW) {
        const auto* name = field_text_;
        if (!WaveX::PatternFile::ValidName(name)) {
            std::snprintf(message_, sizeof(message_), "%s", errorText(PROJECT_BAD_NAME));
            render();
            return;
        }
        std::snprintf(name_, sizeof(name_), "%s", name);
    } else
        name_[0] = 0;
    if (op == PROJECT_SAVE_COPY) {
        send(op, 0);
        return;
    }
    if (ProjectNeedsUnsavedPrompt(status_)) {
        // The Daisy owns the unsaved state; ask Save / Discard / Cancel before anything is lost.
        unsaved_ = op;
        std::snprintf(message_,
                      sizeof(message_),
                      "%s Save the current Project first, discard the changes, or cancel?",
                      status_.dirty == PROJECT_DIRTY_SOUNDS ? "There are unsaved sound changes."
                      : status_.dirty == PROJECT_DIRTY_SEQUENCE
                          ? "There are unsaved sequence changes."
                          : "There are unsaved sound and sequence changes.");
        render();
        UINavigator::instance().refreshSoftkeys();
        return;
    }
    confirm_ = op;
    std::snprintf(
        message_,
        sizeof(message_),
        "%s",
        op == PROJECT_LOAD
            ? "Load this Project and replace the current sounds and sequence? Playback stops."
            : "Start an empty sequence? This stops playback and clears Track assignments, "
              "Patterns, Songs and mixer settings. The current sounds are kept.");
    render();
    UINavigator::instance().refreshSoftkeys();
}
// The user's answer to the unsaved-changes question.
void UIProjectFilesPage::answer(WaveX::Protocol::UnsavedChoice choice) {
    const uint8_t op = unsaved_;
    if (!op || !ready())
        return;
    switch (ResolveUnsaved(choice, status_)) {
        case UnsavedAction::Abort:
            unsaved_ = 0;
            std::snprintf(
                message_, sizeof(message_), "Cancelled. The current Project is unchanged.");
            break;
        case UnsavedAction::GoDiscarding:
            unsaved_ = 0;
            send(op, PROJECT_DISCARD_CHANGES);
            return;
        case UnsavedAction::SaveThenGo:
            unsaved_ = 0;
            after_save_ = op;
            std::snprintf(name_save_, sizeof(name_save_), "%s", status_.name);
            sendSave(PROJECT_SAVE, name_save_);
            return;
        case UnsavedAction::SaveAsThenGo:
            // Never saved: it needs a name before anything can be replaced.
            naming_for_save_ = true;
            std::snprintf(message_, sizeof(message_), "Name the current Project to save it.");
            openNameSheet();
            return;
    }
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIProjectFilesPage::sendSave(uint8_t op, const char* name) {
    if (!ready())
        return;
    ProjectOpMessage request;
    request.request_id = nextId();
    request.op = op;
    detail::CopyWireString(request.name, sizeof(request.name), name);
    if (inter_mcu_send_project_op(request) != ESP_OK) {
        after_save_ = 0;
        std::snprintf(message_, sizeof(message_), "Link busy. Try again.");
    } else {
        pending_id_ = read_id_ = request.request_id;
        pending_at_ = requested_at_ = lv_tick_get();
        std::snprintf(message_, sizeof(message_), "Saving the current Project...");
    }
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIProjectFilesPage::send(uint8_t op, uint8_t flags) {
    if (!ready())
        return;
    ProjectOpMessage request;
    request.request_id = nextId();
    request.op = op;
    request.flags = flags;
    detail::CopyWireString(request.name, sizeof(request.name), name_);
    confirm_ = 0;
    if (inter_mcu_send_project_op(request) != ESP_OK) {
        std::snprintf(message_, sizeof(message_), "Link busy. Try again.");
    } else {
        pending_id_ = read_id_ = request.request_id;
        pending_at_ = requested_at_ = lv_tick_get();
        std::snprintf(
            message_,
            sizeof(message_),
            "%s",
            op == PROJECT_SAVE_COPY || op == PROJECT_SAVE ? "Saving..." : "Applying Project...");
    }
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIProjectFilesPage::browseLoad() {
    if (!ready())
        return;
    static const SavedFileListConfig config = {"Load Project",
                                               "Choose a saved Project to load",
                                               "No saved Projects yet. Use Save as...",
                                               "/wavex/projects",
                                               ".wxp",
                                               BrowseFilter::Projects};
    UINavigator::instance().push(createSavedFileListPage(
        config,
        [this](const char* name) {
            std::snprintf(picked_name_, sizeof(picked_name_), "%s", name);
            picked_ = true;
            picked_at_ = lv_tick_get();
        },
        list_index_));
}
void UIProjectFilesPage::cancel() {
    confirm_ = unsaved_ = after_save_ = 0;
    std::snprintf(message_, sizeof(message_), "Cancelled. The current Project is unchanged.");
    render();
    UINavigator::instance().refreshSoftkeys();
}
void UIProjectFilesPage::tick(lv_timer_t* timer) {
    static_cast<UIProjectFilesPage*>(lv_timer_get_user_data(timer))->service();
}
void UIProjectFilesPage::fieldEvent(lv_event_t* event) {
    auto* self = static_cast<UIProjectFilesPage*>(lv_event_get_user_data(event));
    if (self->ready() && !self->confirm_ && !self->unsaved_)
        self->openNameSheet();
}
void UIProjectFilesPage::openNameSheet() {
    if (sheet_.open())
        return;
    NameSheetConfig cfg;
    cfg.initial = field_text_;
    cfg.placeholder = "Project name";
    cfg.accepted = kNameSheetFileChars;
    cfg.max_len = sizeof(field_text_) - 1;
    sheet_ = nameSheetOpen(
        root_,
        cfg,
        [this](const char* text) {
            std::snprintf(field_text_, sizeof(field_text_), "%s", text);
            nameSheetClose(sheet_);
            if (naming_for_save_) {
                // Save as the typed name, then go on to the Load / New that asked.
                naming_for_save_ = false;
                if (!WaveX::PatternFile::ValidName(field_text_)) {
                    std::snprintf(message_, sizeof(message_), "%s", errorText(PROJECT_BAD_NAME));
                    unsaved_ = after_save_ ? after_save_ : unsaved_;
                } else {
                    after_save_ = unsaved_;
                    unsaved_ = 0;
                    std::snprintf(name_save_, sizeof(name_save_), "%s", field_text_);
                    sendSave(PROJECT_SAVE_COPY, name_save_);
                    return;
                }
            }
            render();
            UINavigator::instance().refreshSoftkeys();
        },
        [this] {
            // Cancelling the name leaves the question open.
            naming_for_save_ = false;
            nameSheetClose(sheet_);
            UINavigator::instance().refreshSoftkeys();
        });
    render();
    UINavigator::instance().refreshSoftkeys();
}
// The name field is this page's one selectable item: a push on either encoder opens it.
void UIProjectFilesPage::onInput(const InputEvent& event) {
    if (event.isPush() && !sheet_.open() && ready() && !confirm_ && !unsaved_)
        openNameSheet();
}
std::array<Softkey, NUM_SOFTKEYS> UIProjectFilesPage::getSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    if (sheet_.open()) {
        keys[0] = {"Cancel", [this] { nameSheetCancel(sheet_); }};
        keys[5] = {
            "Confirm", [this] { nameSheetConfirm(sheet_); }, true, "", false, SoftkeyRole::Primary};
        return keys;
    }
    if (unsaved_) {
        // Load / New would lose unsaved work: Save / Discard / Cancel.
        keys[0] = {"Cancel", [this] { cancel(); }};
        keys[1] = {"Discard",
                   [this] { answer(UnsavedChoice::Discard); },
                   ready(),
                   "Waiting for the audio engine"};
        keys[5] = {"Save",
                   [this] { answer(UnsavedChoice::Save); },
                   ready(),
                   "Waiting for the audio engine",
                   false,
                   SoftkeyRole::Primary};
    } else if (confirm_) {
        keys[0] = {"Cancel", [this] { cancel(); }};
        keys[5] = {"Confirm",
                   [this] { send(confirm_, 0); },
                   ready(),
                   "Waiting for the audio engine",
                   false,
                   SoftkeyRole::Primary};
    } else {
        // Save is the main commit (slot 5). The Shift row is empty: nothing here is rare.
        keys[1] = {"Save as...",
                   [this] { choose(PROJECT_SAVE_COPY); },
                   ready(),
                   "Waiting for the audio engine"};
        keys[2] = {"Load", [this] { browseLoad(); }, ready(), "Waiting for the audio engine"};
        keys[3] = {"New", [this] { choose(PROJECT_NEW); }, ready(), "Waiting for the audio engine"};
        keys[5] = {"Save",
                   [this] { choose(PROJECT_SAVE); },
                   ready() && ProjectIsNamed(status_),
                   ProjectIsNamed(status_) ? "Waiting for the audio engine"
                                           : "Not saved yet - use Save as",
                   false,
                   SoftkeyRole::Primary};
    }
    return keys;
}
size_t UIProjectFilesPage::consoleState(char* out, size_t cap, size_t len) {
    using namespace WaveX::Debug;
    len = AppendKvInt(out, cap, len, "projectready", ready());
    len = AppendKvInt(out, cap, len, "projectbusy", status_.busy);
    len = AppendKvInt(out, cap, len, "projectpending", pending_id_ != 0);
    len = AppendKvInt(out, cap, len, "projecterror", status_.error);
    len = AppendKvInt(out, cap, len, "projectop", status_.completed_op);
    len = AppendKvInt(out, cap, len, "projectconfirm", confirm_);
    len = AppendKvInt(out, cap, len, "projectunsaved", unsaved_);
    len = AppendKvInt(out, cap, len, "projectdirty", valid_ ? status_.dirty : 0);
    len = AppendKvText(out, cap, len, "projectmsg", message_);
    return AppendKvText(out, cap, len, "projectname", valid_ ? status_.name : "");
}
// NAME <text> fills the file name for Save as (or an open name sheet); SAVE / DISCARD / CANCEL
// answer the unsaved-changes question a Load or New raised.
bool UIProjectFilesPage::consoleCommand(const char* args, char* reply, size_t cap) {
    if (!args || !root_)
        return false;
    if (std::strcmp(args, "SAVE") == 0 || std::strcmp(args, "DISCARD") == 0 ||
        std::strcmp(args, "CANCEL") == 0) {
        if (!unsaved_ || sheet_.open())
            return false;
        answer(args[0] == 'S'   ? UnsavedChoice::Save
               : args[0] == 'D' ? UnsavedChoice::Discard
                                : UnsavedChoice::Cancel);
        std::snprintf(reply, cap, "ok");
        return true;
    }
    if (std::strncmp(args, "NAME ", 5))
        return false;
    if (sheet_.open())
        lv_textarea_set_text(sheet_.input, args + 5);
    else if (ready() && !confirm_ && !unsaved_) {
        std::snprintf(field_text_, sizeof(field_text_), "%s", args + 5);
        render();
    } else
        return false;
    std::snprintf(reply, cap, "ok");
    return true;
}
std::shared_ptr<UIPage> createProjectFilesPage() {
    return std::make_shared<UIProjectFilesPage>();
}
}  // namespace wavex_ui
