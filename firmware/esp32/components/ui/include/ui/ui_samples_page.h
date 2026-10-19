// WaveX Sample -> Samples: resident samples (Memory) and the card (Card) in one tab
#pragma once

#include "ui_page.h"

#include <memory>

namespace wavex_ui {

/**
 * @brief The Samples tab of Sample mode (Voice/Preset roadmap decision 19).
 *
 * Merges the Sample Manager and the sample card browser. Memory view: the resident
 * samples with unsaved takes marked; Play on keys · To Voice · Edit · Audition. Card view: the
 * folder browser with resident files marked; Load · Audition · Open folder. Softkey 1 is
 * the Memory / Card toggle, and the tab remembers the view across tab switches and mode
 * changes.
 *
 * The two views are the existing pages entered one at a time into this page's container;
 * this class only owns the toggle and forwards the page contract to the one showing.
 * Both views are built lazily, on first show.
 */
class UISamplesPage : public UIPage {
   public:
    enum class View : uint8_t { Memory, Card };

    /// `card` builds the Card view; null (no inter-MCU link at start-up) leaves Memory only.
    UISamplesPage(std::shared_ptr<UIPage> memory, std::shared_ptr<UIPage> card);

    const char* name() const override { return "Samples"; }
    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    bool canLeave() override;
    void onInput(const InputEvent& evt) override;
    void onTrackChanged() override;
    const char* contextLine() const override;
    HeaderStatus headerStatus() const override;
    EncoderBindings encoderBindings() override;
    void servicePanelControls() override;
    PanelPageLeds panelLeds() const override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override;
    size_t consoleState(char* out, size_t cap, size_t len) override;
    bool consoleCommand(const char* args, char* reply, size_t cap) override;
    bool canEdit() const override;
    bool onEdit() override;

    View view() const { return view_; }
    void setView(View view);

    /// The view the tab last showed. Survives the tab being rebuilt.
    static View rememberedView() { return s_view; }
    static void setRememberedView(View view) { s_view = view; }

   private:
    UIPage* active() const;
    void toggle();
    std::array<Softkey, NUM_SOFTKEYS> withToggle(std::array<Softkey, NUM_SOFTKEYS> keys) const;

    static inline View s_view = View::Memory;
    std::shared_ptr<UIPage> memory_, card_;
    View view_ = View::Memory;
    bool entered_ = false;
    mutable char context_[192]{};
};

std::shared_ptr<UIPage> createSamplesPage();

}  // namespace wavex_ui
