#pragma once
#include "../../components/ui_controls.h"
#include "spi_protocol/protocol.h"
#include "ui_name_sheet.h"
#include "ui_page.h"

#include <array>
#include <functional>

namespace wavex_ui {
// Voices (UI v3): the Project's Voice Pool as a 4x4 grid of numbered
// slots on eight pages, like Banks (architecture.md §5.3). Commands name the
// sound they expect by identity and revision (MSG_POOL_OP), so a stale view is
// refused rather than acting on whatever now occupies a slot. Assign picks a
// Track and says what it replaces (it makes a one-ref Preset named after the
// sound and binds it; Stage 6a bridge); Remove and Copy over a sound ask first.
//
// A Bank holds Presets, not Voices (Stage 6c): Bank import and Save as Bank live
// on the Presets page. Import here fills an empty slot from a WXV/SFZ file only.
//
// Pick mode (Stage 6b): the Preset pages reuse this grid to choose a Voice. The
// page then offers only Cancel and Choose; Choose pops it and calls back with
// the Voice Pool slot.
class UIPoolPage : public UIPage {
   public:
    using PickCallback = std::function<void(uint8_t voice_slot)>;
    UIPoolPage() = default;
    UIPoolPage(PickCallback pick, const char* prompt);
    /// Pick mode browses without moving the cursor Voice; a chooser opened to change the
    /// cursor itself (Record's To Voice destination) asks Choose to set it.
    void setCursorOnChoose(bool on) { cursor_on_choose_ = on; }
    explicit UIPoolPage(const WaveX::Protocol::PresetEditOpMessage& target);
    bool canLeave() override;
    void onTrackChanged() override;
    static constexpr uint8_t kSlots = 128;
    static constexpr uint8_t kPageSlots = WaveX::Protocol::POOL_PAGE_SLOTS;
    static constexpr uint8_t kPages = WaveX::Protocol::POOL_PAGES;

    const char* name() const override { return "Voices"; }
    const char* contextLine() const override {
        return mode_ == Mode::Pick && prompt_[0] ? prompt_ : "The Project's 128 sounds";
    }
    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    void onInput(const InputEvent& event) override;
    bool canEdit() const override;
    bool onEdit() override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override;
    size_t consoleState(char* out, size_t cap, size_t len) override;
    bool consoleCommand(const char* args, char* reply, size_t cap) override;

   private:
    enum class Mode : uint8_t { Browse, Assign, Place, ConfirmRemove, ConfirmCopy, Import, Pick };
    enum class Sheet : uint8_t { None, Rename, NewKeys, NewKit };
    struct Cell {
        UIPoolPage* owner = nullptr;
        uint8_t index = 0;
        lv_obj_t* card = nullptr;
        lv_obj_t* number = nullptr;
        lv_obj_t* name = nullptr;
        lv_obj_t* state = nullptr;
    };

    static void tick(lv_timer_t*);
    static void cellClicked(lv_event_t*);
    void service();
    void readNext();
    void sendRead(uint8_t page);
    void absorb(const WaveX::Protocol::PoolPageMessage&);
    void finished(const WaveX::Protocol::PoolStatusMessage&);
    void syncCursor();
    void render();
    void renderInspector();
    void renderTracks();
    bool ready() const;
    bool known(uint8_t slot) const;
    const WaveX::Protocol::PoolPageEntry& at(uint8_t slot) const { return slots_[slot]; }
    bool occupied(uint8_t slot) const { return known(slot) && slots_[slot].id; }
    uint32_t trackSound(uint8_t track, bool* known_out) const;
    void focus(int slot);
    void showPage(uint8_t page);
    void setMode(Mode);
    void pickTrack(uint8_t track);
    void tapped(uint8_t slot);
    void stripTapped(uint8_t page);
    void send(WaveX::Protocol::PoolOpMessage& request, const char* doing);
    // Assign / Unassign go through the Preset Pool (ui/preset_bridge.h).
    void sendPreset(WaveX::Protocol::PresetOpMessage& request, const char* doing);
    void finishedPreset(const WaveX::Protocol::PresetStatusMessage&);
    void sendAssign();
    void sendCopy(bool confirmed);
    void sendMove();
    void sendRemove();
    void sendNamed(Sheet mode, const char* name);
    void openSheet(Sheet mode);
    size_t detailText(char* out, size_t cap) const;
    void setMessage(const char* text);
    bool servicePreview();
    bool sendPreview(uint8_t op);
    void cancelPreview();
    void previewKey(uint8_t key, bool down);
    void releasePreviewKeys();
    static void previewKeyEvent(lv_event_t*);
    struct PreviewKey {
        UIPoolPage* owner = nullptr;
        uint8_t key = 0;
        lv_obj_t* label = nullptr;
    };
    WaveX::Protocol::VoicePreviewOpMessage preview_target_{};
    uint32_t preview_pending_ = 0, preview_sent_ = 0, preview_epoch_ = 0;
    uint32_t preview_voice_id_ = 0, preview_revision_ = 0;
    uint8_t preview_op_ = 0, preview_slot_ = 255;
    uint16_t preview_held_ = 0;
    uint8_t preview_note_base_ = 60;
    bool preview_mode_ = false, preview_ready_ = false, preview_kit_ = false;
    std::array<PreviewKey, 12> preview_keys_{};

