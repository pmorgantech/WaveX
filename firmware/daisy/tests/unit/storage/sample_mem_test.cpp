// Host tests for the SDRAM sample-memory manager (src/memory.h - HAL-free,
// header-only: slab pool for small allocations, extent pool for large).
// Added with the review-H1 bitmap resize (SlabPage::bm shrank 32x); these
// tests pin the slot bookkeeping the bitmap drives - full-page allocation
// for the smallest class, address distinctness, release/reuse - so a sizing
// regression corrupts a test, not sample RAM.

#include <gtest/gtest.h>

#include "memory.h"

#include <cstdint>
#include <set>

namespace {

constexpr uint32_t kArenaBytes = 2 * 1024 * 1024;  // 2 MiB test arena
constexpr uint32_t kSmallBytes = 256 * 1024;       // 256 KiB small pool
alignas(64) static uint8_t g_arena[kArenaBytes];

class SampleMemTest : public ::testing::Test {
   protected:
    void SetUp() override { ASSERT_TRUE(mgr_.init(g_arena, kArenaBytes, kSmallBytes)); }

    SampleMemMgr mgr_;
};

TEST_F(SampleMemTest, SmallAllocReturnsUsablePointer) {
    wxsamp_t h{};
    ASSERT_TRUE(mgr_.alloc(200, &h));
    EXPECT_NE(h.cls, 0xFF);  // routed to the slab pool

    void* p = nullptr;
    ASSERT_TRUE(mgr_.ptr(h, &p));
    ASSERT_NE(p, nullptr);
    EXPECT_GE(p, static_cast<void*>(g_arena));
    EXPECT_LT(p, static_cast<void*>(g_arena + kSmallBytes));

    // The slot must be writable across its full logical length.
    memset(p, 0xA5, 200);
    mgr_.release(&h);
}

TEST_F(SampleMemTest, LargeAllocRoutesToExtentPool) {
    wxsamp_t h{};
    ASSERT_TRUE(mgr_.alloc(200 * 1024, &h));
    EXPECT_EQ(h.cls, 0xFF);

    void* p = nullptr;
    ASSERT_TRUE(mgr_.ptr(h, &p));
    ASSERT_NE(p, nullptr);
    EXPECT_GE(p, static_cast<void*>(g_arena + kSmallBytes));
    memset(p, 0x5A, 200 * 1024);
    mgr_.release(&h);
}

// Fills complete pages of the smallest class (32 B -> 128 slots/page, the
// bitmap's worst case) and checks every slot is distinct and in-bounds.
// With a too-small bitmap this aliases slots or walks out of the page.
TEST_F(SampleMemTest, SmallestClassFillsPagesWithDistinctSlots) {
    constexpr int kAllocs = 300;  // > 2 full 128-slot pages
    wxsamp_t handles[kAllocs];
    std::set<void*> addresses;

    for (int i = 0; i < kAllocs; ++i) {
        handles[i] = wxsamp_t{};
        ASSERT_TRUE(mgr_.alloc(16, &handles[i])) << "alloc " << i;
        ASSERT_NE(handles[i].cls, 0xFF);
        void* p = nullptr;
        ASSERT_TRUE(mgr_.ptr(handles[i], &p));
        ASSERT_NE(p, nullptr);
        EXPECT_LT(p, static_cast<void*>(g_arena + kSmallBytes));
        EXPECT_TRUE(addresses.insert(p).second) << "slot " << i << " aliases another slot";
    }

    for (int i = 0; i < kAllocs; ++i) {
        mgr_.release(&handles[i]);
    }

    // After releasing everything, the same capacity must be allocatable
    // again (bitmap correctly returned every slot).
    for (int i = 0; i < kAllocs; ++i) {
        wxsamp_t h{};
        ASSERT_TRUE(mgr_.alloc(16, &h)) << "re-alloc " << i;
    }
}

TEST_F(SampleMemTest, ReleaseZeroesHandleAndSecondReleaseIsSafe) {
    wxsamp_t h{};
    ASSERT_TRUE(mgr_.alloc(64, &h));
    mgr_.release(&h);
    EXPECT_EQ(h.len, 0u);
    mgr_.release(&h);  // no-op on a zeroed handle; must not corrupt state

    wxsamp_t h2{};
    ASSERT_TRUE(mgr_.alloc(64, &h2));
    mgr_.release(&h2);
}

TEST_F(SampleMemTest, LargePoolCoalescesOnRelease) {
    // Carve the large pool into pieces, free them all, then ask for nearly
    // the whole pool - only possible if freed runs coalesced.
    wxsamp_t a{}, b{}, c{};
    ASSERT_TRUE(mgr_.alloc(400 * 1024, &a));
    ASSERT_TRUE(mgr_.alloc(400 * 1024, &b));
    ASSERT_TRUE(mgr_.alloc(400 * 1024, &c));
    mgr_.release(&b);
    mgr_.release(&a);
    mgr_.release(&c);

    wxsamp_t big{};
    ASSERT_TRUE(mgr_.alloc(1500 * 1024, &big));
    mgr_.release(&big);
}

TEST_F(SampleMemTest, StatsReflectSmallPoolActivity) {
    wxsamp_stats_t before{};
    mgr_.stats(&before);
    EXPECT_EQ(before.small_total_bytes, kSmallBytes);
    EXPECT_EQ(before.small_free_bytes, kSmallBytes);

    wxsamp_t h{};
    ASSERT_TRUE(mgr_.alloc(500, &h));

    wxsamp_stats_t during{};
    mgr_.stats(&during);
    EXPECT_GT(during.in_use_bytes, before.in_use_bytes);
    EXPECT_GE(during.objects_alive, 1u);
    EXPECT_EQ(during.small_total_bytes, kSmallBytes);
    EXPECT_LT(during.small_free_bytes, kSmallBytes);

    mgr_.release(&h);
}

}  // namespace

