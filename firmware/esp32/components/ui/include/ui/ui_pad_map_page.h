#pragma once
#include "components/ui_controls.h"
#include "components/ui_name_sheet.h"
#include "components/ui_value_tile.h"
#include "key_map_model.h"
#include "map_assignment_model.h"
#include "spi_protocol/protocol.h"
#include "ui_page.h"

namespace wavex_ui {
class UIPadMapPage : public UIPage {
   public:
    explicit UIPadMapPage(bool keyboard = false,
                          uint16_t assign_sample = 0,
                          bool follow_mode = false)
        : keyboard_(keyboard), assign_sample_(assign_sample), follow_mode_(follow_mode) {}
    const char* name() const override { return keyboard_ ? "Key Map" : "Pad Map"; }
    const char* contextLine() const override { return context_; }
    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    void onTrackChanged() override;
    // Back (key or icon) waits for an in-flight sample assignment.
    bool canLeave() override {
        return !pending_id_ && !assignments_.Active() &&
               (!card_picker_ || card_picker_->canLeave());
    }
    void onInput(const InputEvent& event) override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override;
    size_t consoleState(char* out, size_t cap, size_t len) override;
    bool consoleCommand(const char* args, char* reply, size_t cap) override;

   private:
    void renderKeys();
    void renderZoneMap();
    void adjustKey(uint8_t field, int delta);
    void applyKeys();
    bool sendKey(WaveX::Protocol::VoiceKeyMapOpMessage request);
    bool keyDirty() const { return keyboard_ && key_model_.Dirty(); }
    uint8_t newOp() const {
        return keyboard_ ? WaveX::Protocol::VOICE_OP_NEW_KEYBOARD : WaveX::Protocol::VOICE_OP_NEW;
    }
    uint16_t selectedSample() const {
        return keyboard_ ? key_model_.Draft().sample_id : map_.pads[selected_].sample_id;
    }
    bool keyboard_;
    const uint16_t assign_sample_;
    KeyMapModel key_model_;
    ValueTile key_tiles_[5]{};
    enum class View { Pads, Names, Samples, ConfirmNew, ConfirmMode };

    /// One grid cell: a pad card (Pad Map) or a zone row (Key Map). `label`
    /// is the pad number / zone chip, `label2` the note name / sample name,
    /// `label3` the sample name / key-velocity range - reused per mode so
    /// the two 4x4/8-row grids share one construction and selection path.
    struct Cell {
        UIPadMapPage* owner = nullptr;
        uint8_t index = 0;
        lv_obj_t* object = nullptr;
        lv_obj_t* label = nullptr;
        lv_obj_t* label2 = nullptr;
        lv_obj_t* label3 = nullptr;
        uint16_t sample = 0;
    };
    static void padEvent(lv_event_t*);
    static void sampleEvent(lv_event_t*);
    static void tick(lv_timer_t*);
    void service();
    void openProcess();
    void render();
    void read();
    bool send(WaveX::Protocol::VoiceOpMessage request);
    void select(uint8_t pad, bool audition);
    void setPad(uint16_t sample, uint8_t choke);
    void showNames(uint8_t op);
    void acceptName();
    void showSamples(uint16_t first = 0);
    void closeOverlay();
    void changeSample();
    void newVoice();
    void auditionSelected();
    void adjustChoke(int dir);
    void inputSamples(const InputEvent& event);
    void fillPads();
    void newKit();
    bool quick_kit_ = false, fill_after_new_ = false;
    void showCardSamples();
    std::shared_ptr<UIPage> card_picker_;
    uint16_t card_sample_ = 0;
    uint32_t card_revision_ = 0, card_epoch_ = 0;
    bool card_done_ = false;
    void requestMode(bool keyboard);
    void rebuild(bool keyboard);
    void startAssignments();
    void serviceAssignments();
    void chooseSample(uint16_t sample);
    MapAssignmentModel assignments_;
    bool multiple_ = false, spread_keys_ = true, follow_mode_ = false, mode_pending_ = false;
    lv_obj_t* picker_hint_ = nullptr;
    bool editable() const;
    void bindVoice();
    bool cursorMoved() const;
    bool canCreate() const;
    void finishNew(const WaveX::Protocol::VoiceZoneSyncMessage& created);
    const char* withHint(const char* message) const;
    uint8_t voice_slot_ = 0xFF;  ///< cursor Voice the models were Reset to
    uint32_t voice_id_ = 0;
    bool new_pending_ = false;  ///< a Track-addressed New awaits the reply naming the new Voice
    Cell pads_[16]{}, choices_[8]{};

    // Pad Map inspector (right, 420 px).
    lv_obj_t* inspector_ = nullptr;
    lv_obj_t* pad_heading_ = nullptr;  ///< "Pad NN"
    lv_obj_t* pad_note_ = nullptr;     ///< "C2 / note 36"
    lv_obj_t* sample_name_ = nullptr;  ///< SAMPLE row value
    lv_obj_t* sample_change_ = nullptr;
    Stepper choke_stepper_{};

    // Key Map zone list (left, 360 px) and zone map (right).
    lv_obj_t* zones_range_ = nullptr;     ///< "1-8 of 32"
    lv_obj_t* zone_map_panel_ = nullptr;  ///< ZONE MAP card
    lv_obj_t* zone_map_label_ = nullptr;  ///< "zone N"
    lv_obj_t* zone_map_area_ = nullptr;   ///< the plotted rectangle's parent
    lv_obj_t* zone_rect_ = nullptr;       ///< key range x velocity range
    lv_obj_t* zone_root_line_ = nullptr;
    lv_obj_t* zone_root_label_ = nullptr;  ///< "root C4"

    lv_obj_t* overlay_ = nullptr;  ///< Samples picker only; Names uses name_sheet_
    NameSheet name_sheet_{};
    lv_obj_t* hint_ = nullptr;  ///< the one status/hint line above the softkeys
    lv_timer_t* timer_ = nullptr;
    WaveX::Protocol::VoiceZoneSyncMessage map_{};
    View view_ = View::Pads;
    uint8_t selected_ = 0, name_op_ = 0;
    bool save_with_samples_ = false;
    uint16_t sample_first_ = 0, sample_total_ = 0, sample_cursor_ = 0;
    uint32_t read_id_ = 0, pending_id_ = 0, requested_at_ = 0, pending_at_ = 0;
    bool valid_ = false, alive_ = false, failed_ = false;
    char message_[160]{}, context_[96]{};
};
std::shared_ptr<UIPage> createSampleAssignmentPage(uint16_t sample);
std::shared_ptr<UIPage> createPadMapPage();
std::shared_ptr<UIPage> createSampleMapPage();
std::shared_ptr<UIPage> createKeyMapPage();
}  // namespace wavex_ui
