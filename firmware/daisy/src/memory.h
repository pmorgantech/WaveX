/* =====================================================================
 *  Sample RAM Manager (header-only): small-slab + large-extent
 *  FILE: include/wxsamp_mem.h
 * ===================================================================== */
#pragma once
#include <stdint.h>
#include <string.h>

// ===== Configuration =====
// Tune these to your Daisy SDRAM layout and usage profile.
#ifndef WXM_SMALL_PAGE_BYTES
#define WXM_SMALL_PAGE_BYTES 4096u  // slab page size for tiny samples
#endif
#ifndef WXM_LARGE_PAGE_BYTES
#define WXM_LARGE_PAGE_BYTES (16u * 1024u)  // bounded slack for short resident PCM
#endif
#ifndef WXM_SMALL_CLASS_COUNT
#define WXM_SMALL_CLASS_COUNT 6  // number of size classes below
#endif
#ifndef WXM_SMALL_CLASSES_BYTES
#define WXM_SMALL_CLASSES_BYTES {32u, 64u, 128u, 256u, 512u, 1024u}
#endif
#ifndef WXM_SMALL_MAX_PAGES_PER_CLASS
#define WXM_SMALL_MAX_PAGES_PER_CLASS 64  // up to 64 * 4KB = 256KB per class (tweak)
#endif
#ifndef WXM_LARGE_MAX_RUNS
#define WXM_LARGE_MAX_RUNS 2048  // covers worst-case fragmentation of a 64 MiB arena
#endif
#ifndef WXM_SMALL_MIN_CLASS_BYTES
#define WXM_SMALL_MIN_CLASS_BYTES 32u  // smallest WXM_SMALL_CLASSES_BYTES entry (bitmap sizing)
#endif

// ===== Public handle type =====
typedef struct {
    uint8_t cls;    // 0..(WXM_SMALL_CLASS_COUNT-1) for small; 0xFF for large
    uint16_t page;  // small: page index within class; large: first page index
    uint16_t slot;  // small: slot index in page; large: page_count
    uint32_t len;   // logical bytes; 0 = released/never allocated
    // (review M8: a uint16_t refcnt lived here "for sharing" - but handles
    // are copied by value, so every copy counted independently; broken by
    // design and never used. Removed with retain(). If shared samples are
    // ever needed (Phase 2 kits), refcount in the manager, not the handle.)
} wxsamp_t;

// Live allocation-size distribution: <=1, <=4, <=16, <=64 KiB, then larger.
// Foreground-owned, like the allocator; no callback reads or heap storage.
static constexpr unsigned kSampleAllocationBins = 5;

// ===== Stats =====
typedef struct {
    // small pool per class
    struct {
        uint16_t block;
        uint16_t pages;
        uint16_t slots_total;
        uint16_t slots_free;
    } small[WXM_SMALL_CLASS_COUNT];
    uint32_t small_total_bytes;
    uint32_t small_free_bytes;
    // large pool
    uint32_t large_total_bytes;
    uint32_t large_free_bytes;
    uint32_t largest_free_bytes;
    // global
    uint32_t in_use_bytes;  // reserved slab/extent bytes
    uint32_t requested_bytes;
    uint32_t size_bins[kSampleAllocationBins];
    uint32_t objects_alive;
    uint32_t failed_allocs;
} wxsamp_stats_t;

// ===== Small slab pool =====
namespace wxsamp_internal {
struct SlabPage {
    uint32_t base_off;  // offset in small region
    uint16_t used;      // number of allocated slots
    uint16_t slots;     // total slots in this page
    // Bitmap: 1 = free, 0 = used (so ffz-style search works). Worst case is
    // the smallest class: WXM_SMALL_PAGE_BYTES / WXM_SMALL_MIN_CLASS_BYTES
    // slots, one BIT each. This was previously sized
    // bm[WXM_SMALL_PAGE_BYTES / 32u] - one WORD per possible slot, a 32x
    // oversize that cost ~190 KB of internal-RAM BSS across
    // 6 classes x 64 pages of bookkeeping (review H1: 512 B/page of bitmap
    // where 16 B suffices).
    uint32_t bm[(WXM_SMALL_PAGE_BYTES / WXM_SMALL_MIN_CLASS_BYTES + 31u) / 32u];
};
}  // namespace wxsamp_internal

