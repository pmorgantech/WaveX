#include "audio/live_note_queue.hpp"

#include <gtest/gtest.h>

using namespace WaveX::AudioEngine;

TEST(LiveNoteQueue, ExplicitInitClearsDirtyProducerStorageForEverySourceAndNote) {
    LiveNoteProducerState producer;
    for (auto& source: producer.keys)
        for (auto& key: source)
            key = {UINT32_MAX, 17};
    LiveNoteQueue<1> queue;
    queue.Init(producer);
    EXPECT_FALSE(queue.HasHeldInput());
    for (uint8_t source = 0; source < 32; ++source)
        for (uint8_t note = 0; note < 128; ++note) {
            ASSERT_TRUE(queue.Press(source, note, 100, 1));
            LiveNoteEvent event;
            ASSERT_TRUE(queue.Pop(event));
            EXPECT_EQ(event.id.serial, 1u);
            ASSERT_TRUE(queue.Release(source, note));
            ASSERT_TRUE(queue.Pop(event));
            EXPECT_FALSE(queue.OverflowReleased(event.id));
        }
    EXPECT_FALSE(queue.HasHeldInput());
    EXPECT_LT(sizeof(queue), 18000u);  // cold ledger is not embedded in hot state
}

TEST(LiveNoteQueue, SerialWrapRefusalAndOverflowRemainScopedToTheirProducer) {
    LiveNoteProducerState producer, other_producer;
    LiveNoteQueue<1> queue, other;
    queue.Init(producer);
    other.Init(other_producer);
    producer.keys[31][127] = {UINT32_MAX - 1, UINT32_MAX - 1};
    ASSERT_TRUE(queue.Press(31, 127, 127, 1));
    EXPECT_FALSE(queue.Press(31, 127, 127, 1));
    EXPECT_EQ(queue.Refused(), 1u);
    EXPECT_FALSE(queue.Release(31, 127));  // queue full: exact overflow watermark
    EXPECT_TRUE(queue.OverflowReleased({UINT32_MAX, 31, 127}));
    EXPECT_FALSE(other.OverflowReleased({1, 31, 127}));
    EXPECT_TRUE(other.Press(31, 127, 100, 1));
    EXPECT_FALSE(queue.HasHeldInput());
    queue.Init(producer);  // stopped-engine initialization resets both domains
    EXPECT_FALSE(queue.OverflowReleased({UINT32_MAX, 31, 127}));
    EXPECT_TRUE(queue.Press(31, 127, 100, 1));
    LiveNoteEvent event;
    ASSERT_TRUE(queue.Pop(event));
    EXPECT_EQ(event.id.serial, 1u);
}

// A bench run that died holding a key leaves an unmatched press. FIFO identity then makes
// every later off release the dead press, so the harness drains the ledger first.
TEST(LiveNoteQueue, ReleaseAllHeldBalancesEveryUnreleasedPressOldestFirst) {
    LiveNoteProducerState producer;
    LiveNoteQueue<64> queue;
    queue.Init(producer);
    ASSERT_TRUE(queue.Press(17, 60, 100, 2));
    ASSERT_TRUE(queue.Press(17, 60, 100, 2));  // two presses of one pitch
    ASSERT_TRUE(queue.Press(3, 64, 90, 1));
    ASSERT_TRUE(queue.Release(3, 64));
    EXPECT_TRUE(queue.HasHeldInput());
    EXPECT_EQ(queue.ReleaseAllHeld(), 2u);
    EXPECT_FALSE(queue.HasHeldInput());
    EXPECT_EQ(queue.ReleaseAllHeld(), 0u);  // nothing left; no extra off is invented
    // The queue now holds three presses and three offs, in FIFO order for (17, 60).
    LiveNoteEvent event;
    uint32_t offs = 0, last_serial = 0;
    while (queue.Pop(event)) {
        if (!event.velocity && event.id.source == 17) {
            ++offs;
            EXPECT_GT(event.id.serial, last_serial);
            last_serial = event.id.serial;
        }
    }
    EXPECT_EQ(offs, 2u);
    // A new press is matched by its own off again.
    ASSERT_TRUE(queue.Press(17, 60, 100, 2));
    ASSERT_TRUE(queue.Pop(event));
    EXPECT_EQ(event.id.serial, 3u);
    ASSERT_TRUE(queue.Release(17, 60));
    ASSERT_TRUE(queue.Pop(event));
    EXPECT_EQ(event.id.serial, 3u);
}
