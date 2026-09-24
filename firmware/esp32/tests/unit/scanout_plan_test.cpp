#include "ui/scanout_plan.h"

#include <gtest/gtest.h>

#include <array>

using wavex_ui::ScanoutPlan;
using wavex_ui::ScanoutRect;

TEST(ScanoutPlanTest, RotatesCornersAndBoundsWithoutLosingPixels) {
    for (int x = 0; x < 1280; ++x) {
        for (int y: {0, 799}) {
            const auto r = ScanoutRect{x, y, x, y}.rotate90(1280);
            EXPECT_EQ(r.x1, y);
            EXPECT_EQ(r.y1, 1279 - x);
            EXPECT_EQ(r.pixels(), 1U);
        }
    }
    auto r = ScanoutRect{0, 0, 1279, 799}.rotate90(1280);
    EXPECT_EQ(r.x2, 799);
    EXPECT_EQ(r.y2, 1279);
    EXPECT_EQ(r.pixels(), 1024000U);
    EXPECT_TRUE(ScanoutRect{}.rotate90(1280).empty());
}

TEST(ScanoutPlanTest, CannotRetireOnOneCompletionOrAcrossCounterWrapTooEarly) {
    EXPECT_FALSE(ScanoutPlan::retired(10, 10));
    EXPECT_FALSE(ScanoutPlan::retired(10, 11));
    EXPECT_TRUE(ScanoutPlan::retired(10, 12));
    EXPECT_FALSE(ScanoutPlan::retired(UINT32_MAX, 0));
    EXPECT_TRUE(ScanoutPlan::retired(UINT32_MAX, 1));
}

TEST(ScanoutPlanTest, RepairsSparseAndOverlappingFramesWithoutWritingFront) {
    // Small pixel model of the complete landscape and the two native buffers.
    constexpr int w = 8, h = 6;
    std::array<int, w * h> logical{};
    std::array<std::array<int, w * h>, 2> native{};
    ScanoutPlan plan;
    int generation = 0;
    const ScanoutRect changes[] = {
        {0, 0, 7, 5}, {1, 1, 2, 2}, {5, 4, 7, 5}, {0, 0, 7, 5}, {2, 2, 5, 4}, {4, 3, 6, 5}};
    for (const auto& change: changes) {
        ++generation;
        for (int y = change.y1; y <= change.y2; ++y)
            for (int x = change.x1; x <= change.x2; ++x)
                logical[y * w + x] = generation;
        plan.dirty.include(change);
        const auto front_before = native[plan.front];
        if (plan.needsRepair()) {
            const auto r = plan.previous_dirty.rotate90(w);
            for (int y = r.y1; y <= r.y2; ++y)
                for (int x = r.x1; x <= r.x2; ++x)
                    native[plan.back()][y * h + x] = native[plan.front][y * h + x];
        }
        const auto rotation = plan.rotationArea();
        for (int y = rotation.y1; y <= rotation.y2; ++y)
            for (int x = rotation.x1; x <= rotation.x2; ++x)
                native[plan.back()][(w - 1 - x) * h + y] = logical[y * w + x];
        EXPECT_EQ(native[plan.front], front_before);
        plan.presented();
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                EXPECT_EQ(native[plan.front][(w - 1 - x) * h + y], logical[y * w + x]);
    }
}

TEST(ScanoutPlanTest, RegeneratesOverlappingDamageInsteadOfCopyingItTwice) {
    ScanoutPlan plan;
    plan.dirty = {0, 0, 1279, 799};
    plan.presented();
    plan.dirty = {10, 10, 20, 20};
    EXPECT_FALSE(plan.needsRepair());
    EXPECT_EQ(plan.rotationArea().pixels(), 1280U * 800U);
    plan.presented();
    plan.dirty = {1200, 700, 1210, 710};
    EXPECT_TRUE(plan.needsRepair());
    EXPECT_EQ(plan.rotationArea().pixels(), 121U);
}

TEST(ScanoutPlanTest, CoalescesDisjointDamageAndSkipsOverwrittenRepair) {
    ScanoutPlan plan;
    plan.dirty.include({20, 30, 40, 50});
    plan.presented();
    EXPECT_EQ(plan.front, 1U);
    plan.dirty.include({0, 0, 10, 10});
    EXPECT_TRUE(plan.needsRepair());
    plan.dirty.include({100, 100, 200, 200});
    EXPECT_FALSE(plan.needsRepair());
    EXPECT_EQ(plan.dirty.pixels(), 201U * 201U);
}