class SmallSlabPool {
   public:
    void init(uint8_t* base, uint32_t bytes) {
        base_ = base;
        size_ = bytes;
        used_bytes_ = 0;
        memset(class_pages_, 0, sizeof(class_pages_));
        memset(class_page_count_, 0, sizeof(class_page_count_));
        memset(&stats_, 0, sizeof(stats_));
        // Stage no pages yet; pages are formatted lazily on first alloc
        // Pre-warm common classes if desired via add_pages_for_class()
    }

    // Optional pre-allocation for a class: adds N fresh pages to that class
    bool add_pages_for_class(uint8_t cls, uint16_t count) {
        if (cls >= WXM_SMALL_CLASS_COUNT)
            return false;
        if (!ensure_space(count * WXM_SMALL_PAGE_BYTES))
            return false;
        for (uint16_t i = 0; i < count; ++i)
            format_new_page(cls);
        return true;
    }

    bool alloc(uint32_t nbytes, wxsamp_t* out) {
        uint8_t cls;
        uint16_t bsize;
        if (!pick_class(nbytes, &cls, &bsize))
            return false;
        // Find a page in this class with a free slot, else create new page
        uint16_t pcnt = class_page_count_[cls];
        for (uint16_t p = 0; p < pcnt; ++p) {
            auto& pg = class_pages_[cls][p];
            if (pg.used < pg.slots) {
                int slot = pop_free_slot(pg);
                if (slot >= 0) {
                    pg.used++;
                    fill_handle_small(*out, cls, p, (uint16_t)slot, nbytes);
                    stats_.objects_alive++;
                    stats_.in_use_bytes += bsize;
                    return true;
                }
            }
        }
        // Need a new page
        const int page = format_new_page(cls);
        if (page < 0)
            return false;
        auto& pg = class_pages_[cls][page];
        int slot = pop_free_slot(pg);
        if (slot < 0)
            return false;  // should not happen
        pg.used++;
        fill_handle_small(*out, cls, (uint16_t)page, (uint16_t)slot, nbytes);
        stats_.objects_alive++;
        stats_.in_use_bytes += bsize;
        return true;
    }

    bool ptr(const wxsamp_t& h, void** out_ptr) const {
        if (!out_ptr || h.cls >= WXM_SMALL_CLASS_COUNT || h.page >= class_page_count_[h.cls])
            return false;
        const auto& pg = class_pages_[h.cls][h.page];
        uint32_t bsize = class_block_[h.cls];
        if (h.slot >= pg.slots || h.len == 0 || h.len > bsize ||
            (pg.bm[h.slot / 32u] & (1u << (h.slot % 32u))) != 0)
            return false;
        *out_ptr = base_ + pg.base_off + (uint32_t)h.slot * bsize;
        return true;
    }

    bool release(wxsamp_t* h) {
        if (!h || h->cls >= WXM_SMALL_CLASS_COUNT || h->page >= class_page_count_[h->cls] ||
            h->len == 0 || h->len > class_block_[h->cls])
            return false;
        auto& pg = class_pages_[h->cls][h->page];
        uint32_t bsize = class_block_[h->cls];
        if (!mark_slot_free(pg, h->slot))
            return false;
        if (pg.used)
            pg.used--;  // guard
        stats_.in_use_bytes = (stats_.in_use_bytes >= bsize) ? (stats_.in_use_bytes - bsize) : 0;
        stats_.objects_alive = (stats_.objects_alive ? stats_.objects_alive - 1 : 0);
        // An empty page goes back to the shared arena: it becomes a hole
        // (slots == 0, so ptr()/release() refuse handles into it) that keeps
        // its backing until this or another class formats a page. Handles
        // index pages by position, so the entry stays where it is.
        if (pg.used == 0)
            pg.slots = 0;
        return true;
    }

