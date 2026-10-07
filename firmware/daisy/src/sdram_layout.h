#pragma once

#include "config/hardware_config.h"

#include <cstdint>
#ifndef WAVEX_SRAM_DEBUG
#define WAVEX_SRAM_DEBUG 0
#endif

namespace WaveX {
namespace SdramLayout {

// Daisy Seed external SDRAM ownership. Keep this partition centralized so
// sample storage and offline rendering can never silently overlap.
constexpr uintptr_t kBase = 0xC0000000u;
constexpr uint32_t kTotalBytes = 64u * 1024u * 1024u;
// The Sample Pool's records (track-and-patch-model.md §4): 1024 entries of
// ~230 B do not fit internal SRAM, so the registry's record table lives
// here, between the arena and the render scratch. Only its 2 KB id index
// stays in SRAM. Main-loop access only.
//
// 512 KB since each record carries the sample's card path (sample_pool.hpp)
// at the system-wide bound: records are ~390 B, so 1024 of them need ~400 KB.
// The space comes out of the render scratch, which shares a fixed 4 MB with
// this partition, so the sample ARENA is unchanged - the one number that
// would have cost user-visible sample memory. Nothing consumes the render
// scratch yet; future jobs must use kRenderScratchBytes.
// Debug-only CPU runtime, initialized after SDRAM bring-up. Sample arena stays 60 MiB.
constexpr uint32_t kDebugRuntimeBytes = WAVEX_SRAM_DEBUG ? 512u * 1024u : 0u;
constexpr uintptr_t kDebugRuntimeBase = kBase + kTotalBytes - kDebugRuntimeBytes;
constexpr uint32_t kSampleRegistryBytes = 512u * 1024u;
// Foreground loader's WXI document, constructed only after SDRAM bring-up.
// This CPU-only reservation must never be borrowed by render jobs or samples.
constexpr uint32_t kInstrumentDocumentBytes = 32u * 1024u;
// Working Instrument Pool plus one sound undo point per slot (sfz_loader.cpp
// InstrumentWorkspace, ~4.6 KB per slot measured 2026-10-06), sized from the
// capacity in hardware_config.h with headroom for Instrument growth. Like the
// registry it comes out of the render scratch, not the sample arena.
constexpr uint32_t kInstrumentPoolBytes = WAVEX_INSTRUMENT_POOL_CAPACITY * 5u * 1024u;
constexpr uint32_t kRenderScratchBytes = 4u * 1024u * 1024u - kSampleRegistryBytes -
                                         kInstrumentDocumentBytes - kInstrumentPoolBytes -
                                         kDebugRuntimeBytes;
constexpr uint32_t kSampleArenaBytes = kTotalBytes - kSampleRegistryBytes -
                                       kInstrumentDocumentBytes - kInstrumentPoolBytes -
                                       kRenderScratchBytes - kDebugRuntimeBytes;
constexpr uint32_t kSmallSamplePoolBytes = 256u * 1024u;
constexpr uint32_t kLargeSamplePoolBytes = kSampleArenaBytes - kSmallSamplePoolBytes;
constexpr uintptr_t kSampleRegistryBase = kBase + kSampleArenaBytes;
constexpr uintptr_t kInstrumentDocumentBase = kSampleRegistryBase + kSampleRegistryBytes;
constexpr uintptr_t kInstrumentPoolBase = kInstrumentDocumentBase + kInstrumentDocumentBytes;
constexpr uintptr_t kRenderScratchBase = kInstrumentPoolBase + kInstrumentPoolBytes;

static_assert(kSampleArenaBytes + kSampleRegistryBytes + kInstrumentDocumentBytes +
                      kInstrumentPoolBytes + kRenderScratchBytes + kDebugRuntimeBytes ==
                  kTotalBytes,
              "SDRAM partitions must cover the complete device");
static_assert(kRenderScratchBase + kRenderScratchBytes == kDebugRuntimeBase,
              "SDRAM partitions must remain contiguous");
static_assert(kInstrumentDocumentBase % 32 == 0 && kInstrumentDocumentBytes % 32 == 0,
              "document reservation must own whole cache lines");
static_assert(kInstrumentPoolBase % 32 == 0 && kInstrumentPoolBytes % 32 == 0,
              "Instrument Pool reservation must own whole cache lines");
static_assert(!WAVEX_SRAM_DEBUG || kDebugRuntimeBase == 0xC3F80000u,
              "debug runtime reservation must match wavex_sram_debug.lds");
static_assert((kSampleArenaBytes % (64u * 1024u)) == 0,
              "sample arena must align to the extent allocator page size");
static_assert((kSmallSamplePoolBytes % 4096u) == 0,
              "small sample pool must align to the slab page size");
static_assert((kLargeSamplePoolBytes % (64u * 1024u)) == 0,
              "large sample pool must align to the extent allocator page size");

}  // namespace SdramLayout
}  // namespace WaveX
