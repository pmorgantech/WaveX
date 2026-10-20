// WaveX modes: the tab host each mode key opens (Voice/Preset roadmap decisions 17-19)
#include "ui/ui_modes.h"

#include "inter_mcu.h"
#include "ui/current_cursor.h"
#include "ui/current_track.h"
#include "ui/preset_bridge.h"
#include "ui/ui_bank_grid_page.h"
#include "ui/ui_cv_cal_page.h"
#include "ui/ui_diagnostics_page.h"
#include "ui/ui_global_lfo_page.h"
#include "ui/ui_mixer_page.h"
#include "ui/ui_navigator.h"
#include "ui/ui_pad_map_page.h"
#include "ui/ui_pattern_slots_page.h"
#include "ui/ui_play_page.h"
#include "ui/ui_pool_page.h"
#include "ui/ui_pot_cal_page.h"
#include "ui/ui_preset_edit_page.h"
#include "ui/ui_presets_page.h"
#include "ui/ui_project_files_page.h"
#include "ui/ui_sample_edit_page.h"
#include "ui/ui_sample_process_page.h"
#include "ui/ui_sample_record_page.h"
#include "ui/ui_samples_page.h"
#include "ui/ui_sequencer_page.h"
#include "ui/ui_song_page.h"
#include "ui/ui_system_info_page.h"
#include "ui/ui_system_pages.h"
#include "ui/ui_tab_host_page.h"
#include "ui/ui_track_page.h"
#include "ui/ui_voice_page.h"
#include "ui/ui_voice_tags_page.h"

namespace wavex_ui {

namespace {

// The tab's title, from the one table (ui_mode.h) so the row and the page agree.
const char* title(UiMode mode, int tab) {
    return modeTabs(mode).titles[tab];
}

std::shared_ptr<UIPage> voiceStage(UIVoicePage::Stage stage) {
    return createVoiceStagePage(stage);
}

// The Play tabs have no editor of their own: EDIT opens the current Track's Preset in
// Preset -> Edit (decision 17). The Track's binding is what says it has one.
bool currentTrackPlaysPreset() {
    WaveX::Protocol::TrackBindingMessage binding;
    return inter_mcu_get_track_binding(getCurrentTrack(), &binding) &&
           PresetBridge::HasPreset(binding);
}

bool editTrackPreset() {
    followCurrentTrack();  // the cursor moves back to the Track's Preset and first Voice
    return UINavigator::instance().openModeTab(UiMode::Preset, modetab::kPresetEdit);
}

}  // namespace

std::shared_ptr<UIPage> createModePage(UiMode mode) {
    auto host = std::make_shared<UITabHostPage>(modeName(mode), mode);
    using namespace modetab;
    switch (mode) {
        case UiMode::Sample:
            host->addTab(title(mode, kSampleRecord), createSampleRecordPage);
            host->addTab(title(mode, kSampleSamples), createSamplesPage);
            host->addTab(title(mode, kSampleEdit), createSampleEditPage);
            host->addTab(title(mode, kSampleProcess), createSampleProcessTab);
            break;
        case UiMode::Voice:
            host->addTab(title(mode, kVoiceVoices), createPoolPage);
            host->addTab(title(mode, kVoiceOsc),
                         [] { return voiceStage(UIVoicePage::Stage::Oscillator); });
            // Key Map or Pad Map, by the Voice's mode: the following page rebuilds itself
            // as the other kind whenever the Voice it reads is the other kind (the plain
            // Key Map page would stay a Key Map over a kit).
            host->addTab(title(mode, kVoiceMap), createSampleMapPage);
            host->addTab(title(mode, kVoiceEnv),
                         [] { return voiceStage(UIVoicePage::Stage::Envelopes); });
            host->addTab(title(mode, kVoiceAmp),
                         [] { return voiceStage(UIVoicePage::Stage::Amp); });
            host->addTab(title(mode, kVoiceFilter),
                         [] { return voiceStage(UIVoicePage::Stage::Filter); });
            host->addTab(title(mode, kVoiceMod),
                         [] { return voiceStage(UIVoicePage::Stage::Mod); });
            host->addTab(title(mode, kVoiceLfo),
                         [] { return voiceStage(UIVoicePage::Stage::Lfo); });
            host->addTab(title(mode, kVoiceTags),
                         [] { return voiceStage(UIVoicePage::Stage::Tags); });
            break;
        case UiMode::Preset:
            host->addTab(title(mode, kPresetPresets), [] { return createPresetsPage(); });
            host->addTab(title(mode, kPresetEdit), createPresetEditTab);
            host->addTab(title(mode, kPresetBanks), [] { return createBankGridPage(); });
            break;
        case UiMode::Sequence:
            host->addTab(title(mode, kSequenceSteps), createSequencerPage);
            host->addTab(title(mode, kSequencePatterns), createPatternSlotsPage);
            host->addTab(title(mode, kSequenceSongs), createSongPage);
            host->addTab(title(mode, kSequenceTracks), createTrackPage);
            break;
        case UiMode::System:
            host->addTab(title(mode, kSystemProjects), createProjectFilesPage);
            host->addTab(title(mode, kSystemDisplay), createDisplaySettingsPage);
            host->addTab(title(mode, kSystemStorage), createStorageSettingsPage);
            host->addTab(title(mode, kSystemMidi), createMidiSettingsPage);
            host->addTab(title(mode, kSystemSystem), createSystemInfoPage);
            host->addTab(title(mode, kSystemCalibrate), createCvCalPage);
            host->addTab(title(mode, kSystemPots), createPotCalPage);
            host->addTab(title(mode, kSystemDiagnostics), createDiagnosticsPage);
            break;
        case UiMode::Play:
            host->addTab(title(mode, kPlayPerform), createPlayPage);
            host->addTab(title(mode, kPlayArp), createArpPage);
            host->addTab(title(mode, kPlayMixer), createMixerPage);
            host->addTab(title(mode, kPlayGlobalLfo), createGlobalLfoPage);
            host->setEditFallback(currentTrackPlaysPreset, editTrackPreset);
            break;
        default:
            break;
    }
    return host;
}

void registerModes() {
    auto& nav = UINavigator::instance();
    for (size_t m = 1; m <= kModeCount; ++m) {
        const auto mode = static_cast<UiMode>(m);
        nav.setModeFactory(mode, [mode] { return createModePage(mode); });
    }
}

}  // namespace wavex_ui