    void get_stats(wxsamp_stats_t& s) const {
        (void)s;  // caller will merge
    }

    // Expose per-class stats snapshot
    void fill_small_stats(wxsamp_stats_t& s) const {
        for (uint8_t c = 0; c < WXM_SMALL_CLASS_COUNT; ++c) {
            uint16_t b = class_block_[c];
            uint32_t slots_total = 0, slots_free = 0;
            uint16_t pages = class_page_count_[c];
            uint16_t formatted = 0;
            for (uint16_t p = 0; p < pages; ++p) {
                const auto& pg = class_pages_[c][p];
                if (pg.slots != 0)
                    ++formatted;
                slots_total += pg.slots;
                slots_free += (pg.slots - pg.used);
            }
            s.small[c] = {b, formatted, (uint16_t)slots_total, (uint16_t)slots_free};
        }
        // Report the complete reserved slab arena, including pages that have
        // not been formatted yet. Reporting formatted pages only hid most of
        // the production reservation from the memory diagnostics UI.
        s.small_total_bytes = size_;
        s.small_free_bytes = (stats_.in_use_bytes <= size_) ? (size_ - stats_.in_use_bytes) : 0;
        s.in_use_bytes = stats_.in_use_bytes;
        s.objects_alive = stats_.objects_alive;
        s.failed_allocs = stats_.failed_allocs;
    }

   private:
    static constexpr uint16_t class_block_[WXM_SMALL_CLASS_COUNT] = WXM_SMALL_CLASSES_BYTES;
    static_assert(class_block_[0] >= WXM_SMALL_MIN_CLASS_BYTES,
                  "smallest slab class is below the SlabPage bitmap sizing assumption "
                  "(WXM_SMALL_MIN_CLASS_BYTES)");

    uint8_t* base_ = nullptr;  // start of small region
    uint32_t size_ = 0;        // bytes of small region
    uint32_t used_bytes_ = 0;  // formatted pages total bytes

    wxsamp_internal::SlabPage class_pages_[WXM_SMALL_CLASS_COUNT][WXM_SMALL_MAX_PAGES_PER_CLASS];
    uint16_t class_page_count_[WXM_SMALL_CLASS_COUNT];

    struct {
        uint32_t in_use_bytes;
        uint32_t objects_alive;
        uint32_t failed_allocs;
    } stats_{};

    bool pick_class(uint32_t n, uint8_t* out_cls, uint16_t* out_bsize) {
        for (uint8_t i = 0; i < WXM_SMALL_CLASS_COUNT; ++i) {
            if (n <= class_block_[i]) {
                *out_cls = i;
                *out_bsize = class_block_[i];
                return true;
            }
        }
        return false;
    }

    bool ensure_space(uint32_t add_bytes) {
        if (used_bytes_ + add_bytes > size_) {
            stats_.failed_allocs++;
            return false;
        }
        return true;
    }

    static constexpr uint32_t kNoBacking = 0xFFFFFFFFu;

