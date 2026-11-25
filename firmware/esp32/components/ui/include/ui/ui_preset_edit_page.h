#pragma once
#include "../../components/encoder_strip.h"
#include "../../components/ui_controls.h"
#include "../../components/ui_value_tile.h"
#include "preset_edit_model.h"
#include "ui_page.h"
#include "voice_name_cache.h"

#include <array>
#include <cstdint>
#include <memory>

namespace wavex_ui {
// Preset editor (Voice/Preset roadmap Stage 6b): edits one Preset. A list of up
// to eight Voice refs (Voice, key range, velocity range, volume, pan, tune), the
// focused ref's fields as value tiles, and the Preset-wide master volume,
// transpose, effect send and type. The Daisy owns the Preset: every edit goes
// out as a revision-checked MSG_PRESET_EDIT_OP and the whole Preset comes back
// (PresetEditModel), so a refusal such as the 128-key limit is shown and the
// values fall back to what the Daisy holds. The page does not browse Voices
// beyond the ref picker and does not play notes; "Edit Voice" opens the Voice
// editor on the focused ref's Voice (the cursor Voice).
class UIPresetEditPage : public UIPage {
   public:
    static constexpr uint8_t kRows = WaveX::kMaxPresetRefs;
    static constexpr uint8_t kTiles = PresetEditModel::kFields;

    UIPresetEditPage(uint8_t slot, uint32_t id);

    const char* name() const override { return "Preset"; }
    const char* contextLine() const override { return context_; }
    HeaderStatus headerStatus() const override;
    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    bool canLeave() override;
    void onInput(const InputEvent& event) override;
    EncoderBindings encoderBindings() override;
    void servicePanelControls() override { strip_.Update(encoderBindings()); }
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override;
    size_t consoleState(char* out, size_t cap, size_t len) override;
    bool consoleCommand(const char* args, char* reply, size_t cap) override;

   private:
    struct Row {
        UIPresetEditPage* owner = nullptr;
        uint8_t index = 0;
        lv_obj_t* card = nullptr;
        lv_obj_t* number = nullptr;
        lv_obj_t* voice = nullptr;
        lv_obj_t* keys = nullptr;
        lv_obj_t* velocity = nullptr;
        lv_obj_t* volume = nullptr;
        lv_obj_t* pan = nullptr;
        lv_obj_t* tune = nullptr;
    };

    static void tick(lv_timer_t*);
    static void rowClicked(lv_event_t*);
    static void tileAdjusted(void*, uint8_t, int);
    void service();
    void read();
    void render();
    void renderRows();
    void renderTiles();
    void renderContext();
    void focusRow(int row);
    void focusField(int field);
    void adjust(uint8_t field, int steps);
    void showError(uint8_t error);
    void setMessage(const char* text);
    void pickVoice(bool replace);
    void serviceDeferred();
    bool selectCursorVoice(uint8_t row);
    void editVoice();
    void removeRef();

    PresetEditModel model_;
    VoiceNameCache voice_names_;
    EncoderStrip strip_;
    std::array<Row, kRows> rows_{};
    std::array<ValueTile, kTiles> tiles_{};
    lv_obj_t* hint_ = nullptr;
    lv_timer_t* timer_ = nullptr;
    uint32_t id_ = 0;  // the Preset the caller opened, to notice a slot reused under us
    uint32_t read_at_ = 0, pending_at_ = 0;
    bool select_pending_ = false;  // the focused ref's Voice id is not known yet
    // A Voice chosen in the picker (which closes before it calls back), sent
    // once the model holds a fresh Preset: an add, or a replace of row replace_row_.
    int16_t deferred_voice_ = -1;
    bool deferred_replace_ = false;
    uint8_t replace_row_ = 0;
    bool grow_focus_ = false;  // after an add, focus the new row
    uint8_t slot_ = 0, row_ = 0, field_ = 0, refused_ = 0;
    uint32_t refused_at_ = 0;
    bool alive_ = false, gone_ = false;
    // inter_mcu_sample_session().epoch when the model was last read. A new Daisy
    // boot advances it, and the page rereads as it does on a reconnect.
    uint32_t backend_epoch_ = 0;
    char message_[200]{};
    char context_[96]{};
};
std::shared_ptr<UIPage> createPresetEditPage(uint8_t slot, uint32_t id);
/// Preset -> Edit: the editor on the cursor Preset.
std::shared_ptr<UIPage> createPresetEditTab();
}  // namespace wavex_ui
