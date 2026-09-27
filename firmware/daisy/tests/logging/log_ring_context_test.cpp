#include <gtest/gtest.h>

#include "comm/log_ring.h"
#include "config/logging_config.h"
#include "daisy_seed.h"

#include <string>

TEST(LogRingContext, RejectsEveryFormattingEntryBeforeFormatSideEffects) {
    const auto before = WaveX::Log::IsrWrites();
    int written = -1;
    test_ipsr = 28;  // Audio DMA exception.
    WaveX::Log::Printf("unsafe%n", &written);
    WaveX::Log::PrintLine("unsafe%n", &written);
    wavex_daisy_log("unsafe%n", &written);
    wavex_daisy_log_raw("unsafe%n", &written);
    test_ipsr = 0;
    EXPECT_EQ(written, -1);
    EXPECT_EQ(WaveX::Log::IsrWrites() - before, 4u);
}

TEST(LogRingContext, PreservesForegroundFormattingAndNewline) {
    daisy::DaisySeed hardware;
    WaveX::Log::Init(&hardware);
    wavex_daisy_log("value=%d", 42);
    WaveX::Log::Drain();
    EXPECT_EQ(std::string(hardware.usb_handle.packet, hardware.usb_handle.size), "value=42\r\n");
    WaveX::Log::Init(nullptr);
}
