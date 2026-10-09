#include "ui/play_controls_model.h"

#include <gtest/gtest.h>
using namespace WaveX::Protocol;
TEST(PlayControlsModel, RejectsStaleIdentityAndExpiresConfirmedValues) {
    wavex_ui::PlayControlsModel model;
    model.Reset(2, 5, 90);
    model.Requested(0, 10, 100);
    VoiceEditSyncMessage reply;
    reply.request_id = 9;
    reply.voice = 5;
    reply.voice_id = 90;
    reply.valid = 1;
    reply.sound.cutoff_hz = 200;
    EXPECT_FALSE(model.Accept(reply, 101));
    reply.request_id = 10;
    reply.voice = 1;  // another Voice's slot
    EXPECT_FALSE(model.Accept(reply, 101));
    reply.voice = 5;
    reply.voice_id = 91;  // the slot was reused by another Voice
    EXPECT_FALSE(model.Accept(reply, 101));
    reply.voice_id = 90;
    ASSERT_TRUE(model.Accept(reply, 101));
    EXPECT_NEAR(model.Value(0), 21845, 1);
    EXPECT_TRUE(model.Ready(0, 1600));
    EXPECT_FALSE(model.Ready(0, 1601));
    model.Reset(3, 6, 91);
    EXPECT_FALSE(model.Accept(reply, 2000));
    EXPECT_FALSE(model.Ready(0, 2000));
}
TEST(PlayControlsModel, EditInvalidatesReadinessAndOldOutstandingReply) {
    wavex_ui::PlayControlsModel model;
    model.Reset(0, 0, 0);
    model.Requested(0, 1, 0);
    VoiceEditSyncMessage reply;
    reply.request_id = 1;
    reply.valid = 1;
    ASSERT_TRUE(model.Accept(reply, 1));
    model.Requested(0, 2, 20);
    model.Edited(0);
    reply.request_id = 2;
    EXPECT_FALSE(model.Accept(reply, 21));
    EXPECT_FALSE(model.Ready(0, 21));
    EXPECT_TRUE(model.Due(0, 21));
}
TEST(PlayControlsModel, EnvelopeReadbackAndWireRangeAreExplicit) {
    wavex_ui::PlayControlsModel model;
    model.Reset(0, 0, 0);
    model.Requested(1, 42, 0);
    VoiceModSyncMessage reply;
    reply.request_id = 42;
    reply.valid = 1;
    reply.envelopes[0] = {.501f, .101f, .25f, 12.f};
    ASSERT_TRUE(model.Accept(reply, 1));
    EXPECT_NEAR(model.Value(2), 16384, 1);
    EXPECT_NEAR(model.Value(3), 3277, 1);
    EXPECT_NEAR(model.Value(4), 16384, 1);
    EXPECT_TRUE(model.Ready(2, 2));
    EXPECT_FALSE(model.Ready(5, 2));  // Never jump 12-second release to the 2-second CC limit.
}
