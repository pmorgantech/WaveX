#pragma once
#include "allocation_model.h"
#include "components/ui_controls.h"
#include "ui/current_cursor.h"
#include "ui_page.h"
namespace wavex_ui {
class UIAllocationPage : public UIPage {
   public:
    explicit UIAllocationPage(uint8_t scope) : scope_(scope) {}
    const char* name() const override { return scope_ ? "Track Polyphony" : "Voice Polyphony"; }
    void onEnter(lv_obj_t*) override;
    void onExit() override;
    void onTrackChanged() override;
    bool canLeave() override { return !model_.Pending(); }  // Back waits for an applying edit
    void onInput(const InputEvent&) override;
    HeaderStatus headerStatus() const override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    size_t consoleState(char*, size_t, size_t) override;
    bool consoleCommand(const char*, char*, size_t) override;

   private:
    AllocationModel model_;
    // Four cards, in the mock's 2x2 reading order: SETTINGS FROM, PLAY MODE,
    // NOTE LIMIT, STEAL FROM - matching the existing field numbering (0..3)
    // that adjust()/onInput()/consoleCommand() already use.
    lv_obj_t* card_[4]{};
    lv_obj_t* badge_[4]{};
    lv_obj_t* desc_[4]{};
    Segmented seg_settings_{};  // field 0: Voice / Track override
    Segmented seg_mode_{};      // field 1: Poly / Mono
    Cycle cycle_limit_{};       // field 2: Auto, 1..8
    Segmented seg_steal_{};     // field 3: Own only / Own first / Any
    lv_obj_t* hint_ = nullptr;
    lv_timer_t* timer_ = nullptr;
    uint32_t read_at_ = 0, pending_at_ = 0, keys_ = UINT32_MAX;
    uint8_t scope_ = 0, focus_ = 1, header_state_ = 0xFF;
    bool alive_ = false, timed_out_ = false;
    // Sound scope edits the cursor Voice (voice_); the Track override has none.
    CursorObject voice_;
    bool off_track_ = false;
    void resetModel();
    bool noVoice() const;
    void read();
    void service();
    void render();
    void adjust(uint8_t, int);
    bool send(uint8_t op, WaveX::Allocation::Policy policy, bool inherit);
    static void tick(lv_timer_t*);
};
std::shared_ptr<UIPage> createAllocationPage(uint8_t scope);
}  // namespace wavex_ui
