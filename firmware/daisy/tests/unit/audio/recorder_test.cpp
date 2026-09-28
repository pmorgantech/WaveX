#include "audio/recorder.hpp"

#include <gtest/gtest.h>

#include <array>
#include <thread>
#include <vector>

using WaveX::Recording::Capture;
namespace {
struct RecorderFixture : testing::Test {
    Capture capture;
    std::array<int16_t, 16> history{}, ring{};
    std::array<int16_t, 64> take{};
    void Setup(uint8_t channels = 1,
               uint32_t preroll = 3,
               uint16_t threshold = 0,
               uint32_t maximum = 16,
               uint32_t ring_frames = 8) {
        ASSERT_TRUE(
            capture.Configure({maximum, preroll, threshold, channels},
                              {history.data(), ring.data(), take.data(), ring_frames, 32, 8}));
        capture.Arm();
    }
};
TEST_F(RecorderFixture, ManualStartKeepsLatestPrerollInOrderAndStopDrains) {
    Setup();
    const int16_t before[] = {1, 2, 3, 4, 5};
    capture.Process(before, 5);
    EXPECT_EQ(capture.Drain(100), 0u);
    capture.Start();
    const int16_t after[] = {6, 7};
    capture.Process(after, 2);
    capture.Stop();
    EXPECT_FALSE(capture.Complete());
    EXPECT_EQ(capture.Drain(2), 2u);
    EXPECT_EQ(capture.Drain(100), 3u);
    ASSERT_TRUE(capture.Complete());
    EXPECT_EQ(capture.Reason(), Capture::End::Manual);
    EXPECT_EQ(std::vector<int16_t>(take.begin(), take.begin() + 5),
              (std::vector<int16_t>{3, 4, 5, 6, 7}));
}
TEST_F(RecorderFixture, EitherStereoChannelTriggersAndTriggerFrameOccursOnce) {
    Setup(2, 2, 32768);
    const int16_t pcm[] = {1, 2, 3, 4, 5, -32768, 7, 8};
    capture.Process(pcm, 4);
    capture.Stop();
    capture.Drain(100);
    ASSERT_TRUE(capture.Complete());
    EXPECT_EQ(capture.Frames(), 4u);
    EXPECT_EQ(std::memcmp(pcm, take.data(), sizeof(pcm)), 0);
}
TEST_F(RecorderFixture, MaximumIncludesPrerollAndLeavesGuardSamplesUntouched) {
    take.fill(99);
    Setup(1, 2, 0, 4);
    const int16_t pcm[] = {1, 2, 3, 4, 5};
    capture.Process(pcm, 3);
    capture.Start();
    capture.Process(pcm + 3, 2);
    capture.Drain(100);
    EXPECT_EQ(capture.Reason(), Capture::End::Limit);
    EXPECT_EQ(capture.Frames(), 4u);
    EXPECT_EQ(take[0], 2);
    EXPECT_EQ(take[3], 5);
    EXPECT_EQ(take[4], 99);
}
TEST_F(RecorderFixture, OverflowStopsAndRetainsContiguousPrefix) {
    Setup(1, 0, 0, 16, 2);
    capture.Start();
    const int16_t pcm[] = {1, 2, 3, 4};
    capture.Process(pcm, 4);
    capture.Drain(100);
    ASSERT_TRUE(capture.Complete());
    EXPECT_EQ(capture.Reason(), Capture::End::Overflow);
    EXPECT_EQ(capture.Frames(), 2u);
    EXPECT_EQ(take[0], 1);
    EXPECT_EQ(take[1], 2);
    capture.Process(pcm, 4);
    EXPECT_EQ(capture.Drain(100), 0u);
}
TEST_F(RecorderFixture, DrainWrapsRingWithoutDuplicatingFrames) {
    Setup(1, 0, 0, 12, 3);
    capture.Start();
    for (int16_t i = 0; i < 12; ++i) {
        capture.Process(&i, 1);
        if (i % 2)
            capture.Drain(2);
    }
    capture.Drain(100);
    ASSERT_TRUE(capture.Complete());
    for (int16_t i = 0; i < 12; ++i)
        EXPECT_EQ(take[static_cast<size_t>(i)], i);
}
TEST_F(RecorderFixture, DisarmDoesNotPublishPrerollAsATake) {
    Setup();
    const int16_t pcm[] = {1, 2};
    capture.Process(pcm, 2);
    capture.Stop();
    EXPECT_EQ(capture.Drain(100), 0u);
    EXPECT_TRUE(capture.Complete());
    EXPECT_EQ(capture.Frames(), 0u);
}
TEST_F(RecorderFixture, RejectsInconsistentBuffersAndConfig) {
    Capture::Buffers b{history.data(), ring.data(), take.data(), 8, 32, 8};
    EXPECT_FALSE(capture.Configure({0, 0, 0, 1}, b));
    EXPECT_FALSE(capture.Configure({33, 0, 0, 1}, b));
    EXPECT_FALSE(capture.Configure({8, 8, 0, 1}, b));
    EXPECT_FALSE(capture.Configure({16, 9, 0, 1}, b));
    EXPECT_FALSE(capture.Configure({16, 0, 32769, 1}, b));
    EXPECT_FALSE(capture.Configure({16, 0, 0, 3}, b));
    b.ring_frames = 0;
    EXPECT_FALSE(capture.Configure({16, 0, 0, 1}, b));
}
TEST(RecorderCapture, ProducerAndConsumerPreservePublicationOrder) {
    Capture capture;
    std::array<int16_t, 2048> ring{}, take{};
    ASSERT_TRUE(
        capture.Configure({2048, 0, 0, 1}, {nullptr, ring.data(), take.data(), 2048, 2048, 0}));
    capture.Arm();
    capture.Start();
    std::thread producer([&] {
        for (int16_t i = 0; i < 2048; ++i)
            capture.Process(&i, 1);
    });
    while (!capture.Complete())
        capture.Drain(7);
    producer.join();
    ASSERT_EQ(capture.Frames(), 2048u);
    for (int16_t i = 0; i < 2048; ++i)
        EXPECT_EQ(take[static_cast<size_t>(i)], i);
}
TEST(RecorderCapture, BlockAndFrameInputPreservePrerollOnsetWrapLimitAndOverflow) {
    // Identical consumer schedules make input partitioning the only variable.
    // Small rings/history force wrapping, prefix overwrites and early stops.
    for (uint8_t channels: {1, 2}) {
        for (uint32_t preroll: {0u, 1u, 3u, 7u}) {
            for (uint32_t ring_frames: {1u, 5u, 17u}) {
                for (uint16_t threshold: {0, 30000}) {
                    for (uint32_t onset: {0u, 1u, 7u, 19u, 31u}) {
                        for (uint32_t maximum: {8u, 40u}) {
                            SCOPED_TRACE(testing::Message()
                                         << unsigned(channels) << '/' << preroll << '/'
                                         << ring_frames << '/' << threshold << '/' << onset << '/'
                                         << maximum);
                            Capture block, frame;
                            std::array<int16_t, 18> bh, fh;
                            std::array<int16_t, 36> br, fr;
                            std::array<int16_t, 82> bt, ft;
                            bh.fill(12345);
                            fh = bh;
                            br.fill(12345);
                            fr = br;
                            bt.fill(12345);
                            ft = bt;
                            const Capture::Config config{maximum, preroll, threshold, channels};
                            ASSERT_TRUE(block.Configure(
                                config,
                                {bh.data() + 1, br.data() + 1, bt.data() + 1, ring_frames, 40, 8}));
                            ASSERT_TRUE(frame.Configure(
                                config,
                                {fh.data() + 1, fr.data() + 1, ft.data() + 1, ring_frames, 40, 8}));
                            block.Arm();
                            frame.Arm();
                            std::array<int16_t, 128> pcm{};
                            for (uint32_t i = 0; i < 64; ++i) {
                                for (uint8_t c = 0; c < channels; ++c)
                                    pcm[i * channels + c] = int16_t(i * 2 + c + 1);
                            }
                            pcm[onset * channels + channels - 1] = -32768;
                            uint32_t offset = 0;
                            for (uint32_t count: {0u, 2u, 11u, 1u, 17u, 3u, 30u}) {
                                if (!threshold && offset == 14) {
                                    block.Start();
                                    frame.Start();
                                }
                                block.Process(pcm.data() + offset * channels, count);
                                for (uint32_t i = 0; i < count; ++i)
                                    frame.Process(pcm.data() + (offset + i) * channels, 1);
                                offset += count;
                                EXPECT_EQ(block.State(), frame.State());
                                EXPECT_EQ(block.Reason(), frame.Reason());
                                EXPECT_EQ(block.Drain(3), frame.Drain(3));
                                EXPECT_EQ(block.Frames(), frame.Frames());
                                EXPECT_EQ(bt, ft);
                            }
                            block.Stop();
                            frame.Stop();
                            EXPECT_EQ(block.Drain(100), frame.Drain(100));
                            EXPECT_TRUE(block.Complete());
                            EXPECT_TRUE(frame.Complete());
                            EXPECT_EQ(block.Reason(), frame.Reason());
                            EXPECT_EQ(bt, ft);
                            EXPECT_EQ(bh, fh);
                            EXPECT_EQ(br, fr);
                            EXPECT_EQ(bt.front(), 12345);
                            EXPECT_EQ(bt.back(), 12345);
                            EXPECT_EQ(bh.front(), 12345);
                            EXPECT_EQ(bh.back(), 12345);
                            EXPECT_EQ(br.front(), 12345);
                            EXPECT_EQ(br.back(), 12345);
                        }
                    }
                }
            }
        }
    }
}
TEST(RecorderCapture, BlockPublicationIsCompleteBeforeConcurrentDrain) {
    Capture capture;
    std::array<int16_t, 4096> ring{}, take{}, input{};
    for (size_t i = 0; i < input.size(); ++i)
        input[i] = static_cast<int16_t>(i);
    ASSERT_TRUE(
        capture.Configure({2048, 0, 0, 2}, {nullptr, ring.data(), take.data(), 2048, 2048, 0}));
    capture.Arm();
    capture.Start();
    std::thread producer([&] {
        for (uint32_t i = 0; i < 2048; i += 32)
            capture.Process(input.data() + i * 2, 32);
    });
    while (!capture.Complete())
        capture.Drain(7);
    producer.join();
    ASSERT_EQ(capture.Frames(), 2048u);
    EXPECT_EQ(take, input);
}
}  // namespace
