#pragma once
#include "../../components/ui_controls.h"
#include "spi_protocol/protocol.h"
#include "ui/current_cursor.h"
#include "ui_name_sheet.h"
#include "ui_page.h"
#include "voice_name_cache.h"

#include <array>
#include <cstdint>
#include <memory>

namespace wavex_ui {
// Presets (Voice/Preset roadmap Stage 6b): the Project's Preset Pool as a 4x4
// grid of numbered slots on eight pages, built like the Voices page. A Preset
// stacks up to eight Voice refs; Tracks play Presets. Every command names the
// Preset it expects by identity and revision (MSG_PRESET_OP), so a stale view is
// refused rather than acting on whatever now occupies a slot. Assign picks a
// Track and says what it replaces; Remove names the Tracks that go silent.
// The page does not edit a Preset's contents: Edit opens the Preset editor.
// A Bank holds the Voice Pool and Preset Pool (Stage 7c): Import (Shift, or on an
// empty slot) opens the Banks grid. Save as Bank (Shift) opens the export mode: the
// whole set (every Preset and every Voice) or just the marked Presets with the Voices
// they name, written to a new Bank.
class UIPresetsPage : public UIPage {
   public:
    static constexpr uint8_t kSlots = 128;
    static constexpr uint8_t kPageSlots = WaveX::Protocol::PRESET_PAGE_SLOTS;
    static constexpr uint8_t kPages = WaveX::Protocol::PRESET_PAGES;

    // from_track: opened by the Track page's Assign, so start on the Preset the
    // current Track plays and say what Assign will do.
    explicit UIPresetsPage(bool from_track = false);

    const char* name() const override { return "Presets"; }
    const char* contextLine() const override { return context_; }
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
    enum class Mode : uint8_t { Browse, Assign, ConfirmRemove, Export };
    enum class Sheet : uint8_t { None, Rename, New, SaveBank, ExportMarked };
    struct Cell {
        UIPresetsPage* owner = nullptr;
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
    void absorb(const WaveX::Protocol::PresetPageMessage&);
    void finished(const WaveX::Protocol::PresetStatusMessage&);
    void serviceDetail();
    void syncCursor();
    void render();
    void renderInspector();
    void renderTracks();
    void refreshContext();
    bool ready() const;
    bool known(uint8_t slot) const;
    const WaveX::Protocol::PresetPageEntry& at(uint8_t slot) const { return slots_[slot]; }
    bool occupied(uint8_t slot) const { return known(slot) && slots_[slot].id; }
    void focus(int slot);
    void showPage(uint8_t page);
    void setMode(Mode);
    void pickTrack(uint8_t track);
    void tapped(uint8_t slot);
    void stripTapped(uint8_t page);
    void send(WaveX::Protocol::PresetOpMessage& request, const char* doing);
    void sendAssign();
    void sendNamed(Sheet mode, const char* name);
    void sendNewFromVoice(uint8_t voice_slot);
    void openSheet(Sheet mode);
    bool openEditor();
    void sendSaveBank(const char* name, bool marked);
    bool marked(uint8_t slot) const;
    void mark(uint8_t slot, bool on);
    uint8_t markedCount() const;
    void serviceBank();
    size_t detailText(char* out, size_t cap) const;
    size_t voicesText(char* out, size_t cap);
    void setMessage(const char* text);
    uint8_t firstFree() const;

    lv_obj_t* inspector_ = nullptr;
    lv_obj_t* preset_label_ = nullptr;
    lv_obj_t* info_label_ = nullptr;
    lv_obj_t* voices_caption_ = nullptr;
    lv_obj_t* voices_label_ = nullptr;
    lv_obj_t* tracks_caption_ = nullptr;
    lv_obj_t* tracks_label_ = nullptr;
    lv_obj_t* pool_caption_ = nullptr;
    lv_obj_t* count_label_ = nullptr;
    lv_obj_t* detail_caption_ = nullptr;
    lv_obj_t* detail_label_ = nullptr;
    lv_obj_t* hint_ = nullptr;
    Segmented page_strip_{};  // touch route to the eight pages; the encoders cross them
    lv_timer_t* timer_ = nullptr;
    std::array<Segmented, 4> track_rows_{};
    NameSheet sheet_;
    std::array<Cell, kPageSlots> cells_{};
    std::array<WaveX::Protocol::PresetPageEntry, kSlots> slots_{};
    std::array<uint32_t, kPages> page_generation_{};  // 0: page never read
    uint32_t generation_ = 0;                         // newest seen from the Daisy
    uint8_t count_ = 0;
    // The focused Preset's refs, read with MSG_PRESET_EDIT_OP (GET).
    WaveX::Protocol::PresetEditSyncMessage detail_{};
    uint32_t detail_request_ = 0, detail_at_ = 0;
    VoiceNameCache voice_names_;
    uint32_t read_id_ = 0, seen_id_ = 0, requested_at_ = 0, received_at_ = 0;
    uint32_t bindings_at_ = 0;
    uint8_t read_page_ = 0;
    uint32_t pending_id_ = 0, pending_at_ = 0;
    uint8_t pending_op_ = 0;
    // Save as Bank goes through the Bank owner, which needs the open Bank's revision.
    uint32_t bank_read_id_ = 0, export_id_ = 0, bank_at_ = 0;
    char export_name_[24]{};
    // Export mode: the Presets marked for Export selected. export_selection_ is what the
    // pending Save as Bank sends (all zero is the whole set).
    uint32_t marks_[4]{}, export_selection_[4]{};
    bool alive_ = false;
    // inter_mcu_sample_session().epoch when the model was last read. A new Daisy
    // boot advances it, and the page rereads as it does on a reconnect.
    uint32_t backend_epoch_ = 0;
    bool from_track_ = false;
    bool focus_pending_ = false;   // from_track_: still to land on the Track's Preset
    int16_t deferred_voice_ = -1;  // New from Voice: the picked Voice, sent once the view is fresh
    // Focus -> cursor: the Preset and its first ref's Voice move together (syncCursor).
    bool cursor_pending_ = false;
    bool voice_fill_ = false;  // the Voice id was unknown; fill it once the cache reads it
    uint8_t fill_slot_ = 0;
    CursorObject fill_preset_{};
    uint8_t focus_ = 0, page_ = 0, track_ = 0;
    Mode mode_ = Mode::Browse;
    Sheet sheet_mode_ = Sheet::None;
    char message_[240]{};
    char context_[64]{};
};
std::shared_ptr<UIPage> createPresetsPage(bool from_track = false);
}  // namespace wavex_ui
