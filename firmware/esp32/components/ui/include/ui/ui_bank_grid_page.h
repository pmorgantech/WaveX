#pragma once
#include "spi_protocol/protocol.h"
#include "ui_name_sheet.h"
#include "ui_page.h"

#include <array>

namespace wavex_ui {
// Banks (UI v3): the open Bank file as a 4x4 grid of slots, eight pages, for
// selecting sounds to import into the Project's Instrument Pool
// (architecture.md §5.3). Add selected never replaces a working sound;
// Replace selected and Replace whole set preview the Tracks they switch.
// Save as Bank writes every Pool sound to a new Bank. The earlier file and
// slot tools (store/clear copies, slot copy/move) stay on the Bank Manager
// page under Shift > Slot tools. Shift > Sounds returns to (or opens) the
// Project's sounds.
class UIBankGridPage : public UIPage {
   public:
    // import_slot (from_pool only): when not kNoImportSlot, this page targets
    // one specific, chosen-empty Instrument Pool slot (createBankImportPage)
    // rather than the ordinary multi-select Add/Replace flow - see
    // importMode().
    static constexpr uint8_t kNoImportSlot = 0xFF;
    explicit UIBankGridPage(bool from_pool = false, uint8_t import_slot = kNoImportSlot)
        : from_pool_(from_pool), import_slot_(import_slot) {}
    static constexpr uint8_t kSlots = 128;
    static constexpr uint8_t kPageSlots = 16;
    static constexpr uint8_t kPages = kSlots / kPageSlots;

    const char* name() const override { return "Banks"; }
    // Import mode names the one Pool slot it targets; see importMode().
    const char* contextLine() const override;
    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    void onInput(const InputEvent& event) override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override;
    size_t consoleState(char* out, size_t cap, size_t len) override;
    bool consoleCommand(const char* args, char* reply, size_t cap) override;

   private:
    enum class Confirm : uint8_t { None, Replace, ReplaceAll };
    enum class Sheet : uint8_t { None, SaveAs, New };
    struct SlotInfo {
        bool known = false;
        bool occupied = false;
        char name[24]{};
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
    static void headerTab(void*, uint32_t);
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
    void togglePage();
    void toggle(uint8_t slot);
    void focus(int slot);
    void showPage(uint8_t page);
    void beginConfirm(Confirm);
    void sendImport(uint8_t op);
    void sendBankOp(uint8_t op, const char* name);
    void sendExport(const char* name);
    void openSheet(Sheet);
    void browse();
    void finished(const WaveX::Protocol::BankStatusMessage&);
    void describeResult(const WaveX::Protocol::BankImportResultMessage&);
    size_t previewText(char* out, size_t cap) const;
    void setMessage(const char* text);

    lv_obj_t* inspector_ = nullptr;
    lv_obj_t* bank_label_ = nullptr;
    lv_obj_t* selected_label_ = nullptr;
    lv_obj_t* memory_bar_ = nullptr;
    lv_obj_t* memory_label_ = nullptr;
    lv_obj_t* detail_caption_ = nullptr;
    lv_obj_t* detail_label_ = nullptr;
    lv_obj_t* hint_ = nullptr;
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
    uint32_t pending_id_ = 0, pending_at_ = 0, result_id_ = 0;
    uint8_t pending_op_ = 0;
    bool alive_ = false, valid_ = false;
    uint8_t focus_ = 0, page_ = 0;
    Confirm confirm_ = Confirm::None;
    Sheet sheet_mode_ = Sheet::None;
    bool open_browsed_ = false;
    bool from_pool_ = false;  // opened from Sounds: its Sounds key goes back
    const uint8_t import_slot_ = kNoImportSlot;
    mutable char context_line_[48]{};  // formatted lazily by contextLine()
    uint32_t open_browsed_at_ = 0, browser_index_ = 0;
    char open_name_[24]{};
    char message_[240]{};
};
std::shared_ptr<UIPage> createBankGridPage();
std::shared_ptr<UIPage> createBankGridPage(bool from_pool);
/// Opens the Bank grid to import exactly one Bank slot into the given,
/// already-chosen-empty Instrument Pool slot (UIPoolPage's Import... flow).
std::shared_ptr<UIPage> createBankImportPage(uint8_t pool_slot);
}  // namespace wavex_ui
