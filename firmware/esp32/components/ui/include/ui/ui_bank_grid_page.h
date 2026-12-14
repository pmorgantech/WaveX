#pragma once
#include "../../components/ui_controls.h"
#include "spi_protocol/protocol.h"
#include "ui_name_sheet.h"
#include "ui_page.h"

#include "spi_protocol/project_flow.hpp"
#include <array>

namespace wavex_ui {
// Banks (UI v3, Bank 4.0): the open Bank file as a 4x4 grid of numbered Preset
// slots, eight pages, for selecting Presets to import into the Project's Preset
// Pool (architecture.md §5.3, roadmap decision 16). A Bank holds the Voice Pool and
// Preset Pool; importing a Preset copies the Voices it names into free Voice Pool
// slots. Add selected never replaces a working Preset; Replace selected and Replace
// whole set preview the Tracks they switch (Tracks keep their Preset slot numbers).
// Voices no selected Preset names stay in the Bank (the result says how many) unless
// Shift > Voices: All is on; Replace whole set always brings every Voice. Save as Bank
// writes the whole set (every Preset and every Voice) to a new Bank. Save copy
// duplicates the open Bank, optionally with its WAVs. Shift > Clear all... empties the
// Voice Pool and Preset Pool and unbinds every Track (Stage 8a, decision 23): it names
// the counts and the Tracks that go silent, and when the sounds are unsaved offers
// Save as Bank / Clear / Cancel (project_flow.hpp). Presets and Export marked (a subset
// Bank) are on the Presets tab.
class UIBankGridPage : public UIPage {
   public:
    // import_slot (from_presets only): when not kNoImportSlot, this page targets
    // one specific, chosen-empty Preset Pool slot (createBankImportPage) rather
    // than the ordinary multi-select Add/Replace flow - see importMode().
    static constexpr uint8_t kNoImportSlot = 0xFF;
    explicit UIBankGridPage(bool from_presets = false, uint8_t import_slot = kNoImportSlot)
        : from_presets_(from_presets), import_slot_(import_slot) {}
    static constexpr uint8_t kSlots = 128;
    static constexpr uint8_t kPageSlots = 16;
    static constexpr uint8_t kPages = kSlots / kPageSlots;

    const char* name() const override { return "Banks"; }
    // Import mode names the one Preset slot it targets; see importMode().
    const char* contextLine() const override;
    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    void onInput(const InputEvent& event) override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override;
    size_t consoleState(char* out, size_t cap, size_t len) override;
    bool consoleCommand(const char* args, char* reply, size_t cap) override;

   private:
    enum class Confirm : uint8_t { None, Replace, ReplaceAll, SaveCopy, ClearAll };
    enum class Sheet : uint8_t { None, SaveAs, New, SaveCopy, SaveAsThenClear };
    struct SlotInfo {
        bool known = false;
        bool occupied = false;
        char name[24]{};
        uint8_t type = 0;  // PresetTypeWire
        uint8_t refs = 0;
    };
    struct Cell {
        UIBankGridPage* owner = nullptr;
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
    void sendRead(uint8_t slot);
    void absorb(const WaveX::Protocol::BankStatusMessage&);
    void invalidateBank();
    void render();
    void renderInspector();
    bool ready() const;
    // See kNoImportSlot.
    bool importMode() const { return import_slot_ != kNoImportSlot; }
    bool selected(uint8_t slot) const;
    void setSelected(uint8_t slot, bool on);
    uint8_t selectedCount() const;
    bool pageSelected() const;
    bool allVoices_ = false;  // Add / Replace: also bring Voices no selected Preset names
    void togglePage();
    void toggle(uint8_t slot);
    void focus(int slot);
    void stripTapped(uint8_t page);
    void showPage(uint8_t page);
    void beginConfirm(Confirm);
    void sendImport(uint8_t op);
    void sendBankOp(uint8_t op, const char* name, uint8_t flags = 0);
    void sendExport(const char* name, bool then_clear = false);
    // Clear all sounds (Stage 8a).
    void beginClearAll();
    void pollClearAll();
    void answerClear(WaveX::Protocol::ClearChoice);
    void sendClear(WaveX::Protocol::ClearAction);
    void finishedClear(const WaveX::Protocol::ProjectStatusMessage&);
    bool clearUnsaved() const;
    bool clearAsked() const { return confirm_ == Confirm::ClearAll && clear_have_ == 7; }
    void openSheet(Sheet);
    void browse();
    void finished(const WaveX::Protocol::BankStatusMessage&);
    void describeResult(const WaveX::Protocol::BankImportResultMessage&);
    size_t previewText(char* out, size_t cap, bool with_header = true) const;
    void setMessage(const char* text);

