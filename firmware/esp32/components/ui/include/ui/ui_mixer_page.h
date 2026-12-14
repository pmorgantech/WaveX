#pragma once
#include "scene_snapshots.h"
#include "track_page_model.h"
#include "ui_page.h"

namespace wavex_ui {
class UIMixerPage : public UIPage {
   public:
    const char* name() const override { return "Mixer"; }
    void onEnter(lv_obj_t*) override;
    void onExit() override;
    void onTrackChanged() override;
    void onInput(const InputEvent&) override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override;
    size_t consoleState(char*, size_t, size_t) override;
    bool consoleCommand(const char*, char*, size_t) override;

   private:
    struct Strip {
        UIMixerPage* owner = nullptr;
        uint8_t index = 0;
        TrackMixModel model;
        uint32_t accepted_at = 0;
        lv_obj_t* card = nullptr;
        lv_obj_t* rail = nullptr;
        lv_obj_t* title = nullptr;
        lv_obj_t* inst = nullptr;  // bound Voice name, nullptr for Master
        lv_obj_t* slider = nullptr;
        lv_obj_t* level = nullptr;
        lv_obj_t* meter = nullptr;
        lv_obj_t* pan = nullptr;
        lv_obj_t* pan_label = nullptr;
        lv_obj_t* pan_track = nullptr;
        lv_obj_t* pan_marker = nullptr;
        lv_obj_t* mute = nullptr;
        lv_obj_t* solo = nullptr;
    };
    std::array<Strip, 9> strips_{};
    // Scenes view: a panel of the eight Scene slots over the strips (the encoders and a tap
    // choose the slot; there are no < Slot / Slot > keys).
    struct SceneButton {
        UIMixerPage* owner = nullptr;
        uint8_t slot = 0;
        lv_obj_t* button = nullptr;
        lv_obj_t* label = nullptr;
    };
    std::array<SceneButton, SceneSnapshots::kSlots> scene_buttons_{};
    lv_obj_t* scenes_panel_ = nullptr;
    bool scenes_view_ = false;
    lv_obj_t* hint_ = nullptr;
    lv_timer_t* timer_ = nullptr;
    uint16_t track_w_ = 0;  // Track strip card width, cached for pan-marker math in render()
    uint8_t first_ = 0, selected_ = 0, poll_ = 0;
    bool pan_focus_ = false, alive_ = false, pending_ = false, solo_sync_ = false;
    uint32_t sent_at_ = 0, meter_sub_at_ = 0, soft_state_ = UINT32_MAX;
    uint8_t track(uint8_t index) const;
    void reset();
    void service();
    void render();
    void read();
    void select(uint8_t);
    bool set(uint8_t, uint8_t, uint16_t);
    bool solo(uint8_t);
    void clearSolos();
    void adjust(int);
    void walk(int delta);  ///< NAV_A: the next strip, Tracks then Master
    void showScenes(bool on);
    void buildScenesPanel();
    void page();
    void sceneOp(int which);  ///< 0 Store, 1 Recall, 2 Clear
    void stepScene(int delta);
    SceneSnapshots scenes_;
    static void event(lv_event_t*);
    static void tick(lv_timer_t*);
};
std::shared_ptr<UIPage> createMixerPage();
}  // namespace wavex_ui
