#pragma once
#include "components/ui_controls.h"
#include "components/ui_value_tile.h"
#include "track_page_model.h"
#include "ui_page.h"
namespace wavex_ui {
class UITrackPage : public UIPage {
   public:
    const char* name() const override { return "Project"; }
    void onEnter(lv_obj_t*) override;
    void onExit() override;
    void onTrackChanged() override;
    void onInput(const InputEvent&) override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override;
    size_t consoleState(char*, size_t, size_t) override;
    bool consoleCommand(const char*, char*, size_t) override;

   private:
    // One card per Track, all sixteen visible at once (WaveX UI v2 project.html
    // mock: a 4x4 grid replaces the old 8-per-view + first_ paging window).
    struct Cell {
        UITrackPage* owner = nullptr;
        uint8_t index = 0;
        lv_obj_t* card = nullptr;
        lv_obj_t* number = nullptr;
        lv_obj_t* inst = nullptr;
        lv_obj_t* info = nullptr;
        lv_obj_t* mute_chip = nullptr;
        lv_obj_t* meter = nullptr;  // per-track peak; MIX_OP_SUB_METERS lease, see onEnter/onExit
    };
    std::array<Cell, 16> cells_{};
    TrackPageModel model_;
    // LEVEL and PAN keep the value-tile shape; MIDI INPUT and MUTE are custom
    // cards around a stepper/toggle (see docs/ui-design-constraints.md control
    // picker: two values -> toggle, a channel/slot number -> stepper).
    ValueTile level_, pan_;
    Stepper midi_stepper_;
    Toggle mute_toggle_;
    lv_obj_t* midi_card_ = nullptr;
    lv_obj_t* midi_caps_ = nullptr;
    lv_obj_t* midi_badge_ = nullptr;
    lv_obj_t* mute_card_ = nullptr;
    lv_obj_t* mute_caps_ = nullptr;
    lv_obj_t* mute_badge_ = nullptr;
    lv_obj_t* mute_label_ = nullptr;
    lv_obj_t* pan_center_ = nullptr;  // fixed centre tick on the PAN bar's track
    TrackMixModel mix_;
    uint32_t mix_read_at_ = 0, mix_accepted_at_ = 0;
    bool mix_pending_ = false;
    uint8_t control_ = 0;  // MIDI / level / pan / mute: shared touch and encoder focus.
    void readMix();
    void serviceMix();
    void setMix(uint8_t op, uint16_t value);
    void adjustMix(uint8_t op, int delta);
    void focusControl(uint8_t control);
    static void controlEvent(lv_event_t* event);
    lv_obj_t* hint_ = nullptr;
    lv_timer_t* timer_ = nullptr;
    // Bounded-cadence round robin (one request per 100ms tick) that keeps all
    // sixteen cards' bindings fresh; the selected Track's binding is also
    // requested immediately on select(), as before.
    uint8_t binding_poll_ = 0;
    uint32_t meter_sub_at_ = 0;  // MIX_OP_SUB_METERS renewal, mirrors UIMixerPage
    uint32_t read_id_ = 0, read_at_ = 0, accepted_at_ = 0, soft_state_ = UINT32_MAX;
    bool pending_ = false, alive_ = false;
    void select(uint8_t);
    void setMidi(uint8_t);
    void setProgramChange(bool);
    void adjust(int);
    void read();
    void service();
    void render();
    static void tick(lv_timer_t*);
    static void choose(lv_event_t*);
};
std::shared_ptr<UIPage> createTrackPage();
}  // namespace wavex_ui
