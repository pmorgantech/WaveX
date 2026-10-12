// WaveX modes and their tab rows (Voice/Preset roadmap decisions 17 and 19)
#pragma once

#include <strings.h>

#include <cstddef>
#include <cstdint>

namespace wavex_ui {

/**
 * @brief The six panel modes. Each is one flat row of tabs.
 *
 * One lit panel key per mode, in panel order. A mode key opens the mode at its
 * last-used tab; pressing it again goes to the mode's first tab. The navigator
 * remembers which mode is open (UINavigator::activeMode()), and that is what the
 * panel's mode LEDs show. HAL-free: the tab tables are host-tested.
 */
enum class UiMode : uint8_t { None = 0, Sample, Voice, Preset, Sequence, System, Play, Count };

constexpr size_t kModeCount = static_cast<size_t>(UiMode::Count) - 1;

inline const char* modeName(UiMode mode) {
    switch (mode) {
        case UiMode::Sample:
            return "Sample";
        case UiMode::Voice:
            return "Voice";
        case UiMode::Preset:
            return "Preset";
        case UiMode::Sequence:
            return "Sequence";
        case UiMode::System:
            return "System";
        case UiMode::Play:
            return "Play";
        default:
            return "-";
    }
}

/// Tab indices per mode: the order of each mode's row and the targets of the EDIT
/// key's jumps. The titles are in modeTabs(); a static_assert keeps the two in step.
namespace modetab {
enum Sample : uint8_t { kSampleRecord, kSampleSamples, kSampleEdit, kSampleProcess, kSampleCount };
enum Voice : uint8_t {
    kVoiceVoices,
    kVoiceOsc,
    kVoiceMap,
    kVoiceEnv,
    kVoiceAmp,
    kVoiceFilter,
    kVoiceMod,
    kVoiceLfo,
    kVoiceTags,
    kVoiceCount
};
enum Preset : uint8_t { kPresetPresets, kPresetEdit, kPresetBanks, kPresetCount };
enum Sequence : uint8_t {
    kSequenceSteps,
    kSequencePatterns,
    kSequenceSongs,
    kSequenceTracks,
    kSequenceCount
};
enum System : uint8_t {
    kSystemProjects,
    kSystemDisplay,
    kSystemStorage,
    kSystemMidi,
    kSystemSystem,
    kSystemCalibrate,
    kSystemPots,
    kSystemDiagnostics,
    kSystemCount
};
enum Play : uint8_t { kPlayPerform, kPlayArp, kPlayMixer, kPlayGlobalLfo, kPlayCount };
}  // namespace modetab

constexpr size_t kMaxModeTabs = modetab::kVoiceCount;

struct ModeTabRow {
    const char* const* titles;
    uint8_t count;
};

namespace mode_detail {
constexpr const char* kSampleTabs[] = {"Record", "Samples", "Edit", "Process"};
constexpr const char* kVoiceTabs[] = {
    "Voices", "Osc", "Map", "Env", "Amp", "Filter", "Mod", "LFO", "Tags"};
constexpr const char* kPresetTabs[] = {"Presets", "Edit", "Banks"};
constexpr const char* kSequenceTabs[] = {"Steps", "Patterns", "Songs", "Tracks"};
constexpr const char* kSystemTabs[] = {
    "Projects", "Display", "Storage", "MIDI", "System", "Calibrate", "Pots", "Diagnostics"};
constexpr const char* kPlayTabs[] = {"Perform", "Arp", "Mixer", "Global LFO"};
template <size_t N>
constexpr uint8_t count(const char* const (&)[N]) {
    return static_cast<uint8_t>(N);
}
static_assert(count(kSampleTabs) == modetab::kSampleCount, "Sample row and enum");
static_assert(count(kVoiceTabs) == modetab::kVoiceCount, "Voice row and enum");
static_assert(count(kPresetTabs) == modetab::kPresetCount, "Preset row and enum");
static_assert(count(kSequenceTabs) == modetab::kSequenceCount, "Sequence row and enum");
static_assert(count(kSystemTabs) == modetab::kSystemCount, "System row and enum");
static_assert(count(kPlayTabs) == modetab::kPlayCount, "Play row and enum");
}  // namespace mode_detail

/// The tab row of a mode; {nullptr, 0} for UiMode::None.
inline ModeTabRow modeTabs(UiMode mode) {
    using namespace mode_detail;
    switch (mode) {
        case UiMode::Sample:
            return {kSampleTabs, count(kSampleTabs)};
        case UiMode::Voice:
            return {kVoiceTabs, count(kVoiceTabs)};
        case UiMode::Preset:
            return {kPresetTabs, count(kPresetTabs)};
        case UiMode::Sequence:
            return {kSequenceTabs, count(kSequenceTabs)};
        case UiMode::System:
            return {kSystemTabs, count(kSystemTabs)};
        case UiMode::Play:
            return {kPlayTabs, count(kPlayTabs)};
        default:
            return {nullptr, 0};
    }
}

/// Index of the tab called `title` (ASCII case-insensitive), or -1.
inline int modeTabIndex(UiMode mode, const char* title) {
    const ModeTabRow row = modeTabs(mode);
    for (uint8_t i = 0; title && i < row.count; ++i)
        if (!strcasecmp(row.titles[i], title))
            return i;
    return -1;
}

/// The mode called `name` (ASCII case-insensitive), or UiMode::None. For the debug console.
inline UiMode modeFromName(const char* name) {
    for (size_t m = 1; name && m <= kModeCount; ++m)
        if (!strcasecmp(modeName(static_cast<UiMode>(m)), name))
            return static_cast<UiMode>(m);
    return UiMode::None;
}

}  // namespace wavex_ui
