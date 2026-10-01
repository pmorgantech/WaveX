#include "comm/rx_pending.hpp"

#include <gtest/gtest.h>

#include "uart_protocol/frame_scanner.hpp"
#include <array>

using WaveX::Comm::RxPending;
using namespace WaveX::UartProtocol;

TEST(RxPending, InterruptAppendCannotOverwriteDetachedSpan) {
    RxPending<8> pending;
    pending.Init();
    const uint8_t a[]{1, 2, 3, 4, 5, 6, 7, 8};
    pending.Append(a, sizeof(a));
    const auto held = pending.Detach();
    const uint8_t b[]{9, 10, 11, 12, 13, 14, 15, 16};
    pending.Append(b, sizeof(b));         // Interrupt while foreground reads held.
    EXPECT_FALSE(pending.Detach().data);  // Cannot lease a second buffer.
    EXPECT_TRUE(pending.Append(b, sizeof(b)).discarded_pending);
    EXPECT_EQ(std::memcmp(held.data, a, sizeof(a)), 0);
    pending.Release();
    const auto next = pending.Detach();
    EXPECT_NE(next.data, held.data);
    EXPECT_EQ(std::memcmp(next.data, b, sizeof(b)), 0);
    pending.Release();
    pending.Append(a, 3);
    const auto reused = pending.Detach();
    EXPECT_EQ(reused.data, held.data);
    EXPECT_EQ(reused.size, 3u);
    EXPECT_EQ(std::memcmp(reused.data, a, 3), 0);
}

TEST(RxPending, OverflowKeepsLatestSpanAndReportsBothLossKinds) {
    RxPending<8> pending;
    pending.Init();
    const uint8_t bytes[]{0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    EXPECT_EQ(pending.Append(nullptr, 2).accepted, 0u);
    pending.Append(bytes, 3);
    auto result = pending.Append(bytes, sizeof(bytes));
    EXPECT_TRUE(result.truncated);
    EXPECT_TRUE(result.discarded_pending);
    EXPECT_EQ(result.accepted, 8u);
    auto span = pending.Detach();
    ASSERT_EQ(span.size, 8u);
    EXPECT_EQ(std::memcmp(span.data, bytes + 2, 8), 0);
    pending.Release();
    EXPECT_FALSE(pending.HasPending());
    EXPECT_FALSE(pending.Detach().data);
}

TEST(RxPending, FragmentedFramesSurviveAlternatingBuffersAndScannerCompaction) {
    RxPending<64> pending;
    pending.Init();
    std::array<uint8_t, 128> storage{};
    FrameScanner scanner(storage.data(), storage.size());
    ScanStats stats;
    const uint8_t payload[]{12, 34, 56};
    std::array<uint8_t, 64> frame{};
    const auto n =
        CreateUartPacket(frame.data(), frame.size(), 0x01, payload, sizeof(payload), 1, 0);
    ASSERT_GT(n, 0u);
    size_t received = 0;
    for (int repeat = 0; repeat < 100; ++repeat) {
        // Split each valid frame across several IRQ/main ownership handoffs.
        for (size_t offset = 0; offset < n;) {
            const size_t count = std::min(size_t{3}, n - offset);
            pending.Append(frame.data() + offset, count);
            offset += count;
            const auto span = pending.Detach();
            scanner.Append(span.data, span.size, stats);
            pending.Release();
            scanner.Scan(
                [&](const uint8_t* data, size_t size) {
                    EXPECT_EQ(size, n);
                    EXPECT_EQ(std::memcmp(data, frame.data(), n), 0);
                    ++received;
                },
                stats);
        }
    }
    EXPECT_EQ(received, 100u);
    EXPECT_EQ(stats.dropped_bytes, 0u);
    EXPECT_EQ(stats.crc_errors, 0u);
    EXPECT_EQ(stats.sync_errors, 0u);
}
