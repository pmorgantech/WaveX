#include "comm/rate_limited_log.h"

#include <gtest/gtest.h>

using WaveX::Comm::RateLimitedLog;

TEST(RateLimitedLog, LogsTheFirstFailureAndCountsTheRestUntilTheIntervalPasses) {
    RateLimitedLog log(1000);
    uint32_t suppressed = 99;
    EXPECT_TRUE(log.Record(5000, suppressed));
    EXPECT_EQ(suppressed, 0u);
    for (uint32_t t = 5001; t < 5501; ++t)
        EXPECT_FALSE(log.Record(t, suppressed));
    EXPECT_FALSE(log.Record(5999, suppressed));
    EXPECT_TRUE(log.Record(6000, suppressed));
    EXPECT_EQ(suppressed, 501u);
    EXPECT_EQ(log.total(), 503u);
}

TEST(RateLimitedLog, AFailureAfterAQuietIntervalLogsAtOnceWithNothingSuppressed) {
    RateLimitedLog log(1000);
    uint32_t suppressed = 0;
    EXPECT_TRUE(log.Record(0, suppressed));
    EXPECT_TRUE(log.Record(60000, suppressed));
    EXPECT_EQ(suppressed, 0u);
}

TEST(RateLimitedLog, SurvivesTheMillisecondClockWrapping) {
    RateLimitedLog log(1000);
    uint32_t suppressed = 0;
    EXPECT_TRUE(log.Record(0xFFFFFF00u, suppressed));
    EXPECT_FALSE(log.Record(0x00000010u, suppressed));  // 272 ms later
    EXPECT_TRUE(log.Record(0x00000400u, suppressed));   // 1280 ms later
    EXPECT_EQ(suppressed, 1u);
}
