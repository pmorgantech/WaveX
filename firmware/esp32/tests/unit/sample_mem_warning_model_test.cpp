#include "ui/sample_mem_warning_model.h"

#include <gtest/gtest.h>

using wavex_ui::SampleMemWarning;

namespace {
constexpr uint32_t MB = 1u << 20;
constexpr uint32_t kTotal = 80 * MB;  // divides by 10 exactly
}  // namespace

TEST(SampleMemWarning, NoFiguresIsNeverLow) {
    SampleMemWarning w;
    EXPECT_FALSE(w.Observe(false, kTotal, 0, 0));
    EXPECT_FALSE(w.Low());
    EXPECT_FALSE(w.Observe(true, 0, 0, 0));  // memory unavailable on this boot
    EXPECT_FALSE(w.Low());
}

TEST(SampleMemWarning, LowUnderTenPercentFree) {
    SampleMemWarning w;
    EXPECT_FALSE(w.Observe(true, kTotal, kTotal / 10, 6 * MB));
    EXPECT_TRUE(w.Observe(true, kTotal, kTotal / 10 - 1, 6 * MB));
    EXPECT_TRUE(w.Low());
}

TEST(SampleMemWarning, LowWhenTheLargestBlockIsUnderFourMegabytes) {
    SampleMemWarning w;
    EXPECT_FALSE(w.Observe(true, kTotal, 32 * MB, 4 * MB));
    EXPECT_TRUE(w.Observe(true, kTotal, 32 * MB, 4 * MB - 1));  // fragmented, not full
}

TEST(SampleMemWarning, ClearsOnlyPastTheMargin) {
    SampleMemWarning w;
    w.Observe(true, kTotal, 5 * MB, 5 * MB);
    ASSERT_TRUE(w.Low());
    // Back over the low line but under 12% / 5 MB: still low, no flicker.
    EXPECT_FALSE(w.Observe(true, kTotal, kTotal / 10 + MB, 5 * MB));
    EXPECT_TRUE(w.Low());
    EXPECT_FALSE(w.Observe(true, kTotal, 16 * MB, 5 * MB - 1));
    EXPECT_TRUE(w.Low());
    EXPECT_TRUE(w.Observe(true, kTotal, kTotal * 12 / 100 + 1, 5 * MB));
    EXPECT_FALSE(w.Low());
}

TEST(SampleMemWarning, ALostLinkClearsTheWarning) {
    SampleMemWarning w;
    w.Observe(true, kTotal, MB, MB);
    ASSERT_TRUE(w.Low());
    EXPECT_TRUE(w.Observe(false, 0, 0, 0));
    EXPECT_FALSE(w.Low());
}
