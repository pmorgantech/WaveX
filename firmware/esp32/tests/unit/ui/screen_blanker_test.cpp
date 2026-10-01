#include "ui/screen_blanker.h"

#include <gtest/gtest.h>

namespace {

TEST(ScreenBlankerTest, BlanksOnceAfterFiveMinutesOfInactivity) {
    wavex_ui::ScreenBlanker blanker;
    blanker.Init(1000);

    EXPECT_FALSE(blanker.ShouldBlank(1000 + wavex_ui::ScreenBlanker::kTimeoutMs - 1));
    EXPECT_TRUE(blanker.ShouldBlank(1000 + wavex_ui::ScreenBlanker::kTimeoutMs));
    EXPECT_TRUE(blanker.blanked());
    EXPECT_FALSE(blanker.ShouldBlank(1000 + wavex_ui::ScreenBlanker::kTimeoutMs + 1));
}

TEST(ScreenBlankerTest, ActivityResetsTheTimeoutAndWakesOnlyOnce) {
    wavex_ui::ScreenBlanker blanker;
    blanker.Init(0);

    blanker.RecordActivity(wavex_ui::ScreenBlanker::kTimeoutMs - 1);
    EXPECT_FALSE(blanker.ShouldBlank(wavex_ui::ScreenBlanker::kTimeoutMs));
    EXPECT_TRUE(blanker.ShouldBlank(2 * wavex_ui::ScreenBlanker::kTimeoutMs - 1));

    EXPECT_TRUE(blanker.ShouldWake(2 * wavex_ui::ScreenBlanker::kTimeoutMs));
    EXPECT_FALSE(blanker.blanked());
    EXPECT_FALSE(blanker.ShouldWake(2 * wavex_ui::ScreenBlanker::kTimeoutMs + 1));
}

TEST(ScreenBlankerTest, TimeoutIsCorrectAcrossMillisecondCounterWrap) {
    wavex_ui::ScreenBlanker blanker;
    const uint32_t start = 0xFFFFFF00u;
    blanker.Init(start);

    EXPECT_FALSE(blanker.ShouldBlank(start + wavex_ui::ScreenBlanker::kTimeoutMs - 1));
    EXPECT_TRUE(blanker.ShouldBlank(start + wavex_ui::ScreenBlanker::kTimeoutMs));
}

TEST(ScreenBlankerTest, NewActivityAfterClockSnapshotDoesNotBlank) {
    wavex_ui::ScreenBlanker blanker;
    blanker.Init(0);

    // UI sampled its clock, then the other core published a touch timestamp.
    blanker.RecordActivity(1001);
    EXPECT_FALSE(blanker.ShouldBlank(1000));
    EXPECT_FALSE(blanker.blanked());
    EXPECT_FALSE(blanker.ShouldBlank(1001));
    EXPECT_FALSE(blanker.ShouldBlank(1001 + wavex_ui::ScreenBlanker::kTimeoutMs - 1));
    EXPECT_TRUE(blanker.ShouldBlank(1001 + wavex_ui::ScreenBlanker::kTimeoutMs));
}

TEST(ScreenBlankerTest, NewActivityAcrossClockWrapDoesNotBlank) {
    wavex_ui::ScreenBlanker blanker;
    blanker.Init(0xfffffff0u);
    blanker.RecordActivity(0);

    EXPECT_FALSE(blanker.ShouldBlank(0xffffffffu));
    EXPECT_FALSE(blanker.ShouldBlank(0));
    EXPECT_FALSE(blanker.ShouldBlank(wavex_ui::ScreenBlanker::kTimeoutMs - 1));
    EXPECT_TRUE(blanker.ShouldBlank(wavex_ui::ScreenBlanker::kTimeoutMs));
}

}  // namespace

TEST(ScreenBlankerTest, PolicyChangesResetCountdownAndOffNeverBlanks) {
    wavex_ui::ScreenBlanker b;
    b.Init(0);
    EXPECT_TRUE(b.SetTimeout(60000, 2000));
    EXPECT_FALSE(b.ShouldBlank(61999));
    EXPECT_TRUE(b.ShouldBlank(62000));
    EXPECT_TRUE(b.SetTimeout(0, 63000));
    EXPECT_TRUE(b.blanked());  // hardware wake still belongs to owner
    EXPECT_TRUE(b.ShouldWake(63000));
    EXPECT_FALSE(b.ShouldBlank(4000000000u));
    EXPECT_TRUE(b.SetTimeout(1800000, 0xffff0000u));
    EXPECT_FALSE(b.SetTimeout(1800000, 0xffff1000u));
    EXPECT_FALSE(b.ShouldBlank(0xffff0000u + 1799999u));
    EXPECT_TRUE(b.ShouldBlank(0xffff0000u + 1800000u));
}
