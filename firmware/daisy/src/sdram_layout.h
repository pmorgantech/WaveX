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
// Foreground loader's WXV document, constructed only after SDRAM bring-up.
// This CPU-only reservation must never be borrowed by render jobs or samples.
constexpr uint32_t kVoiceDocumentBytes = 32u * 1024u;
// Working Voice Pool plus one sound undo point per slot (sfz_loader.cpp
// VoiceWorkspace, ~4.6 KB per slot measured 2026-10-06), sized from the
// capacity in hardware_config.h with headroom for Voice growth. Like the
// registry it comes out of the render scratch, not the sample arena.
constexpr uint32_t kVoicePoolBytes = WAVEX_VOICE_POOL_CAPACITY * 5u * 1024u;
// Working Preset Pool (sfz_loader.cpp PresetWorkspace, ~212 B per slot with its
// identity and revision; Voice/Preset roadmap Stage 6a). It also comes out of
// the render scratch, so the sample arena is unchanged.
constexpr uint32_t kPresetPoolBytes = 32u * 1024u;
// SD bounce buffer (storage/sd_io_diagnostics.cpp): SDMMC1's IDMA ignores
// address bits [1:0], so transfers whose buffer is not cache-line aligned are
// copied through here. Foreground disk I/O only; no other user.
constexpr uint32_t kSdBounceBytes = 4096u;
// Everything beside the sample arena shares one fixed 4 MiB. Check the sum
// before the subtraction below: unsigned arithmetic would wrap the scratch
// size, and the coverage asserts further down hold modulo 2^32 regardless.
constexpr uint32_t kBesideArenaBytes = 4u * 1024u * 1024u;
static_assert(kSampleRegistryBytes + kVoiceDocumentBytes + kVoicePoolBytes + kPresetPoolBytes +
                      kSdBounceBytes + kDebugRuntimeBytes <=
                  kBesideArenaBytes,
              "SDRAM: registry + WXV document + Voice Pool + Preset Pool + SD bounce + debug "
              "runtime exceed the 4 MiB beside the sample arena; lower "
              "WAVEX_VOICE_POOL_CAPACITY (5 KiB per Voice) or shrink a reservation");
constexpr uint32_t kRenderScratchBytes = kBesideArenaBytes - kSampleRegistryBytes -
                                         kVoiceDocumentBytes - kVoicePoolBytes - kPresetPoolBytes -
                                         kSdBounceBytes - kDebugRuntimeBytes;
constexpr uint32_t kSampleArenaBytes = kTotalBytes - kSampleRegistryBytes - kVoiceDocumentBytes -
                                       kVoicePoolBytes - kPresetPoolBytes - kSdBounceBytes -
                                       kRenderScratchBytes - kDebugRuntimeBytes;
constexpr uint32_t kSmallSamplePoolBytes = 256u * 1024u;
static_assert(kSmallSamplePoolBytes < kSampleArenaBytes,
              "SDRAM: the small-sample slab pool must leave room for the large pool");
constexpr uint32_t kLargeSamplePoolBytes = kSampleArenaBytes - kSmallSamplePoolBytes;
constexpr uintptr_t kSampleRegistryBase = kBase + kSampleArenaBytes;
constexpr uintptr_t kVoiceDocumentBase = kSampleRegistryBase + kSampleRegistryBytes;
constexpr uintptr_t kVoicePoolBase = kVoiceDocumentBase + kVoiceDocumentBytes;
constexpr uintptr_t kPresetPoolBase = kVoicePoolBase + kVoicePoolBytes;
constexpr uintptr_t kSdBounceBase = kPresetPoolBase + kPresetPoolBytes;
constexpr uintptr_t kRenderScratchBase = kSdBounceBase + kSdBounceBytes;

static_assert(kSampleArenaBytes + kSampleRegistryBytes + kVoiceDocumentBytes + kVoicePoolBytes +
                      kPresetPoolBytes + kSdBounceBytes + kRenderScratchBytes +
                      kDebugRuntimeBytes ==
                  kTotalBytes,
              "SDRAM: the partitions must sum to the 64 MiB device");
static_assert(kRenderScratchBase + kRenderScratchBytes == kDebugRuntimeBase,
              "SDRAM: the render scratch must end where the debug runtime begins");
static_assert(kVoiceDocumentBase % 32 == 0 && kVoiceDocumentBytes % 32 == 0,
              "SDRAM: kVoiceDocumentBase/Bytes must be 32-byte (cache-line) aligned");
static_assert(kVoicePoolBase % 32 == 0 && kVoicePoolBytes % 32 == 0,
              "SDRAM: kVoicePoolBase/Bytes must be 32-byte (cache-line) aligned");
static_assert(kPresetPoolBase % 32 == 0 && kPresetPoolBytes % 32 == 0,
              "SDRAM: kPresetPoolBase/Bytes must be 32-byte (cache-line) aligned");
static_assert(kSdBounceBase % 32 == 0 && kSdBounceBytes % 512 == 0,
              "SDRAM: the SD bounce buffer must be cache-line aligned and whole sectors");
static_assert(!WAVEX_SRAM_DEBUG || kDebugRuntimeBase == 0xC3F80000u,
              "debug runtime reservation must match wavex_sram_debug.lds");
static_assert((kSampleArenaBytes % (64u * 1024u)) == 0,
              "SDRAM: kSampleArenaBytes must be a multiple of 64 KiB");
static_assert((kSmallSamplePoolBytes % 4096u) == 0,
              "SDRAM: kSmallSamplePoolBytes must be a multiple of the 4 KiB slab page");
static_assert((kLargeSamplePoolBytes % (64u * 1024u)) == 0,
              "SDRAM: kLargeSamplePoolBytes must be a multiple of 64 KiB");

}  // namespace SdramLayout
}  // namespace WaveX
