#pragma once
#include "components/ui_controls.h"
#include "components/ui_name_sheet.h"
#include "components/ui_value_tile.h"
#include "record_assignment.h"
#include "spi_protocol/protocol.h"
#include "ui_page.h"
namespace wavex_ui {
class UISampleRecordPage : public UIPage {
   public:
    const char *name() const override { return "SampleRecord"; }
    void onEnter(lv_obj_t *) override;
    void onExit() override;
    void onInput(const InputEvent &) override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override;
    size_t consoleState(char *, size_t, size_t) override;
    bool consoleCommand(const char *, char *, size_t) override;

   private:
    RecordAssignment assignment_;
    /// Shift > To Voice: release the saved take and open the cursor Voice's map with it
    /// ready to assign (the Memory view's To Voice, after the recorder lets go).
    void assign();
    /// The TO VOICE card: names the cursor Voice the take would go to; a tap picks another.
    void refreshVoiceTarget();
    void openNameSheet();
    void adjust(uint8_t, int);
    void send(uint8_t);
    void read();
    void service();
    void render();
    bool ready() const;

    lv_obj_t *root_ = nullptr, *heroCard_ = nullptr;
    lv_obj_t *pillBox_ = nullptr, *pillDot_ = nullptr, *pillLabel_ = nullptr;
    lv_obj_t *sourceLabel_ = nullptr, *maxLenLabel_ = nullptr;
    lv_obj_t *heroValue_ = nullptr, *heroUnit_ = nullptr;
    lv_obj_t *progressTrack_ = nullptr, *progressFill_ = nullptr;
    lv_obj_t *meterLabel_[2]{};
    lv_obj_t *meterTrack_[2]{};
    lv_obj_t *meterFill_[2]{};
    lv_obj_t *peakLine_ = nullptr;
    lv_obj_t *takeNameCard_ = nullptr, *takeNameLabel_ = nullptr, *renameBtn_ = nullptr;
    lv_obj_t *hint_ = nullptr;
    lv_obj_t *sourceCard_ = nullptr, *sourceBadge_ = nullptr;
    lv_obj_t *monitorCard_ = nullptr, *monitorBadge_ = nullptr;
    lv_obj_t *maxLenCard_ = nullptr;
    lv_obj_t *voiceCard_ = nullptr, *voiceLabel_ = nullptr;
    char voice_text_[48]{};

    Segmented sourceSeg_;
    Segmented monitorSeg_;
    ValueTile thresholdTile_;
    ValueTile prerollTile_;
    Stepper maxLenStepper_;
    NameSheet nameSheet_;

    lv_timer_t *timer_ = nullptr;
    WaveX::Protocol::RecordOpMessage config_;
    WaveX::Protocol::RecordStatusMessage status_;
    uint32_t read_id_ = 0, pending_ = 0, requested_ = 0, received_ = 0, keys_ = UINT32_MAX;
    uint8_t focus_ = 0;
    bool valid_ = false, alive_ = false;
    char message_[384]{};
    char name_[WaveX::Protocol::FILE_NAME_MAX]{};
};
std::shared_ptr<UIPage> createSampleRecordPage();
}  // namespace wavex_ui
