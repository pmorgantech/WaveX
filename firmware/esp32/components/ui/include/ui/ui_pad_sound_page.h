#pragma once
#include "components/ui_value_tile.h"
#include "pad_sound_model.h"
#include "ui_page.h"

namespace wavex_ui {
class UIPadSoundPage : public UIPage {
   public:
    explicit UIPadSoundPage(uint8_t pad) : pad_(pad) {}
    const char* name() const override { return "Pad Sound"; }
    const char* contextLine() const override { return context_; }
    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    void onTrackChanged() override;
    bool canLeave() override { return !model_.Pending(); }  // Back waits for an applying edit
    void onInput(const InputEvent& event) override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    size_t consoleState(char* out, size_t cap, size_t len) override;
    bool consoleCommand(const char* args, char* reply, size_t cap) override;

   private:
    void service();
    void resetModel();
    void read();
    void render();
    void adjust(uint8_t field, int delta);
    void select(int delta);
    void focus(uint8_t field);
    void audition();
    static void tick(lv_timer_t* timer);
    PadSoundModel model_;
    ValueTile tiles_[PadSoundModel::kFields]{};
    ValueTile pad_tile_{};  ///< the eighth grid cell: the pad number
    lv_obj_t* status_ = nullptr;
    lv_timer_t* timer_ = nullptr;
    uint8_t pad_ = 0, focus_ = 0;
    uint8_t voice_slot_ = 0xFF;  ///< cursor Voice the model was Reset to
    uint32_t voice_id_ = 0;
    uint32_t read_at_ = 0, pending_at_ = 0;
    uint32_t softkey_state_ = UINT32_MAX;
    bool alive_ = false, timed_out_ = false;
    char context_[96]{};
};
std::shared_ptr<UIPage> createPadSoundPage(uint8_t pad);
}  // namespace wavex_ui