    lv_obj_t* inspector_ = nullptr;
    lv_obj_t* sound_label_ = nullptr;
    lv_obj_t* info_label_ = nullptr;
    lv_obj_t* count_label_ = nullptr;
    lv_obj_t* memory_bar_ = nullptr;
    lv_obj_t* memory_label_ = nullptr;
    lv_obj_t* detail_caption_ = nullptr;
    lv_obj_t* detail_label_ = nullptr;
    lv_obj_t* hint_ = nullptr;
    Segmented page_strip_{};  // touch route to the eight pages; the encoders cross them
    lv_timer_t* timer_ = nullptr;
    std::array<Segmented, 4> track_rows_{};
    NameSheet sheet_;
    std::array<Cell, kPageSlots> cells_{};
    std::array<WaveX::Protocol::PoolPageEntry, kSlots> slots_{};
    std::array<uint32_t, kPages> page_generation_{};  // 0: page never read
    uint32_t generation_ = 0;                         // newest seen from the Daisy
    uint8_t count_ = 0;
    WaveX::Protocol::SampleMemStatusMessage memory_{};
    bool memory_valid_ = false;
    uint32_t read_id_ = 0, seen_id_ = 0, requested_at_ = 0, received_at_ = 0;
    uint32_t memory_at_ = 0, bindings_at_ = 0;
    uint8_t read_page_ = 0;
    uint32_t pending_id_ = 0, pending_at_ = 0;
    uint8_t pending_op_ = 0;
    bool pending_preset_ = false;  // the pending command is a PresetOp
    bool alive_ = false;
    // inter_mcu_sample_session().epoch when the model was last read. A new Daisy
    // boot advances it, and the page rereads as it does on a reconnect.
    uint32_t backend_epoch_ = 0;
    bool cursor_pending_ = false;   // a Browse focus waits to move the cursor Voice
    bool removing_cursor_ = false;  // the pending Remove is of the cursor Voice
    uint8_t focus_ = 0, page_ = 0, source_ = 0, track_ = 0;
    Mode mode_ = Mode::Browse;
    PickCallback pick_;
    bool cursor_on_choose_ = false;
    char prompt_[64]{};
    Sheet sheet_mode_ = Sheet::None;
    char message_[240]{};
};
std::shared_ptr<UIPage> createPoolPage();
// A Voice chooser over the Pool grid; `chosen` runs after the page has closed.
std::shared_ptr<UIPage> createVoicePickerPage(UIPoolPage::PickCallback chosen, const char* prompt);
// The same chooser, whose Choose makes the focused Voice the cursor Voice.
std::shared_ptr<UIPage> createCursorVoicePickerPage(const char* prompt);
}  // namespace wavex_ui

namespace wavex_ui {
std::shared_ptr<UIPage> createVoicePreviewPickerPage(const WaveX::Protocol::PresetEditOpMessage&);
}
