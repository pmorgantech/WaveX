#pragma once

#include <cstdint>

#ifndef WAVEX_SRAM_DEBUG
#define WAVEX_SRAM_DEBUG 0
#endif
#if WAVEX_SRAM_DEBUG && !defined(UNIT_TEST)
#define WAVEX_ENGINE_BACKGROUND_DATA __attribute__((section(".sram_debug_runtime")))
#define WAVEX_DEBUG_D3_DATA __attribute__((section(".sram_debug_cpu_d3")))
#else
#define WAVEX_ENGINE_BACKGROUND_DATA WAVEX_BACKGROUND_DATA
#define WAVEX_DEBUG_D3_DATA
#endif

#ifdef UNIT_TEST
#define WAVEX_ITCM_CODE
#define WAVEX_ITCM_CODE_NAMED(name)
#else
#define WAVEX_ITCM_CODE __attribute__((section(".itcm_text")))
// Named subsections separate ordinary functions from header COMDAT groups.
#define WAVEX_ITCM_CODE_NAMED(name) __attribute__((section(".itcm_text." name)))
#endif
#define WAVEX_DTCM_DATA __attribute__((section(".dtcmram_bss")))
#ifdef UNIT_TEST
#define WAVEX_CALLBACK_SRAM_CODE_NAMED(name)
#else
// Rare callback-time code (transport commands): cacheable CPU D2 SRAM, so a
// first call misses to SRAM rather than QSPI without spending ITCM. Copied by
// InitCallbackSram; first use must follow it.
#define WAVEX_CALLBACK_SRAM_CODE_NAMED(name) __attribute__((section(".wavex_d2_text." name)))
#endif
#ifdef UNIT_TEST
#define WAVEX_BACKGROUND_DATA
#else
// Raw foreground storage; explicitly constructed after System/SDRAM init.
// Outside the non-cacheable DMA window, never a DMA buffer.
#define WAVEX_BACKGROUND_DATA __attribute__((section(".wavex_background")))
#endif

namespace WaveX {
namespace MemorySections {

// First operation in main, before peripheral initialization. Colors unused
// reserved stack only, below the current MSP; never touches live frames.
void InitStackWatermark();
struct StackStats {
    uint32_t capacity, free_min;
};
// Foreground scan; includes main/IRQ usage since InitStackWatermark, not the
// bootloader or pre-main constructors. Not an overflow guard.
StackStats StackWatermark();

// Zero callback-owned DTCM storage before its explicit initialization.
void InitDtcmBss();
// Copy linked hot code (ITCM) and read-only lookup tables (DTCM) from their
// QSPI load image.
// Call after System::Init, before starting interrupt sources that use them.
void InitItcm();
// Copy measured callback code into cacheable CPU D2 and synchronize caches.
// Call after System::Init, before USB/audio or any relocated function can run.
void InitCallbackSram();

}  // namespace MemorySections
}  // namespace WaveX