    // Formats a page for `cls` and returns its index, or -1. The entry is
    // this class's first hole, else a new one at the end; the backing is the
    // hole's own, else never-used arena, else a hole taken from another class.
    int format_new_page(uint8_t cls) {
        uint16_t index = class_page_count_[cls];
        for (uint16_t p = 0; p < class_page_count_[cls]; ++p) {
            if (class_pages_[cls][p].slots == 0) {
                index = p;
                break;
            }
        }
        if (index >= WXM_SMALL_MAX_PAGES_PER_CLASS) {
            stats_.failed_allocs++;
            return -1;
        }
        uint32_t base_off =
            index < class_page_count_[cls] ? class_pages_[cls][index].base_off : kNoBacking;
        if (base_off == kNoBacking && used_bytes_ + WXM_SMALL_PAGE_BYTES <= size_) {
            base_off = used_bytes_;
            used_bytes_ += WXM_SMALL_PAGE_BYTES;
        }
        for (uint8_t c = 0; base_off == kNoBacking && c < WXM_SMALL_CLASS_COUNT; ++c) {
            for (uint16_t p = 0; p < class_page_count_[c]; ++p) {
                auto& hole = class_pages_[c][p];
                if (hole.slots == 0 && hole.base_off != kNoBacking) {
                    base_off = hole.base_off;
                    hole.base_off = kNoBacking;
                    break;
                }
            }
        }
        if (base_off == kNoBacking) {
            stats_.failed_allocs++;
            return -1;
        }
        auto& pg = class_pages_[cls][index];
        pg.base_off = base_off;
        pg.used = 0;
        pg.slots = (uint16_t)(WXM_SMALL_PAGE_BYTES / class_block_[cls]);
        const uint32_t words = ((pg.slots + 31u) / 32u);
        for (uint32_t i = 0; i < words; i++)
            pg.bm[i] = 0xFFFFFFFFu;  // all free
        // Mask off extra bits beyond slots
        const uint32_t extra = words * 32u - pg.slots;
        if (extra)
            pg.bm[words - 1] &= (0xFFFFFFFFu >> extra);
        if (index == class_page_count_[cls])
            class_page_count_[cls]++;
        return index;
    }

    static inline int ffs32(uint32_t x) { return x ? __builtin_ctz(x) : -1; }

    static int pop_free_slot(wxsamp_internal::SlabPage& pg) {
        const uint32_t words = ((pg.slots + 31u) / 32u);
        for (uint32_t i = 0; i < words; i++) {
            uint32_t w = pg.bm[i];
            if (!w)
                continue;  // no free bit
            int bit = ffs32(w);
            if (bit >= 0) {
                pg.bm[i] &= ~(1u << bit);  // mark used
                return (int)(i * 32u + bit);
            }
        }
        return -1;
    }

    static bool mark_slot_free(wxsamp_internal::SlabPage& pg, uint16_t slot) {
        if (slot >= pg.slots)
            return false;
        uint32_t i = slot / 32u;
        uint32_t bit = slot % 32u;
        uint32_t mask = (1u << bit);
        if (pg.bm[i] & mask)
            return false;  // was already free
        pg.bm[i] |= mask;
        return true;
    }

    static void fill_handle_small(
        wxsamp_t& h, uint8_t cls, uint16_t page, uint16_t slot, uint32_t len) {
        h.cls = cls;
        h.page = page;
        h.slot = slot;
        h.len = len;
    }
};

// External definition for static constexpr member (required by some compilers/linkers)
constexpr uint16_t SmallSlabPool::class_block_[WXM_SMALL_CLASS_COUNT];

// ===== Large extent pool (16 KiB pages, sorted coalescing runs) =====
class LargeExtentPool {
   public:
    bool init(uint8_t* base, uint32_t bytes) {
        base_ = nullptr;
        size_ = 0;
        run_count_ = 0;
        in_use_bytes_ = objects_alive_ = failed_allocs_ = 0;
        const uint32_t pages = bytes / WXM_LARGE_PAGE_BYTES;
        // N pages need at most ceil(N/2) separated free runs. Admit only arenas
        // whose worst-case free list and every handle fit, so release cannot
        // leak a valid allocation when the arena is maximally fragmented.
        if (!base || pages == 0 || pages > UINT16_MAX || pages > 2u * WXM_LARGE_MAX_RUNS)
            return false;
        base_ = base;
        size_ = pages * WXM_LARGE_PAGE_BYTES;
        run_count_ = 1;
        free_runs_[0] = {0u, static_cast<uint16_t>(pages)};
        return true;
    }

