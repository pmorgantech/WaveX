// The six modes and their tab rows (Voice/Preset roadmap decisions 17 and 19). Host-only:
// the tables are HAL-free, so the rows the roadmap lists are pinned here.
#include "ui/ui_mode.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace wavex_ui;

namespace {

std::vector<std::string> row(UiMode mode) {
    const ModeTabRow r = modeTabs(mode);
    std::vector<std::string> out;
    for (uint8_t i = 0; i < r.count; ++i)
        out.push_back(r.titles[i]);
    return out;
}

TEST(UiModeTabs, EachModeHasTheRowTheRoadmapListsInOrder) {
    EXPECT_EQ(row(UiMode::Sample),
              (std::vector<std::string>{"Record", "Samples", "Edit", "Process"}));
    EXPECT_EQ(row(UiMode::Voice),
              (std::vector<std::string>{
                  "Voices", "Osc", "Map", "Env", "Amp", "Filter", "Mod", "LFO", "Tags"}));
    EXPECT_EQ(row(UiMode::Preset), (std::vector<std::string>{"Presets", "Edit", "Banks"}));
    EXPECT_EQ(row(UiMode::Sequence),
              (std::vector<std::string>{"Steps", "Patterns", "Songs", "Tracks"}));
    EXPECT_EQ(row(UiMode::System),
              (std::vector<std::string>{"Projects",
                                        "Display",
                                        "Storage",
                                        "MIDI",
                                        "System",
                                        "Calibrate",
                                        "Pots",
                                        "Diagnostics"}));
    EXPECT_EQ(row(UiMode::Play),
              (std::vector<std::string>{"Perform", "Arp", "Mixer", "Global LFO"}));
    EXPECT_TRUE(row(UiMode::None).empty());
}

TEST(UiModeTabs, NoRowOutgrowsTheHeaderStrip) {
    for (size_t m = 1; m <= kModeCount; ++m)
        EXPECT_LE(modeTabs(static_cast<UiMode>(m)).count, kMaxModeTabs);
}

// The EDIT key's jump targets are named by index; pin them to their titles.
TEST(UiModeTabs, TheEditorTabsAreWhereEditJumps) {
    EXPECT_STREQ(modeTabs(UiMode::Sample).titles[modetab::kSampleEdit], "Edit");
    EXPECT_STREQ(modeTabs(UiMode::Voice).titles[modetab::kVoiceOsc], "Osc");
    EXPECT_STREQ(modeTabs(UiMode::Preset).titles[modetab::kPresetEdit], "Edit");
    EXPECT_STREQ(modeTabs(UiMode::Sequence).titles[modetab::kSequenceSteps], "Steps");
    EXPECT_STREQ(modeTabs(UiMode::Play).titles[modetab::kPlayPerform], "Perform");
}

TEST(UiModeNames, RoundTripAndCaseInsensitive) {
    for (size_t m = 1; m <= kModeCount; ++m) {
        const auto mode = static_cast<UiMode>(m);
        EXPECT_EQ(modeFromName(modeName(mode)), mode);
    }
    EXPECT_EQ(modeFromName("play"), UiMode::Play);
    EXPECT_EQ(modeFromName("SEQUENCE"), UiMode::Sequence);
    EXPECT_EQ(modeFromName("Mixer"), UiMode::None);
    EXPECT_EQ(modeFromName(nullptr), UiMode::None);
    EXPECT_EQ(modeTabIndex(UiMode::Voice, "lfo"), modetab::kVoiceLfo);
    EXPECT_EQ(modeTabIndex(UiMode::Voice, "Samples"), -1);
}

}  // namespace
