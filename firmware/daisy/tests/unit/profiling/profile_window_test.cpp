#include "profiling/profile_window.hpp"

#include <gtest/gtest.h>

using namespace WaveX::Profiling;

TEST(ProfileWindow, InterruptAtBoundaryAndDuringPrintCannotLosePeak) {
    ProfileWindows<2> windows;
    const auto audio = windows.Register("audio");
    const auto foreground = windows.Register("foreground");
    EXPECT_EQ(windows.Register("full"), UINT32_MAX);
    windows.Record(audio, 0, 100);
    windows.PrepareNext();
    windows.Record(audio, 0, 900);  // IRQ immediately before the handoff.
    const auto first = windows.PublishNext();
    windows.Record(audio, 0, 1000);  // IRQ while foreground prints first.
    windows.Record(foreground, 0, 25);
    EXPECT_EQ(first.sequence, 1u);
    EXPECT_EQ(first.count, 2u);
    EXPECT_EQ(first.zones[audio].entry_count, 2u);
    EXPECT_EQ(first.zones[audio].max_cycles, 900u);
    EXPECT_EQ(first.zones[audio].GetAvgCycles(), 500u);
    EXPECT_EQ(first.zones[foreground].entry_count, 0u);
    windows.PrepareNext();  // Prior view's lifetime ends here.
    const auto second = windows.PublishNext();
    EXPECT_EQ(second.sequence, 2u);
    EXPECT_EQ(second.zones[audio].entry_count, 1u);
    EXPECT_EQ(second.zones[audio].max_cycles, 1000u);
    EXPECT_EQ(second.zones[foreground].total_cycles, 25u);
    EXPECT_STREQ(second.zones[audio].name, "audio");
}

TEST(ProfileWindow, DwtWrapAndWideTotalSurvivePublication) {
    ProfileWindows<1> windows;
    const auto id = windows.Register("audio");
    windows.Record(id, UINT32_MAX - 9, 10);
    windows.Record(id, 0, UINT32_MAX);
    windows.Record(id, 0, UINT32_MAX);
    EXPECT_EQ(windows.Record(1, 0, 1), nullptr);
    windows.PrepareNext();
    const auto snapshot = windows.PublishNext();
    EXPECT_EQ(snapshot.zones[id].total_cycles, 2ull * UINT32_MAX + 20);
    EXPECT_EQ(snapshot.zones[id].min_cycles, 20u);
    EXPECT_EQ(snapshot.zones[id].last_cycles, UINT32_MAX);
}

TEST(ProfileWindow, DisconnectedAndSaturatedTraceHaveOneAttempt) {
    struct Sink {
        bool enabled = false, ready = false;
        unsigned checks = 0, writes = 0;
        uint32_t value = 0;
        bool Enabled() const { return enabled; }
        bool Ready() {
            ++checks;
            return ready;
        }
        void Write(uint32_t v) {
            ++writes;
            value = v;
        }
    } sink;
    EXPECT_FALSE(TryTrace(sink, 123));
    EXPECT_EQ(sink.checks, 0u);
    sink.enabled = true;
    EXPECT_FALSE(TryTrace(sink, 123));
    EXPECT_EQ(sink.checks, 1u);
    EXPECT_EQ(sink.writes, 0u);
    sink.ready = true;
    EXPECT_TRUE(TryTrace(sink, 456));
    EXPECT_EQ(sink.checks, 2u);
    EXPECT_EQ(sink.writes, 1u);
    EXPECT_EQ(sink.value, 456u);
}
