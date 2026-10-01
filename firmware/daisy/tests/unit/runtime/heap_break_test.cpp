#include "runtime/heap_break.hpp"

#include <gtest/gtest.h>

#include <limits>

using WaveX::Runtime::HeapBreak;

TEST(HeapBreak, ExactLimitFailsWithoutAdvancingAndCanReclaim) {
    HeapBreak heap;
    heap.Init(0x24000000, 0x24008000);
    uintptr_t previous = 0;
    ASSERT_TRUE(heap.Adjust(32768, previous));
    EXPECT_EQ(previous, 0x24000000u);
    EXPECT_FALSE(heap.Adjust(1, previous));
    EXPECT_EQ(heap.Stats().used, 32768u);
    EXPECT_EQ(heap.Stats().failures, 1u);
    ASSERT_TRUE(heap.Adjust(0, previous));
    EXPECT_EQ(previous, 0x24008000u);
    ASSERT_TRUE(heap.Adjust(-32768, previous));
    EXPECT_EQ(previous, 0x24008000u);
    EXPECT_EQ(heap.Stats().used, 0u);
    EXPECT_EQ(heap.Stats().peak, 32768u);
    EXPECT_FALSE(heap.Adjust(-1, previous));
    EXPECT_EQ(heap.Stats().used, 0u);
    EXPECT_EQ(heap.Stats().failures, 2u);
    EXPECT_TRUE(heap.Adjust(64, previous));
    EXPECT_EQ(previous, 0x24000000u);
}

TEST(HeapBreak, ExtremeRequestsAndAddressWrapAreRejected) {
    HeapBreak heap;
    heap.Init(UINTPTR_MAX - 15, UINTPTR_MAX);
    uintptr_t previous = 123;
    EXPECT_FALSE(heap.Adjust(std::numeric_limits<intptr_t>::max(), previous));
    EXPECT_FALSE(heap.Adjust(std::numeric_limits<intptr_t>::min(), previous));
    EXPECT_EQ(previous, 123u);
    EXPECT_EQ(heap.Stats().used, 0u);
    EXPECT_TRUE(heap.Adjust(15, previous));
    EXPECT_FALSE(heap.Adjust(1, previous));
    EXPECT_EQ(heap.Stats().used, 15u);
    EXPECT_EQ(heap.Stats().peak, 15u);
}

TEST(HeapBreak, InvalidRegionHasNoCapacity) {
    HeapBreak heap;
    heap.Init(200, 100);
    uintptr_t previous;
    EXPECT_FALSE(heap.Adjust(1, previous));
    EXPECT_FALSE(heap.Adjust(-1, previous));
    ASSERT_TRUE(heap.Adjust(0, previous));
    EXPECT_EQ(previous, 200u);
    EXPECT_EQ(heap.Stats().capacity, 0u);
}
