#pragma once
#include "components/ui_controls.h"
#include "track_page_model.h"
#include "ui_page.h"
namespace wavex_ui {
class UITrackPage : public UIPage {
   public:
    const char* name() const override { return "Track setup"; }
    void onEnter(lv_obj_t*) override;
    void onExit() override;
    void onTrackChanged() override;
    void onInput(const InputEvent&) override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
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
        lv_obj_t* meter = nullptr;  // per-track peak; MIX_OP_SUB_METERS lease, see onEnter/onExit
    };
    std::array<Cell, 16> cells_{};
    TrackPageModel model_;
    // MIDI INPUT is a stepper and PROGRAM CHANGE a toggle (docs/ui-design-constraints.md
    // control picker: two values -> toggle, a channel number -> stepper). Level, pan
    // and mute are the Mixer's (Stage 7b); this page is Track setup.
    Stepper midi_stepper_;
    Toggle pc_toggle_;
    lv_obj_t* midi_card_ = nullptr;
    lv_obj_t* midi_caps_ = nullptr;
    lv_obj_t* midi_badge_ = nullptr;
    lv_obj_t* pc_card_ = nullptr;
    lv_obj_t* pc_caps_ = nullptr;
    lv_obj_t* pc_badge_ = nullptr;
    lv_obj_t* pc_label_ = nullptr;
    lv_obj_t* preset_card_ = nullptr;
    lv_obj_t* preset_caps_ = nullptr;
    lv_obj_t* preset_label_ = nullptr;
    uint8_t control_ = 0;  // MIDI / Program Change: shared touch and encoder focus.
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
