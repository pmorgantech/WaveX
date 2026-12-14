#pragma once
#include "spi_protocol/protocol.h"
#include "ui_name_sheet.h"
#include "ui_page.h"
namespace wavex_ui {
class UIPatternFilesPage : public UIPage {
   public:
    const char* name() const override { return "Pattern Files"; }
    const char* contextLine() const override { return "Save, or load a saved pattern from a list"; }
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
    void send(uint8_t op);
    void cancel();
    void openNameSheet();
    void browseLoad();
    lv_obj_t* field_ = nullptr;
    lv_obj_t* hint_ = nullptr;
    lv_obj_t* last_ = nullptr;
    lv_timer_t* timer_ = nullptr;
    NameSheet sheet_;
    WaveX::Protocol::SeqFileStatusMessage status_{};
    uint32_t read_id_ = 0, pending_id_ = 0, requested_at_ = 0, pending_at_ = 0;
    bool alive_ = false, valid_ = false;
    uint8_t confirm_ = 0;
    // Load: the file chosen on the saved-Pattern list page, waiting for a fresh status read
    // before the confirm question. Survives this page's exit.
    bool picked_ = false;
    uint32_t picked_at_ = 0, list_index_ = 0;
    char picked_name_[24]{};
    char name_[24]{}, field_text_[24]{}, message_[192]{};
};
std::shared_ptr<UIPage> createPatternFilesPage();
}  // namespace wavex_ui