    lv_obj_t* inspector_ = nullptr;
    lv_obj_t* bank_label_ = nullptr;
    lv_obj_t* selected_label_ = nullptr;
    lv_obj_t* memory_bar_ = nullptr;
    lv_obj_t* memory_label_ = nullptr;
    lv_obj_t* detail_caption_ = nullptr;
    lv_obj_t* detail_label_ = nullptr;
    lv_obj_t* hint_ = nullptr;
    Segmented page_strip_{};  // touch route to the eight pages; the encoders cross them
    lv_timer_t* timer_ = nullptr;
    NameSheet sheet_;
    std::array<Cell, kPageSlots> cells_{};
    std::array<SlotInfo, kSlots> slots_{};
    std::array<uint8_t, kSlots> moved_to_{};  // last import: Pool slot, 0xFF if none
    uint32_t selection_[4]{};
    WaveX::Protocol::BankStatusMessage status_{};
    WaveX::Protocol::SampleMemStatusMessage memory_{};
    bool memory_valid_ = false;
    uint32_t bank_revision_ = 0;
    char bank_name_[24]{};
    uint32_t read_id_ = 0, seen_id_ = 0, requested_at_ = 0, received_at_ = 0;
    uint32_t memory_at_ = 0, bindings_at_ = 0;
    uint8_t read_slot_ = 0;
    uint8_t bank_presets_ = 0, bank_voices_ = 0;  // the open Bank's contents
    uint32_t pending_id_ = 0, pending_at_ = 0, result_id_ = 0;
    uint8_t pending_op_ = 0;
    bool alive_ = false, valid_ = false;
    // inter_mcu_sample_session().epoch when the model was last read. A new Daisy
    // boot advances it, and the page rereads as it does on a reconnect.
    uint32_t backend_epoch_ = 0;
    uint8_t focus_ = 0, page_ = 0;
    Confirm confirm_ = Confirm::None;
    Sheet sheet_mode_ = Sheet::None;
    bool open_browsed_ = false;
    bool from_presets_ = false;  // opened from Presets: its Presets key goes back
    bool copy_samples_ = false;  // Save copy: copy the WAVs too
    const uint8_t import_slot_ = kNoImportSlot;
    mutable char context_line_[48]{};  // formatted lazily by contextLine()
    uint32_t open_browsed_at_ = 0, browser_index_ = 0;
    char open_name_[24]{}, copy_name_[24]{};
    char message_[240]{};
    // Clear all: the three answers the dialog waits for (bit 0 Project status, bit 1 Voice
    // count, bit 2 Preset count), the ids they were asked under, and the request in flight.
    uint8_t clear_have_ = 0;
    uint32_t clear_project_id_ = 0, clear_voice_id_ = 0, clear_preset_id_ = 0;
    uint32_t clear_asked_at_ = 0, clear_pending_ = 0, clear_pending_at_ = 0;
    uint8_t clear_voices_ = 0, clear_presets_ = 0;  // the counts the dialog showed
    bool clear_unsaved_ = false;                    // the sounds were unsaved when it asked
    bool clear_after_export_ = false;               // a Save as Bank is in flight, then clear
    WaveX::Protocol::ProjectStatusMessage project_{};
};
std::shared_ptr<UIPage> createBankGridPage();
std::shared_ptr<UIPage> createBankGridPage(bool from_presets);
/// Opens the Bank grid to import exactly one Bank Preset into the given,
/// already-chosen-empty Preset Pool slot (UIPresetsPage's Import... flow).
std::shared_ptr<UIPage> createBankImportPage(uint8_t preset_slot);
}  // namespace wavex_ui
