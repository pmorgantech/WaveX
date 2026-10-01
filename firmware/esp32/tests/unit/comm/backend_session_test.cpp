#include "backend_session.h"

#include <gtest/gtest.h>

using WaveX::Comm::BackendSessionState;

TEST(BackendSession, ShortRebootWithIdenticalUptimeRetiresIdentity) {
    BackendSessionState state;
    state.Observe(UINT64_C(0x123456789abcdef0), 10, 1000);
    const auto first = state.Read(10, 1000);
    state.Observe(UINT64_C(0x123456779abcdef0), 11, 1000);
    const auto next = state.Read(11, 1000);
    EXPECT_NE(first.boot, next.boot);
    EXPECT_NE(first.epoch, next.epoch);
}
TEST(BackendSession, ExpiryCannotReviveOldSelectionWhenSameBootReturns) {
    BackendSessionState state;
    state.Observe(42, 0, 1000);
    const auto first = state.Read(0, 1000);
    EXPECT_EQ(state.Read(999, 1000).epoch, first.epoch);
    const auto expired = state.Read(1000, 1000);
    EXPECT_EQ(expired.boot, 0u);
    EXPECT_NE(expired.epoch, first.epoch);
    EXPECT_EQ(state.Read(2000, 1000).epoch, expired.epoch);
    state.Observe(42, 2001, 1000);
    EXPECT_EQ(state.Read(2001, 1000).boot, first.boot);
    EXPECT_NE(state.Read(2001, 1000).epoch, first.epoch);
}
TEST(BackendSession, HeartbeatsDetectUnobservedTimeoutAndIgnoreClockWrap) {
    BackendSessionState state;
    state.Observe(42, UINT32_MAX - 100, 1000);
    const auto epoch = state.Read(UINT32_MAX - 100, 1000).epoch;
    state.Observe(42, 100, 1000);
    EXPECT_EQ(state.Read(100, 1000).epoch, epoch);
    state.Observe(42, 1200, 1000);
    EXPECT_NE(state.Read(1200, 1000).epoch, epoch);
}
TEST(BackendSession, MissingBootIdentityFailsClosed) {
    BackendSessionState state;
    state.Observe(42, 10, 1000);
    const auto epoch = state.Read(10, 1000).epoch;
    state.Observe(0, 11, 1000);
    EXPECT_EQ(state.Read(11, 1000).boot, 0u);
    EXPECT_NE(state.Read(11, 1000).epoch, epoch);
}
