#include "profiling/callback_irqs.hpp"

#include <gtest/gtest.h>

using WaveX::Profiling::CallbackIrqTracker;

TEST(CallbackIrqs, CountsOnlyCallbackOverlapAndExcludesNestedHandlerTime) {
    CallbackIrqTracker tracker;
    auto foreground = tracker.Enter(117, 0);
    tracker.Exit(foreground, 10);  // Before callback: ignored.
    auto audio_parent = tracker.Enter(27, 100);
    tracker.Begin(120);
    auto audio = tracker.Enter(117, 130);
    auto usb = tracker.Enter(50, 140);
    tracker.Exit(usb, 160);
    tracker.Exit(audio, 170);
    audio = tracker.Enter(117, 180);
    tracker.Exit(audio, 190);
    tracker.End(200);
    tracker.Exit(audio_parent, 210);
    foreground = tracker.Enter(50, 220);
    tracker.Exit(foreground, 250);  // Completed snapshot stays immutable.
    const auto& snapshot = tracker.Snapshot();
    EXPECT_EQ(snapshot.callback_exception, 27u);
    EXPECT_EQ(snapshot.dispatch_cycles, 20u);
    EXPECT_EQ(snapshot.handlers[0].exception, 117u);
    EXPECT_EQ(snapshot.handlers[0].calls, 2u);
    EXPECT_EQ(snapshot.handlers[0].cycles, 30u);
    EXPECT_EQ(snapshot.handlers[1].exception, 50u);
    EXPECT_EQ(snapshot.handlers[1].cycles, 20u);
    EXPECT_EQ(snapshot.handlers[2].exception, 0u);
}

TEST(CallbackIrqs, ReportsBoundedOverflowAndResetsEachCallback) {
    CallbackIrqTracker tracker;
    tracker.Enter(27, 0);
    tracker.Begin(10);
    for (uint32_t i = 0; i < 10; ++i) {
        const auto parent = tracker.Enter(100 + i, 20 + i * 10);
        tracker.Exit(parent, 25 + i * 10);
    }
    tracker.End(130);
    EXPECT_EQ(tracker.Snapshot().overflow_calls, 2u);
    EXPECT_EQ(tracker.Snapshot().overflow_cycles, 10u);
    tracker.Begin(140);
    tracker.End(150);
    EXPECT_EQ(tracker.Snapshot().overflow_calls, 0u);
    EXPECT_EQ(tracker.Snapshot().overflow_cycles, 0u);
    EXPECT_EQ(tracker.Snapshot().handlers[0].exception, 0u);
}

TEST(CallbackIrqs, WrapsCyclesAndRestoresInterruptedParentEntryTime) {
    CallbackIrqTracker tracker;
    tracker.Enter(27, UINT32_MAX - 19);
    auto parent = tracker.Enter(117, UINT32_MAX - 15);
    tracker.Exit(parent, UINT32_MAX - 10);
    tracker.Begin(UINT32_MAX - 9);
    parent = tracker.Enter(117, UINT32_MAX - 4);
    tracker.Exit(parent, 5);
    tracker.End(10);
    EXPECT_EQ(tracker.Snapshot().dispatch_cycles, 10u);
    EXPECT_EQ(tracker.Snapshot().handlers[0].cycles, 10u);
}