    bool alloc(uint32_t nbytes, wxsamp_t* out) {
        // Reject impossible requests before rounding. The conventional
        // `(nbytes + page - 1) / page` expression wraps for RIFF data sizes
        // near UINT32_MAX; need_pages then becomes zero and the allocator
        // returns the arena base without reserving any pages.
        if (nbytes == 0 || nbytes > size_ || out == nullptr) {
            failed_allocs_++;
            return false;
        }
        const uint32_t need_pages = 1u + ((nbytes - 1u) / WXM_LARGE_PAGE_BYTES);
        int idx = find_best_fit(need_pages);
        if (idx < 0) {
            failed_allocs_++;
            return false;
        }
        uint32_t first = free_runs_[idx].first;
        if (free_runs_[idx].count == need_pages)
            remove_run(idx);
        else {
            // init bounds all page indices/counts; best-fit proves this split fits.
            auto& run = free_runs_[idx];
            run.first = static_cast<uint16_t>(run.first + need_pages);
            run.count = static_cast<uint16_t>(run.count - need_pages);
        }
        fill_handle_large(*out, first, (uint16_t)need_pages, nbytes);
        in_use_bytes_ += need_pages * WXM_LARGE_PAGE_BYTES;
        objects_alive_++;
        return true;
    }

    bool ptr(const wxsamp_t& h, void** out_ptr) const {
        if (!out_ptr || !valid_handle(h))
            return false;
        *out_ptr = base_ + (uint32_t)h.page * WXM_LARGE_PAGE_BYTES;
        return true;
    }

    bool release(wxsamp_t* h) {
        if (!h || !valid_handle(*h) || !insert_run({h->page, h->slot}))
            return false;
        const uint32_t bytes = (uint32_t)h->slot * WXM_LARGE_PAGE_BYTES;
        in_use_bytes_ = (in_use_bytes_ >= bytes) ? (in_use_bytes_ - bytes) : 0;
        objects_alive_ = objects_alive_ ? objects_alive_ - 1 : 0;
        return true;
    }

    // Merges into `s`: fill_small_stats() must run first (stats() does) -
    // the in_use/alive/failed fields accumulate across both pools
    // (review M8: they previously reflected the small pool only).
    void fill_large_stats(wxsamp_stats_t& s) const {
        s.large_total_bytes = size_;
        s.large_free_bytes = free_bytes();
        s.largest_free_bytes = largest_free_bytes();
        s.in_use_bytes += in_use_bytes_;
        s.objects_alive += objects_alive_;
        s.failed_allocs += failed_allocs_;
    }

   private:
    static_assert(WXM_LARGE_PAGE_BYTES > 0 && WXM_LARGE_MAX_RUNS > 0 &&
                      WXM_LARGE_MAX_RUNS <= UINT16_MAX,
                  "extent configuration must fit its bounded metadata");
    struct Run {
        uint16_t first;
        uint16_t count;
    };
    uint8_t* base_ = nullptr;
    uint32_t size_ = 0;
    Run free_runs_[WXM_LARGE_MAX_RUNS];
    uint16_t run_count_ = 0;
    uint32_t in_use_bytes_ = 0;
    uint32_t objects_alive_ = 0;
    uint32_t failed_allocs_ = 0;

    inline uint32_t pages_total() const { return size_ / WXM_LARGE_PAGE_BYTES; }

    // Handles are internal, non-owning values; the registry owns their lifetime.
    // Reject malformed ranges and copied handles whose pages are already free
    // before pointer arithmetic or changing the free-list/accounting.
    bool valid_handle(const wxsamp_t& h) const {
        if (h.cls != 0xFF || h.slot == 0 || h.len == 0 || h.page >= pages_total() ||
            h.slot > pages_total() - h.page ||
            h.len > static_cast<uint32_t>(h.slot) * WXM_LARGE_PAGE_BYTES)
            return false;
        // free_runs_ is sorted by first and disjoint, so only the first run
        // ending past h.page can overlap: binary search, O(log runs) for the
        // up to WXM_LARGE_MAX_RUNS runs, not a linear scan per ptr()/release().
        const uint32_t end = static_cast<uint32_t>(h.page) + h.slot;
        uint16_t lo = 0, hi = run_count_;
        while (lo < hi) {
            const uint16_t mid = static_cast<uint16_t>(lo + (hi - lo) / 2u);
            if (static_cast<uint32_t>(free_runs_[mid].first) + free_runs_[mid].count <= h.page)
                lo = static_cast<uint16_t>(mid + 1u);
            else
                hi = mid;
        }
        return lo == run_count_ || free_runs_[lo].first >= end;
    }

