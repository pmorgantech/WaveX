#include "ui/backlight_state.h"

#include <gtest/gtest.h>

#include <atomic>
#include <vector>

namespace {

class BacklightStateTest : public ::testing::Test {
   protected:
    void SetUp() override { state.Init(0); }

    bool Service(uint32_t now, uint32_t activity, uint8_t brightness, uint32_t timeout = 100) {
        return state.Service(now, activity, timeout, brightness, [this](uint8_t target) {
            writes.push_back(target);
            return !fail;
        });
    }

    wavex_ui::BacklightState state;
    std::vector<uint8_t> writes;
    bool fail = false;
};

TEST_F(BacklightStateTest, PreviewsRollbackAndIdleOnlyWriteChanges) {
    ASSERT_TRUE(Service(0, 0, 60));
    ASSERT_TRUE(Service(1, 0, 60));
    ASSERT_TRUE(Service(2, 2, 80));
    ASSERT_TRUE(Service(3, 3, 60));
    EXPECT_EQ(writes, (std::vector<uint8_t>{60, 80, 60}));
    EXPECT_FALSE(state.blanked());
}

TEST_F(BacklightStateTest, CompletingWriteCannotEraseNewRequest) {
    ASSERT_TRUE(Service(0, 0, 60));
    std::atomic<uint8_t> requested{80};
    ASSERT_TRUE(state.Service(1, 1, 100, requested.load(), [&](uint8_t target) {
        writes.push_back(target);
        // A settings callback publishes rollback while the old I2C write runs.
        requested.store(60);
        return true;
    }));
    ASSERT_EQ(requested.load(), 60);
    ASSERT_TRUE(Service(2, 2, requested.load()));
    EXPECT_EQ(writes, (std::vector<uint8_t>{60, 80, 60}));
}

TEST_F(BacklightStateTest, BlankedPreviewWaitsForActivityAndUsesLatestRequest) {
    ASSERT_TRUE(Service(0, 0, 60));
    ASSERT_TRUE(Service(100, 0, 60));
    ASSERT_TRUE(state.blanked());
    ASSERT_TRUE(Service(101, 0, 80));
    ASSERT_TRUE(Service(102, 0, 40));
    EXPECT_EQ(writes, (std::vector<uint8_t>{60, 0}));
    ASSERT_TRUE(Service(103, 103, 40));
    EXPECT_FALSE(state.blanked());
    EXPECT_EQ(writes, (std::vector<uint8_t>{60, 0, 40}));
}

TEST_F(BacklightStateTest, FailedBlankRetriesNextPassWithoutNewTimeout) {
    ASSERT_TRUE(Service(0, 0, 60));
    fail = true;
    EXPECT_FALSE(Service(100, 0, 60));
    EXPECT_FALSE(state.blanked());
    fail = false;
    EXPECT_TRUE(Service(101, 0, 60));
    EXPECT_TRUE(state.blanked());
    EXPECT_EQ(writes, (std::vector<uint8_t>{60, 0, 0}));
}

TEST_F(BacklightStateTest, FailedWakeRetainsActivityAndAcceptsNewBrightness) {
    ASSERT_TRUE(Service(0, 0, 60));
    ASSERT_TRUE(Service(100, 0, 60));
    fail = true;
    EXPECT_FALSE(Service(101, 101, 80));
    EXPECT_TRUE(state.blanked());
    fail = false;
    ASSERT_TRUE(Service(102, 101, 40));
    EXPECT_FALSE(state.blanked());
    EXPECT_EQ(writes, (std::vector<uint8_t>{60, 0, 80, 40}));
}

TEST_F(BacklightStateTest, DisabledBlankingWakesAndRetriesFailedWrite) {
    ASSERT_TRUE(Service(0, 0, 60));
    ASSERT_TRUE(Service(100, 0, 60));
    fail = true;
    EXPECT_FALSE(Service(101, 0, 60, 0));
    EXPECT_TRUE(state.blanked());
    fail = false;
    ASSERT_TRUE(Service(102, 0, 60, 0));
    EXPECT_FALSE(state.blanked());
    ASSERT_TRUE(Service(10000, 0, 60, 0));
    EXPECT_EQ(writes, (std::vector<uint8_t>{60, 0, 60, 60}));
}

TEST_F(BacklightStateTest, FailedInitialWriteRemainsUnconfirmed) {
    fail = true;
    EXPECT_FALSE(Service(0, 0, 60));
    fail = false;
    ASSERT_TRUE(Service(1, 0, 60));
    ASSERT_TRUE(Service(2, 0, 60));
    EXPECT_EQ(writes, (std::vector<uint8_t>{60, 60}));
}

}  // namespace