TEST_F(SampleMemTest, StatsCoverLargePoolToo) {
    // Review M8: in_use_bytes/objects_alive/failed_allocs used to reflect
    // only the small slab pool, leaving the UI blind to sample allocations.
    wxsamp_stats_t before{};
    mgr_.stats(&before);

    wxsamp_t big{};
    ASSERT_TRUE(mgr_.alloc(200 * 1024, &big));
    ASSERT_EQ(big.cls, 0xFF);

    wxsamp_stats_t during{};
    mgr_.stats(&during);
    EXPECT_GE(during.in_use_bytes, before.in_use_bytes + 200 * 1024);
    EXPECT_EQ(during.objects_alive, before.objects_alive + 1);

    // Impossible request: must fail AND be counted.
    wxsamp_t huge{};
    EXPECT_FALSE(mgr_.alloc(kArenaBytes * 2, &huge));
    wxsamp_stats_t after_fail{};
    mgr_.stats(&after_fail);
    EXPECT_EQ(after_fail.failed_allocs, during.failed_allocs + 1);

    mgr_.release(&big);
    wxsamp_stats_t after{};
    mgr_.stats(&after);
    EXPECT_EQ(after.in_use_bytes, before.in_use_bytes);
    EXPECT_EQ(after.objects_alive, before.objects_alive);
}

TEST_F(SampleMemTest, ZeroByteAllocRejected) {
    wxsamp_t h{};
    EXPECT_FALSE(mgr_.alloc(0, &h));
}

// A RIFF data size can approach UINT32_MAX on FAT32. The large-pool page
// rounding used to wrap `(nbytes + page - 1)` to zero for this range and hand
// back the arena base without reserving any pages, after which the loader
// memcpy wrote through the rest of SDRAM.
TEST_F(SampleMemTest, NearUint32MaxAllocationCannotWrapToZeroPages) {
    wxsamp_t h{};
    EXPECT_FALSE(mgr_.alloc(0xFFFF0001u, &h));
    EXPECT_EQ(h.len, 0u);
}

// release() zeroes the WHOLE handle, not just len - len==0 is the documented
// "released" sentinel, and ptr() itself must honour it: a released handle
// must fail cleanly rather than "succeed" with a pointer to small-pool
// class 0 / page 0 / slot 0 (the pre-fix behavior).
TEST_F(SampleMemTest, ReleaseZeroesEveryHandleFieldAndPtrRejectsIt) {
    wxsamp_t h{};
    ASSERT_TRUE(mgr_.alloc(128, &h));
    mgr_.release(&h);

    EXPECT_EQ(h.len, 0u);
    EXPECT_EQ(h.cls, 0);
    EXPECT_EQ(h.page, 0);
    EXPECT_EQ(h.slot, 0);

    void* p = nullptr;
    EXPECT_FALSE(mgr_.ptr(h, &p)) << "ptr() must reject a released (zeroed) handle";
    EXPECT_EQ(p, nullptr);
}