    int find_best_fit(uint32_t need) {
        int best = -1;
        uint32_t best_count = 0xFFFFFFFFu;
        for (int i = 0; i < run_count_; ++i) {
            auto& r = free_runs_[i];
            if (r.count >= need && r.count < best_count) {
                best = i;
                best_count = r.count;
            }
        }
        return best;
    }

    void remove_run(int idx) {
        for (int i = idx; i < run_count_ - 1; ++i)
            free_runs_[i] = free_runs_[i + 1];
        run_count_--;
    }

    bool insert_run(Run r) {
        uint16_t next = 0;
        while (next < run_count_ && free_runs_[next].first < r.first)
            ++next;
        const bool left =
            next && free_runs_[next - 1].first + free_runs_[next - 1].count == r.first;
        const bool right = next < run_count_ && r.first + r.count == free_runs_[next].first;
        // Merge before asking for a new metadata slot, including at capacity.
        if (left) {
            auto& previous = free_runs_[next - 1];
            previous.count += r.count;
            if (right) {
                previous.count += free_runs_[next].count;
                remove_run(next);
            }
        } else if (right) {
            free_runs_[next].first = r.first;
            free_runs_[next].count += r.count;
        } else {
            if (run_count_ == WXM_LARGE_MAX_RUNS)
                return false;  // impossible for a valid arena/handle; retain ownership
            for (uint16_t i = run_count_; i > next; --i)
                free_runs_[i] = free_runs_[i - 1];
            free_runs_[next] = r;
            ++run_count_;
        }
        return true;
    }

    uint32_t free_bytes() const {
        uint64_t s = 0;
        for (int i = 0; i < run_count_; ++i)
            s += (uint64_t)free_runs_[i].count * WXM_LARGE_PAGE_BYTES;
        return (uint32_t)s;
    }
    uint32_t largest_free_bytes() const {
        uint32_t m = 0;
        for (int i = 0; i < run_count_; ++i) {
            uint32_t b = free_runs_[i].count * WXM_LARGE_PAGE_BYTES;
            if (b > m)
                m = b;
        }
        return m;
    }

    static void fill_handle_large(wxsamp_t& h,
                                  uint32_t first_page,
                                  uint16_t page_count,
                                  uint32_t len) {
        h.cls = 0xFF;
        h.page = (uint16_t)first_page;
        h.slot = page_count;
        h.len = len;
    }
};

// ===== Unified manager =====
class SampleMemMgr {
   public:
    // Provide a single contiguous SDRAM region; we'll carve small/large split
    bool init(void* sdram_base, uint32_t sdram_bytes, uint32_t small_bytes) {
        initialized_ = false;
        requested_bytes_ = 0;
        memset(size_bins_, 0, sizeof(size_bins_));
        if (!sdram_base || small_bytes > sdram_bytes ||
            sdram_bytes - small_bytes < WXM_LARGE_PAGE_BYTES) {
            return false;
        }
        uint8_t* base = static_cast<uint8_t*>(sdram_base);
        uint32_t sb = (small_bytes / WXM_SMALL_PAGE_BYTES) * WXM_SMALL_PAGE_BYTES;
        small_.init(base, sb);
        if (!large_.init(base + sb, sdram_bytes - sb))
            return false;
        initialized_ = true;
        return true;
    }

