#include "audio/global_lfo.hpp"

#include <gtest/gtest.h>
using namespace WaveX::AudioEngine;
using namespace WaveX::Protocol;
TEST(GlobalLfo, RevisionAndDuplicateResetProtectSessionState) {
    GlobalLfo lfo;
    lfo.Init();
    GlobalLfoOpMessage m;
    m.request_id = 1;
    m.revision = 1;
    m.op = GLOBAL_LFO_SET;
    m.value.wave = 2;
    m.value.rate_hz = 2;
    lfo.Request(m);
    EXPECT_EQ(lfo.State().revision, 2u);
    EXPECT_NEAR(lfo.Tick(120, false, 0, false), -.996f, .0001f);
    m.request_id = 2;
    m.op = GLOBAL_LFO_RESET;
    lfo.Request(m);
    EXPECT_EQ(lfo.State().error, 1);  // stale cannot reset phase
    lfo.Tick(120, false, 0, false);
    EXPECT_NEAR(lfo.Phase(), .004f, .0001f);
    m.request_id = 3;
    m.revision = 2;
    lfo.Request(m);
    lfo.Tick(120, false, 0, false);
    EXPECT_NEAR(lfo.Phase(), .002f, .0001f);
    lfo.Request(m);
    lfo.Tick(120, false, 0, false);
    EXPECT_NEAR(lfo.Phase(), .004f, .0001f);
}
TEST(GlobalLfo, SyncedRateAndRestartModesUseTransportAndNotes) {
    GlobalLfo lfo;
    lfo.Init();
    GlobalLfoOpMessage m;
    m.request_id = 1;
    m.revision = 1;
    m.op = GLOBAL_LFO_SET;
    m.value.sync_div = 3;
    m.value.restart = 1;
    lfo.Request(m);
    for (int i = 0; i < 100; ++i)
        lfo.Tick(120, false, 0, false);
    EXPECT_NEAR(lfo.Phase(), .2f, .0001f);
    lfo.Tick(120, true, 1, false);
    EXPECT_NEAR(lfo.Phase(), .002f, .0001f);
    lfo.Tick(120, true, 1, true);
    EXPECT_NEAR(lfo.Phase(), .004f, .0001f);
    m.request_id = 2;
    m.revision = 2;
    m.value.restart = 2;
    lfo.Request(m);
    lfo.Tick(60, true, 1, true);
    EXPECT_NEAR(lfo.Phase(), .001f, .0001f);
}

TEST(GlobalLfo, ProjectCommitRevisesAndResetsWhileBusyEditsAreRejected) {
    GlobalLfo lfo;
    lfo.Init();
    GlobalLfoOpMessage request;
    request.request_id = 10;
    request.revision = 1;
    request.op = GLOBAL_LFO_SET;
    request.value.rate_hz = 9;
    lfo.Request(request, true);
    EXPECT_EQ(lfo.State().error, 2);
    EXPECT_FLOAT_EQ(lfo.State().value.rate_hz, 1);
    lfo.Restore({2, 2, 0, 0, 0});
    EXPECT_EQ(lfo.State().revision, 2u);
    EXPECT_EQ(lfo.State().error, 0);
    lfo.Tick(120, false, 0, false);
    EXPECT_NEAR(lfo.Phase(), .002f, .0001f);
    request.request_id = 11;
    lfo.Request(request);
    EXPECT_EQ(lfo.State().error, 1);
    EXPECT_FLOAT_EQ(lfo.State().value.rate_hz, 2);
}

TEST(GlobalLfo, CachedSettingsMatchPerTickConfigurationThroughTempoAndRestore) {
    GlobalLfo actual;
    actual.Init();
    Lfo reference;
    reference.Init(1000);
    uint32_t request_id = 0;
    bool was_playing = false;
    uint32_t previous_run = 0;
    for (uint8_t wave = 0; wave < 5; ++wave) {
        for (uint8_t division = 0; division < WaveX::LfoControl::kDivisionCount; ++division) {
            GlobalLfoSettings value;
            value.wave = wave;
            value.rate_hz = 7.25f;
            value.sync_div = division;
            value.restart = wave % 3;
            actual.Restore(value);
            for (int tick = 0; tick < 400; ++tick) {
                if (tick == 80) {
                    value.rate_hz = 19.5f;
                    value.wave = static_cast<uint8_t>((wave + 1) % 5);
                    GlobalLfoOpMessage request;
                    request.op = GLOBAL_LFO_SET;
                    request.request_id = ++request_id;
                    request.revision = actual.State().revision;
                    request.value = value;
                    actual.Request(request);
                    ASSERT_EQ(actual.State().error, 0);
                }
                // Include small clock-servo changes and a larger tempo change.
                const float tempo =
                    (tick < 200 ? 120.f : 90.f) + static_cast<float>(tick % 5) * .03125f;
                const bool playing = tick >= 60 && tick < 350;
                const uint32_t run = tick >= 180 ? 2 : 1;
                const bool note = tick % 73 == 0;
                reference.SetWave(static_cast<LfoWave>(value.wave));
                float hz = value.rate_hz;
                if (value.sync_div) {
                    const auto& d = WaveX::LfoControl::kDivisions[value.sync_div];
                    hz = std::ldexp(tempo / 60.f, d.shift) / d.divisor;
                }
                reference.SetRateHz(hz);
                if (tick == 0 ||
                    (value.restart == 1 && playing && (!was_playing || run != previous_run)) ||
                    (value.restart == 2 && note))
                    reference.Retrigger();
                EXPECT_FLOAT_EQ(actual.Tick(tempo, playing, run, note), reference.Tick());
                EXPECT_FLOAT_EQ(actual.Phase(), reference.Phase());
                was_playing = playing;
                previous_run = run;
            }
        }
    }
}