// The sample browser allocates a fresh sample_id per audition, so OnSampleLoad
// never replaces an earlier load and instead retires the oldest registry entry
// to make room (audio_engine.cpp evict_oldest_loaded_sample). That recovery is
// only sound if releasing the oldest extent reliably reopens space for the next
// one - otherwise audition dies after a few dozen loads, which is exactly the
// regression this models: a long audition run in a arena that holds ~3 samples.
TEST_F(SampleMemTest, RepeatedLoadEvictOldestNeverExhaustsArena) {
    constexpr uint32_t kSampleBytes = 512 * 1024;  // ~3 fit in the large pool
    constexpr int kAuditions = 200;

    wxsamp_t live[4] = {};
    size_t count = 0;

    for (int i = 0; i < kAuditions; ++i) {
        wxsamp_t h{};
        while (!mgr_.alloc(kSampleBytes, &h)) {
            ASSERT_GT(count, 0u) << "arena could not fit one sample at audition " << i;
            mgr_.release(&live[0]);
            for (size_t j = 1; j < count; ++j) {
                live[j - 1] = live[j];
            }
            --count;
        }

        // Every audition must land on real, writable memory - a stale handle
        // surviving eviction would show up here rather than as silent garbage.
        void* p = nullptr;
        ASSERT_TRUE(mgr_.ptr(h, &p)) << "audition " << i;
        ASSERT_NE(p, nullptr) << "audition " << i;
        memset(p, i & 0xFF, kSampleBytes);

        ASSERT_LT(count, sizeof(live) / sizeof(live[0]));
        live[count++] = h;
    }

    // Eviction must actually return the memory, not merely drop the handle.
    wxsamp_stats_t st{};
    mgr_.stats(&st);
    EXPECT_EQ(st.objects_alive, count);
}

TEST(SampleMemInitTest, RejectsUnavailableOrInvalidArena) {
    SampleMemMgr mgr;
    wxsamp_t h{};

    EXPECT_FALSE(mgr.initialized());
    EXPECT_FALSE(mgr.alloc(64, &h));
    EXPECT_FALSE(mgr.init(nullptr, kArenaBytes, kSmallBytes));
    EXPECT_FALSE(mgr.init(g_arena, kSmallBytes, kSmallBytes));
    EXPECT_FALSE(mgr.alloc(64, &h));

    wxsamp_stats_t stats{};
    mgr.stats(&stats);
    EXPECT_EQ(stats.small_total_bytes, 0u);
    EXPECT_EQ(stats.large_total_bytes, 0u);
}

TEST_F(SampleMemTest, RequestedAndReservedBytesAndLiveBinsSurviveFailureAndReclamation) {
    constexpr uint32_t sizes[] = {32, 1024, 1025, 4096, 4097, 16384, 16385, 65536, 65537};
    wxsamp_t handles[9]{};
    uint32_t requested = 0, reserved = 0;
    for (unsigned i = 0; i < 9; ++i) {
        ASSERT_TRUE(mgr_.alloc(sizes[i], &handles[i]));
        requested += sizes[i];
        reserved += sizes[i] <= 1024
                        ? sizes[i]
                        : ((sizes[i] - 1) / WXM_LARGE_PAGE_BYTES + 1) * WXM_LARGE_PAGE_BYTES;
    }
    wxsamp_t refused{};
    EXPECT_FALSE(mgr_.alloc(UINT32_MAX, &refused));
    wxsamp_stats_t stats{};
    mgr_.stats(&stats);
    EXPECT_EQ(stats.requested_bytes, requested);
    EXPECT_EQ(stats.in_use_bytes, reserved);
    EXPECT_EQ(stats.objects_alive, 9u);
    for (unsigned i = 0; i < kSampleAllocationBins; ++i)
        EXPECT_EQ(stats.size_bins[i], i == 4 ? 1u : 2u);
    // Reject an already-free copied handle without double-subtracting stats.
    const auto stale = handles[0];
    for (auto& handle: handles)
        mgr_.release(&handle);
    auto duplicate = stale;
    mgr_.release(&duplicate);
    EXPECT_EQ(duplicate.len, stale.len);  // failed release retains evidence
    mgr_.stats(&stats);
    EXPECT_EQ(stats.requested_bytes, 0u);
    EXPECT_EQ(stats.in_use_bytes, 0u);
    EXPECT_EQ(stats.objects_alive, 0u);
    for (auto count: stats.size_bins)
        EXPECT_EQ(count, 0u);
}

