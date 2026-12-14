#pragma once
#include "spi_protocol/protocol.h"
#include "ui_name_sheet.h"
#include "ui_page.h"

#include "spi_protocol/project_flow.hpp"
namespace wavex_ui {
class UIProjectFilesPage : public UIPage {
   public:
    const char* name() const override { return "Project Files"; }
    const char* contextLine() const override { return "Save, or load a saved Project from a list"; }
    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    void onInput(const InputEvent& event) override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    size_t consoleState(char* out, size_t cap, size_t len) override;
    bool consoleCommand(const char* args, char* reply, size_t cap) override;

   private:
    static void tick(lv_timer_t*);
    static void fieldEvent(lv_event_t*);
    void service();
    void read();
    void render();
    bool ready() const;
    void choose(uint8_t op);
    void send(uint8_t op, uint8_t flags);
    void sendSave(uint8_t op, const char* name);
    void answer(WaveX::Protocol::UnsavedChoice choice);
    void cancel();
    void openNameSheet();
    void browseLoad();
    lv_obj_t* field_ = nullptr;
    lv_obj_t* hint_ = nullptr;
    lv_obj_t* last_ = nullptr;
    lv_timer_t* timer_ = nullptr;
    NameSheet sheet_;
    WaveX::Protocol::ProjectStatusMessage status_{};
    uint32_t read_id_ = 0, pending_id_ = 0, requested_at_ = 0, pending_at_ = 0, received_at_ = 0,
             seen_read_id_ = 0;
    bool alive_ = false, valid_ = false;
    // confirm_: Load / New awaiting "Confirm" (nothing unsaved). unsaved_: Load / New awaiting
    // Save / Discard / Cancel because the Daisy reports unsaved changes. after_save_: the
    // Load / New to send once the Save it waited for has finished.
    uint8_t confirm_ = 0, unsaved_ = 0, after_save_ = 0;
    bool naming_for_save_ = false;
    // Load: the file chosen on the saved-Project list page, waiting for a fresh status read
    // before the usual unsaved-changes / confirm question. Survives this page's exit.
    bool picked_ = false;
    uint32_t picked_at_ = 0, list_index_ = 0;
    char picked_name_[24]{};
    char name_[24]{}, name_save_[24]{}, field_text_[24]{}, message_[192]{};
};
std::shared_ptr<UIPage> createProjectFilesPage();
}  // namespace wavex_ui
