#include "storage/file_sector_map.hpp"

#include <gtest/gtest.h>
using WaveX::Storage::FileSectorMap;
TEST(FileSectorMap, CoalescesAndResolvesFragmentBoundaries) {
    FileSectorMap map;
    uint32_t sector = 0;
    EXPECT_FALSE(map.Locate(0, sector));
    ASSERT_TRUE(map.Append(10, 3));
    ASSERT_TRUE(map.Append(13, 2));
    ASSERT_TRUE(map.Append(30, 4));
    EXPECT_EQ(map.Sectors(), 9);
    ASSERT_TRUE(map.Locate(4, sector));
    EXPECT_EQ(sector, 14);
    ASSERT_TRUE(map.Locate(5, sector));
    EXPECT_EQ(sector, 30);
    ASSERT_TRUE(map.Locate(8, sector));
    EXPECT_EQ(sector, 33);
    EXPECT_FALSE(map.Locate(9, sector));
    map.Clear();
    EXPECT_EQ(map.Sectors(), 0);
}
TEST(FileSectorMap, RejectsOverflowAndExcessFragmentsWithoutMutatingMap) {
    FileSectorMap map;
    EXPECT_FALSE(map.Append(5, 0));
    EXPECT_FALSE(map.Append(UINT32_MAX, 2));
    for (unsigned i = 0; i < FileSectorMap::kMaxExtents; ++i)
        ASSERT_TRUE(map.Append(i * 2, 1));
    EXPECT_FALSE(map.Append(1000, 1));
    EXPECT_EQ(map.Sectors(), FileSectorMap::kMaxExtents);
    // Full extent table still accepts contiguous extension.
    EXPECT_TRUE(map.Append((FileSectorMap::kMaxExtents - 1) * 2 + 1, 2));
}