TEST(SampleMemFragmentationTest, WorstCaseMetadataPressureStillReclaimsEveryPage) {
    constexpr uint32_t pages = 2 * WXM_LARGE_MAX_RUNS;
    constexpr uint32_t bytes = pages * WXM_LARGE_PAGE_BYTES;
    static uint8_t arena[bytes];
    wxsamp_t handles[pages]{};
    SampleMemMgr mgr;
    ASSERT_TRUE(mgr.init(arena, bytes, 0));
    for (uint32_t i = 0; i < pages; ++i) {
        ASSERT_TRUE(mgr.alloc(WXM_LARGE_PAGE_BYTES, &handles[i]));
        void* ptr = nullptr;
        ASSERT_TRUE(mgr.ptr(handles[i], &ptr));
        ASSERT_EQ(ptr, arena + i * WXM_LARGE_PAGE_BYTES);
        *static_cast<uint8_t*>(ptr) = static_cast<uint8_t>(i);
    }
    // Every other page becomes a separate free run, filling all metadata.
    for (uint32_t i = 0; i < pages; i += 2)
        mgr.release(&handles[i]);
    wxsamp_t fragmented{};
    EXPECT_FALSE(mgr.alloc(2 * WXM_LARGE_PAGE_BYTES, &fragmented));
    wxsamp_stats_t stats{};
    mgr.stats(&stats);
    EXPECT_EQ(stats.large_free_bytes, bytes / 2);
    EXPECT_EQ(stats.largest_free_bytes, WXM_LARGE_PAGE_BYTES);
    for (uint32_t i = 1; i < pages; i += 2) {
        void* ptr = nullptr;
        ASSERT_TRUE(mgr.ptr(handles[i], &ptr));
        ASSERT_EQ(ptr, arena + i * WXM_LARGE_PAGE_BYTES);
        EXPECT_EQ(*static_cast<uint8_t*>(ptr), static_cast<uint8_t>(i));
    }
    // The final page merges left at full capacity; interior pages merge both.
    mgr.release(&handles[pages - 1]);
    EXPECT_EQ(handles[pages - 1].len, 0u);
    for (uint32_t i = 1; i + 1 < pages; i += 2) {
        mgr.release(&handles[i]);
        ASSERT_EQ(handles[i].len, 0u) << i;
    }
    mgr.stats(&stats);
    EXPECT_EQ(stats.large_free_bytes, bytes);
    EXPECT_EQ(stats.largest_free_bytes, bytes);
    EXPECT_EQ(stats.objects_alive, 0u);
    EXPECT_EQ(stats.requested_bytes, 0u);
    EXPECT_EQ(stats.in_use_bytes, 0u);
    ASSERT_TRUE(mgr.alloc(bytes, &fragmented));
    mgr.release(&fragmented);
}

TEST(SampleMemInitTest, RejectsArenaBeyondFreeRunOrHandleCapacity) {
    SampleMemMgr mgr;
    EXPECT_FALSE(mgr.init(g_arena, (2 * WXM_LARGE_MAX_RUNS + 1u) * WXM_LARGE_PAGE_BYTES, 0));
    EXPECT_FALSE(mgr.initialized());
    wxsamp_t handle{};
    EXPECT_FALSE(mgr.alloc(2048, &handle));
    EXPECT_TRUE(mgr.init(g_arena, kArenaBytes, kSmallBytes));
    EXPECT_TRUE(mgr.alloc(2048, &handle));
    mgr.release(&handle);
}