    // Route allocation by threshold. Zero-byte requests are rejected: a
    // len==0 handle is the "released" sentinel, so allocating one would
    // leak its slot on release().
    bool alloc(uint32_t nbytes, wxsamp_t* out) {
        if (!initialized_ || nbytes == 0 || !out)
            return false;
        // Fallback to an extent if the matching small class is exhausted.
        const bool allocated = (nbytes <= class_threshold_bytes() && small_.alloc(nbytes, out)) ||
                               large_.alloc(nbytes, out);
        if (allocated) {
            requested_bytes_ += nbytes;
            ++size_bins_[SizeBin(nbytes)];
        }
        return allocated;
    }

    // Direct pointer for read access. len == 0 is the released-handle
    // sentinel (see release() below): without this guard a zeroed handle
    // would "succeed" with a pointer to small-pool class 0 / page 0 /
    // slot 0 instead of failing.
    bool ptr(const wxsamp_t& h, void** out_ptr) {
        if (!initialized_ || !out_ptr || h.len == 0)
            return false;
        if (h.cls == 0xFF)
            return large_.ptr(h, out_ptr);
        return small_.ptr(h, out_ptr);
    }

    // Zero the handle only after a successful release. A rejected handle
    // retains its ownership evidence; a zeroed handle remains a safe no-op.
    void release(wxsamp_t* h) {
        if (!initialized_ || !h || h->len == 0)
            return;
        const bool released = h->cls == 0xFF ? large_.release(h) : small_.release(h);
        if (released) {
            requested_bytes_ -= h->len;
            --size_bins_[SizeBin(h->len)];
            *h = {};
        }
    }

    void stats(wxsamp_stats_t* s) {
        if (!s)
            return;
        memset(s, 0, sizeof(*s));
        if (!initialized_)
            return;
        small_.fill_small_stats(*s);
        large_.fill_large_stats(*s);
        s->requested_bytes = requested_bytes_;
        memcpy(s->size_bins, size_bins_, sizeof(size_bins_));
    }

    bool initialized() const { return initialized_; }

    // Optional: prewarm N pages for a class
    bool prewarm_small(uint8_t cls, uint16_t pages) {
        return small_.add_pages_for_class(cls, pages);
    }

    static constexpr uint32_t class_threshold_bytes() {
        // largest small class size (1KB - last element of {32,64,128,256,512,1024})
        return 1024u;
    }

   private:
    static unsigned SizeBin(uint32_t bytes) {
        return bytes <= 1024 ? 0 : bytes <= 4096 ? 1 : bytes <= 16384 ? 2 : bytes <= 65536 ? 3 : 4;
    }
    uint32_t requested_bytes_ = 0;
    uint32_t size_bins_[kSampleAllocationBins]{};
    SmallSlabPool small_;
    LargeExtentPool large_;
    bool initialized_ = false;
};

/* =====================================================================
 *  Example usage on Daisy (init + quick test)
 * ===================================================================== */
#ifdef WXM_MEM_TEST
#include <assert.h>
static void wxm_mem_test() {
    static uint8_t fake_sdram[2 * 1024 * 1024];  // 2 MiB test arena
    SampleMemMgr mm;
    mm.init(fake_sdram, sizeof(fake_sdram), 256 * 1024);  // 256KB small pool

    // small alloc
    wxsamp_t a{};
    bool ok = mm.alloc(200, &a);
    assert(ok && a.cls != 0xFF);
    void* p = nullptr;
    mm.ptr(a, &p);
    assert(p != nullptr);

    // large alloc ~200KB
    wxsamp_t b{};
    ok = mm.alloc(200 * 1024, &b);
    assert(ok && b.cls == 0xFF);

    // stats
    wxsamp_stats_t st;
    mm.stats(&st);
    assert(st.in_use_bytes > 0);

    // free
    mm.release(&a);
    mm.release(&b);
}
#endif

/* =====================================================================
 *  Integration notes
 *  - Place SampleMemMgr in your Daisy app singleton; call init() after SDRAM bring-up.
 *  - Route all sample loads through alloc(); copy bytes into mm.ptr(handle) buffer(s).
 *  - Never malloc/free during audio; release() only from the main loop.
 *  - Expose stats() to your diagnostics UI.
 * ===================================================================== */
