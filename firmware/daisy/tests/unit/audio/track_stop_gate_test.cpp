#include "audio/track_stop_gate.hpp"

#include <gtest/gtest.h>

namespace {
using namespace WaveX::AudioEngine;

struct TrackStopGateTest : ::testing::Test {
    void SetUp() override {
        fence.Init();
        gate.Init(fence);
    }
    uint16_t Consume() {
        uint16_t stopped = 0;
        fence.ConsumeAndStop([&](uint16_t tracks) { stopped = tracks; });
        return stopped;
    }
    CallbackStopFence fence;
    TrackStopGate gate;
};

TEST_F(TrackStopGateTest, NoTracksNeedNoStop) {
    EXPECT_EQ(gate.Request(0, 0), StopState::Stopped);
    EXPECT_FALSE(fence.ConsumeAndStop([](uint16_t) { ADD_FAILURE(); }));
}

TEST_F(TrackStopGateTest, PendingUntilTheCallbackAcknowledgesThenStopped) {
    EXPECT_EQ(gate.Request(0x6, 0), StopState::Pending);
    EXPECT_EQ(gate.Request(0x6, 1), StopState::Pending);  // retrying does not re-request
    EXPECT_EQ(Consume(), 0x6);
    EXPECT_EQ(gate.Request(0x6, 2), StopState::Stopped);
    EXPECT_EQ(gate.Request(0x2, 3), StopState::Stopped);  // a subset is covered
}

TEST_F(TrackStopGateTest, ACallbackThatNeverRunsIsRefusedAndNeverCutsLater) {
    EXPECT_EQ(gate.Request(0x1, 100), StopState::Pending);
    EXPECT_EQ(gate.Request(0x1, 109), StopState::Pending);
    EXPECT_EQ(gate.Request(0x1, 110), StopState::Refused);
    EXPECT_EQ(Consume(), 0);  // a late callback stops nothing
}

TEST_F(TrackStopGateTest, WideningAPendingStopKeepsEveryTrack) {
    EXPECT_EQ(gate.Request(0x1, 0), StopState::Pending);
    EXPECT_EQ(gate.Request(0x8, 1), StopState::Pending);
    EXPECT_EQ(Consume(), 0x9);
    EXPECT_EQ(gate.Request(0x1, 2), StopState::Stopped);
    EXPECT_EQ(gate.Request(0x8, 2), StopState::Stopped);
}

TEST_F(TrackStopGateTest, WideningKeepsTheFirstRequestsDeadline) {
    EXPECT_EQ(gate.Request(0x1, 0), StopState::Pending);
    EXPECT_EQ(gate.Request(0x3, 9), StopState::Pending);
    EXPECT_EQ(gate.Request(0x3, 10), StopState::Refused);
}

TEST_F(TrackStopGateTest, RepublishingVoidsTheCreditAndWithdrawsTheStop) {
    EXPECT_EQ(gate.Request(0x3, 0), StopState::Pending);
    gate.Reopened(0x1);  // Track 0 plays again: its stop must not happen
    EXPECT_EQ(Consume(), 0x2);
    EXPECT_EQ(gate.Request(0x2, 1), StopState::Stopped);
    gate.Reopened(0xffff);
    EXPECT_EQ(gate.Request(0x2, 2), StopState::Pending);  // asks again
}

TEST_F(TrackStopGateTest, OtherFenceUsersDoNotDisturbTheGate) {
    const uint32_t loader = fence.RequestStop(0x10);  // the Voice loader's own stop
    EXPECT_EQ(gate.Request(0x1, 0), StopState::Pending);
    EXPECT_EQ(Consume(), 0x11);
    EXPECT_TRUE(fence.Complete(loader));
    EXPECT_EQ(gate.Request(0x1, 1), StopState::Stopped);
}
}  // namespace