TEST(SampleMemCapacityTest, ShortResidentSetUsesBoundedSlackAndReturnsAllExtents) {
    static uint8_t arena[8 * 1024 * 1024];
    SampleMemMgr mgr;
    ASSERT_TRUE(mgr.init(arena, sizeof(arena), 0));
    wxsamp_t handles[128]{};
    for (auto& handle: handles)
        ASSERT_TRUE(mgr.alloc(20 * 1024, &handle));
    wxsamp_stats_t stats{};
    mgr.stats(&stats);
    EXPECT_EQ(stats.requested_bytes, 128u * 20 * 1024);
    EXPECT_EQ(stats.in_use_bytes, 128u * 32 * 1024);
    EXPECT_EQ(stats.size_bins[3], 128u);
    for (unsigned parity = 0; parity < 2; ++parity)
        for (unsigned i = parity; i < 128; i += 2)
            mgr.release(&handles[i]);
    mgr.stats(&stats);
    EXPECT_EQ(stats.requested_bytes, 0u);
    EXPECT_EQ(stats.in_use_bytes, 0u);
    EXPECT_EQ(stats.large_free_bytes, sizeof(arena));
    EXPECT_EQ(stats.largest_free_bytes, sizeof(arena));
}

// An emptied slab page goes back to the shared small arena (roadmap Low:
// pages used to stay formatted for their first class forever, so a card
// of 1 KB one-shots pinned the arena against every other class).
TEST_F(SampleMemTest, EmptiedSlabPageServesAnotherClass) {
    static wxsamp_t big[256];
    for (auto& h: big) {
        ASSERT_TRUE(mgr_.alloc(1024, &h));
        ASSERT_NE(h.cls, 0xFF);
    }
    wxsamp_t tiny{};
    ASSERT_TRUE(mgr_.alloc(32, &tiny));
    EXPECT_EQ(tiny.cls, 0xFF) << "the slab arena is full, so 32 B falls back to an extent";
    mgr_.release(&tiny);

    const wxsamp_t stale = big[0];
    for (int i = 0; i < 4; ++i)  // one 1 KB page holds four slots
        mgr_.release(&big[i]);
    void* p = nullptr;
    EXPECT_FALSE(mgr_.ptr(stale, &p)) << "a handle into a returned page is refused";

    ASSERT_TRUE(mgr_.alloc(32, &tiny));
    EXPECT_NE(tiny.cls, 0xFF) << "the returned page was reformatted for the 32 B class";
    ASSERT_TRUE(mgr_.ptr(tiny, &p));
    EXPECT_GE(p, static_cast<void*>(g_arena));
    EXPECT_LT(p, static_cast<void*>(g_arena + kSmallBytes));

    wxsamp_stats_t s{};
    mgr_.stats(&s);
    EXPECT_EQ(s.small[5].pages, 63u) << "stats count formatted pages, not holes";
    EXPECT_EQ(s.small[0].pages, 1u);

    // The 1 KB class refills its hole from the arena once space is back.
    mgr_.release(&tiny);
    ASSERT_TRUE(mgr_.alloc(1024, &big[0]));
    EXPECT_NE(big[0].cls, 0xFF);
    EXPECT_EQ(big[0].page, stale.page) << "the class reuses its own hole entry";
    for (auto& h: big)
        mgr_.release(&h);
}

// valid_handle binary-searches the sorted free list; pin it against every
// neighbour layout: live extents between free runs pass, copies of released
// extents (inside, at either end of, or spanning a run) are refused.
TEST_F(SampleMemTest, ExtentValidityAgainstFragmentedFreeList) {
    static wxsamp_t h[40];
    for (auto& x: h)
        ASSERT_TRUE(mgr_.alloc(WXM_LARGE_PAGE_BYTES, &x));
    static wxsamp_t copies[40];
    for (int i = 0; i < 40; ++i)
        copies[i] = h[i];
    for (int i = 0; i < 40; i += 2)
        mgr_.release(&h[i]);  // free every other page: 20 separate runs
    void* p = nullptr;
    for (int i = 0; i < 40; ++i)
        EXPECT_EQ(mgr_.ptr(copies[i], &p), i % 2 == 1) << i;
    wxsamp_t spanning = copies[1];
    spanning.slot = 2;  // claims the free page after it
    spanning.len = 2 * WXM_LARGE_PAGE_BYTES;
    EXPECT_FALSE(mgr_.ptr(spanning, &p));
    for (int i = 1; i < 40; i += 2)
        mgr_.release(&h[i]);
}
