#pragma once
#include "components/ui_controls.h"
#include "components/ui_value_tile.h"
#include "spi_protocol/protocol.h"
#include "ui_page.h"
namespace wavex_ui {
class UIGlobalLfoPage : public UIPage {
   public:
    const char* name() const override { return "Global LFO"; }
    void onEnter(lv_obj_t*) override;
    void onExit() override;
    EncoderBindings encoderBindings() override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    size_t consoleState(char*, size_t, size_t) override;
    bool consoleCommand(const char*, char*, size_t) override;

   private:
    void service();
    void read();
    void send(uint8_t op);
    void adjust(uint8_t field, int delta);
    void render();
    void renderShape();
    bool ready() const;
    // root_ is UIPage::root_ (protected, inherited) - do not shadow it here;
    // UIPage::root() reads that member directly, and a same-named derived
    // member would silently leave it null forever.
    lv_obj_t* hint_ = nullptr;
    // WAVE (E1), SYNC TO TEMPO (E3) and RESTART (E4) cards: plain cards plus
    // the shared card/badge widgets. RATE (E2) stays a ValueTile - it is the
    // one continuous value on the page.
    lv_obj_t *card_wave_ = nullptr, *badge_wave_ = nullptr;
    lv_obj_t *card_sync_ = nullptr, *badge_sync_ = nullptr, *sync_readout_ = nullptr;
    lv_obj_t *card_restart_ = nullptr, *badge_restart_ = nullptr;
    Segmented seg_wave_{};     // field 0
    Toggle toggle_sync_{};     // field 2 (on == sync_div != 0)
    Segmented seg_restart_{};  // field 3
    ValueTile rate_tile_{};    // field 1
    // SHAPE card: a local, deterministic one-cycle preview of the selected
    // wave - not live phase data from the backend.
    lv_obj_t* chart_ = nullptr;
    lv_chart_series_t* shape_series_ = nullptr;
    uint8_t drawn_wave_ = 0xFF;
    lv_timer_t* timer_ = nullptr;
    WaveX::Protocol::GlobalLfoSyncMessage state_;
    WaveX::Protocol::GlobalLfoSettings desired_;
    uint32_t expected_ = 0, pending_ = 0, read_at_ = 0, sent_at_ = 0, received_at_ = 0;
    bool valid_ = false, alive_ = false, drawn_ready_ = false;
};
std::shared_ptr<UIPage> createGlobalLfoPage();
}  // namespace wavex_ui
