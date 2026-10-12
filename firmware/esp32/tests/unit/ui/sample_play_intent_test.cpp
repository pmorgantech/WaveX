#include "ui/sample_play_intent.h"

#include <gtest/gtest.h>

using wavex_ui::SamplePlayIntent;
using namespace WaveX::Protocol;

TEST(SamplePlayIntent, OccupiedTrackRequiresConfirmationAndRejectsChangedTarget) {
    SamplePlayIntent intent;
    TrackBindingMessage binding(2, TRACK_BINDING_PATCH);
    binding.preset_id = 10;
    binding.preset_revision = 3;
    binding.voice_id = 20;
    ASSERT_TRUE(intent.Begin(binding, 7));
    EXPECT_EQ(intent.phase, SamplePlayIntent::Phase::Confirm);
    EXPECT_FALSE(intent.Loaded(42, 2, 7, binding));
    EXPECT_FALSE(intent.Confirm(3, 7, binding));
    EXPECT_FALSE(intent.Confirm(2, 8, binding));
    auto changed = binding;
    ++changed.preset_revision;
    EXPECT_FALSE(intent.Confirm(2, 7, changed));
    ASSERT_TRUE(intent.Confirm(2, 7, binding));
    EXPECT_FALSE(intent.Loaded(42, 2, 7, changed));
    EXPECT_FALSE(intent.Loaded(0, 2, 7, binding));
    ASSERT_TRUE(intent.Loaded(42, 2, 7, binding));
    EXPECT_FALSE(intent.Loaded(42, 2, 7, binding));
    EXPECT_FALSE(intent.Ready(binding));
    TrackBindingMessage ready(2, TRACK_BINDING_SAMPLE, 42);
    ready.voice_id = 21;
    ready.preset_id = 11;
    EXPECT_TRUE(intent.Ready(ready));
    ready.track = 3;
    EXPECT_FALSE(intent.Ready(ready));
    ready.track = 2;
    ready.sample_id = 41;
    EXPECT_FALSE(intent.Ready(ready));
}

TEST(SamplePlayIntent, EmptyTrackLoadsDirectlyAndCancelRejectsLateCompletion) {
    SamplePlayIntent intent;
    TrackBindingMessage empty(0, TRACK_BINDING_EMPTY);
    ASSERT_TRUE(intent.Begin(empty, 1));
    EXPECT_EQ(intent.phase, SamplePlayIntent::Phase::Loading);
    EXPECT_TRUE(intent.Busy());
    EXPECT_FALSE(intent.Begin(empty, 1));
    intent.Reset();
    EXPECT_FALSE(intent.Loaded(1, 0, 1, empty));
    EXPECT_FALSE(intent.Active());
    EXPECT_FALSE(intent.Begin(empty, 0));
    empty.state = TRACK_BINDING_LOADING;
    EXPECT_FALSE(intent.Begin(empty, 1));
}
