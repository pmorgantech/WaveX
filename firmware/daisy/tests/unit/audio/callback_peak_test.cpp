#include "profiling/callback_peak.hpp"

#include <gtest/gtest.h>

using WaveX::Profiling::CallbackPeakWindow;
using WaveX::Profiling::CallbackStage;

TEST(CallbackPeak, SubtractsDynamicChildrenAndKeepsIrqsWithWinningBlock) {
    CallbackPeakWindow window;
    CallbackPeakWindow::Scope queue, batch, voice;
    window.Begin();
    window.Enter(queue, CallbackStage::Queue, 10);
    window.Enter(batch, CallbackStage::BatchTrigger, 20);
    window.Enter(voice, CallbackStage::VoiceStart, 30);
    window.Leave(voice, 40);
    window.Leave(batch, 60);
    window.Leave(queue, 90);
    WaveX::Profiling::CallbackIrqs irqs;
    irqs.handlers[0] = {117, 2, 15};
    irqs.dispatch_cycles = 7;
    window.SetIrqs(irqs);
    window.End(0, 100);
    window.Begin();
    window.End(0, 20);
    const auto& peak = window.Peak();
    EXPECT_EQ(peak.cycles[static_cast<size_t>(CallbackStage::Queue)], 80u);
    EXPECT_EQ(peak.exclusive[static_cast<size_t>(CallbackStage::Queue)], 40u);
    EXPECT_EQ(peak.exclusive[static_cast<size_t>(CallbackStage::BatchTrigger)], 30u);
    EXPECT_EQ(peak.exclusive[static_cast<size_t>(CallbackStage::VoiceStart)], 10u);
    EXPECT_EQ(peak.irqs.handlers[0].cycles, 15u);
    EXPECT_EQ(peak.irqs.dispatch_cycles, 7u);
}

TEST(CallbackPeak, KeepsOneCompleteCallbackRatherThanIndependentStageMaxima) {
    CallbackPeakWindow window;
    window.Begin();
    window.Add(CallbackStage::BatchTrigger, 0, 80);
    window.Add(CallbackStage::Render, 80, 90);
    EXPECT_FALSE(window.End(0, 100));
    window.Begin();
    window.Add(CallbackStage::BatchTrigger, 0, 20);
    window.Add(CallbackStage::BatchTrigger, 20, 40);
    window.Add(CallbackStage::Render, 40, 140);
    EXPECT_FALSE(window.End(0, 150));
    const auto& peak = window.Peak();
    EXPECT_EQ(peak.block, 2u);
    EXPECT_EQ(peak.total, 150u);
    EXPECT_EQ(peak.cycles[static_cast<size_t>(CallbackStage::BatchTrigger)], 40u);
    EXPECT_EQ(peak.calls[static_cast<size_t>(CallbackStage::BatchTrigger)], 2u);
    EXPECT_EQ(peak.cycles[static_cast<size_t>(CallbackStage::Render)], 100u);
}

TEST(CallbackPeak, HandlesCycleWrapAndDropsOldPeakAtWindowBoundary) {
    CallbackPeakWindow window;
    window.Begin();
    window.Add(CallbackStage::Queue, UINT32_MAX - 9, 10);
    EXPECT_FALSE(window.End(UINT32_MAX - 19, 20));
    EXPECT_EQ(window.Peak().total, 40u);
    EXPECT_EQ(window.Peak().cycles[static_cast<size_t>(CallbackStage::Queue)], 20u);
    for (uint32_t i = 1; i < CallbackPeakWindow::kWindowBlocks; ++i) {
        window.Begin();
        EXPECT_EQ(window.End(100, 101), i == CallbackPeakWindow::kWindowBlocks - 1);
    }
    EXPECT_EQ(window.Peak().block, 1u);
    EXPECT_EQ(window.Peak().window, 1u);
    window.Begin();
    EXPECT_FALSE(window.End(0, 2));
    EXPECT_EQ(window.Peak().window, 2u);
    EXPECT_EQ(window.Peak().block, 5001u);
    EXPECT_EQ(window.Peak().total, 2u);
    EXPECT_EQ(window.Peak().cycles[static_cast<size_t>(CallbackStage::Queue)], 0u);
}
