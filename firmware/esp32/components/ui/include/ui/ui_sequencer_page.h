#pragma once
#include "components/ui_value_tile.h"
#include "config/hardware_config.h"
#include "sequencer_grid_model.h"
#include "ui_page.h"

namespace wavex_ui {
class UISequencerPage : public UIPage {
   public:
    const char* name() const override { return "Sequencer"; }
    const char* contextLine() const override { return context_; }
    HeaderStatus headerStatus() const override;
    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    void onTrackChanged() override;
    PanelPageLeds panelLeds() const override;
    void onInput(const InputEvent& event) override;
    EncoderBindings encoderBindings() override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override;
    size_t consoleState(char* out, size_t cap, size_t len) override;
    bool consoleCommand(const char* args, char* reply, size_t cap) override;

   private:
    struct Cell {
        UISequencerPage* owner = nullptr;
        lv_obj_t* button = nullptr;  ///< draws its step number and lock dot itself
        uint8_t row = 0, column = 0;
        uint8_t number = 0;  ///< step number shown, 1-based
        uint32_t drawn = UINT32_MAX;
        uint8_t fill_kind = 0xff;    ///< which shared fill style is currently applied
        uint8_t border_kind = 0xff;  ///< 0 none, 1 playhead/held (FG), 2 selected cursor (DIM)
        bool dimmed = false;         ///< LV_OPA_50 applied (a muted row)
    };
    static void cellEvent(lv_event_t* event);
    static void rowEvent(lv_event_t* event);
    static void timerEvent(lv_timer_t* timer);
    static void onStepChip(void* user, uint32_t index);
    // kind: 0 = base only, 1 = alt fill, 2 = active (selected row), 3 =
    // active (other row). Private because Cell is private; defined next to
    // render() in the .cpp, not in the anonymous namespace.
    static void setCellKind(Cell& cell, uint8_t kind);
    // kind: 0 none, 1 playhead/held border, 2 selected-cursor border.
    static void setCellBorderKind(Cell& cell, uint8_t kind);
    void syncStepChips();
    void service();
    void render();
    void requestRow(uint8_t row);
    void window(uint8_t track, uint8_t step);
    void focus(uint8_t track, uint8_t step);
    void toggle(uint8_t row, uint8_t column);
    // Kit view (Voice/Preset roadmap Stage 4). When the focused Track's Voice
    // is a kit the four grid rows are four of its sixteen pads and the data
    // comes from that one Track's row of the model. The decision lives in
    // trackIsKit() (ui/track_kind.h) so Stage 6 can move it to the Preset type.
    bool refreshKind();
    uint8_t padBase() const { return static_cast<uint8_t>(selected_pad_ / 4 * 4); }
    uint8_t padOf(uint8_t row) const { return static_cast<uint8_t>(padBase() + row); }
    uint8_t cursorRow() const;            ///< grid row holding the cursor cell
    uint8_t rowTrack(uint8_t row) const;  ///< Track a grid row edits
    uint8_t rowData(uint8_t row) const;   ///< model row holding a grid row's steps
    bool cellOn(uint8_t row, uint8_t column) const;
    void togglePad(uint8_t row, uint8_t column);
    void movePad(int delta);
    void moveRow(int delta);
    void requestPadVelocities();
    void servicePadVelocities();
    bool padVelocity(uint8_t pad, uint8_t& velocity) const;
    bool edit(const WaveX::Protocol::SeqPatternOpMessage& message);
    void adjust(uint8_t parameter, int delta);
    void stop();
    bool clockSource(uint8_t source);
    void clearRow();
    // Solo is frontend-owned: it sends one MIX_OP_SET_SOLO_MASK so the
    // engine never passes through a wrong intermediate mute set. The state
    // outlives this page object (see the file-scope holder in the .cpp) and
    // is re-sent whenever the link comes up, so the picture and the mask
    // cannot drift apart across page visits or a reboot of either board.
    void solo(uint8_t track);
    bool soloed(uint8_t track) const;
    bool soloActive() const;
    void lockMode(bool enabled);
    void adjustLock(uint8_t parameter, int delta);
    void heldLock(uint8_t slot, int delta);
    Cell* held_cell_ = nullptr;
    uint32_t held_epoch_ = 0;
    uint8_t held_track_ = 0, held_step_ = 0;
    bool holding() const;
    bool setLock(uint8_t id, uint16_t value);
    void renderLocks();
    uint8_t selectedRow() const;
    bool editable() const;
    bool valueStep(SequencerGridModel::Step& step) const;

#if WAVEX_UI_LATENCY_PROFILE_ENABLED
    // All accesses occur in the serialized UI domain. No logging on the path.
    struct LatencyTrace {
        uint32_t sequence = 0, request_id = 0, pixels = 0;
        uint8_t row = 0, column = 0;
        bool expected_on = false;
        int64_t pressed_us = 0, released_us = 0, sent_us = 0;
        int64_t accepted_us = 0, refreshed_us = 0;
    } latency_;
    uint32_t refresh_pixels_ = 0;
    static void refreshEvent(lv_event_t* event);
#endif
    SequencerGridModel model_;
    Cell cells_[4][16]{};
    Cell row_context_[4]{};
    lv_obj_t* row_buttons_[4]{};
    lv_obj_t* row_labels_[4]{};
    lv_obj_t* row_details_[4]{};
    uint8_t drawn_rows_[4]{};
    lv_obj_t* hint_ = nullptr;
    lv_timer_t* timer_ = nullptr;
    uint8_t drawn_step_chip_count_ = 0xff;
    uint8_t drawn_step_chip_active_ = 0xff;
    ValueTile tiles_[7]{};
    WaveX::Protocol::SeqPatternSyncMessage settings_{};
    WaveX::Protocol::SeqPlayheadMessage playhead_{};
    uint8_t selected_step_ = 0;
    uint8_t selected_pad_ = 0;  ///< kit view cursor pad, 0..15
    bool kit_view_ = false;
    // Per-pad velocities of the selected step, read with the single-step
    // message; the 16-step page carries only the pad masks.
    uint8_t pad_velocity_[16]{};
    uint16_t pad_velocity_mask_ = 0;
    bool pad_velocity_valid_ = false;
    uint32_t pad_request_id_ = 0, pad_read_at_ = 0, binding_read_at_ = 0;
    uint8_t next_row_ = 0;
    uint32_t requested_at_ = 0;
    bool link_alive_ = false;
    bool clear_armed_ = false;
    bool locks_mode_ = false;
    uint8_t lock_slot_ = 0;
    uint8_t lock_field_ = 0;  ///< Locks: the card NAV_B turns - 0 slot, 1 parameter, 2 value
    uint8_t drawn_lock_slot_ = 0xff;
    char context_[96]{};
};
std::shared_ptr<UIPage> createSequencerPage();
}  // namespace wavex_ui
