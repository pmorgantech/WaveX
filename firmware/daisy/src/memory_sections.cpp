#include "memory_sections.h"

#include "stm32h7xx.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

extern "C" {
extern uint8_t __itcm_text_start__;
extern uint8_t __itcm_text_end__;
extern uint8_t __itcm_text_load__;
extern uint8_t __wavex_callback_start__;
extern uint8_t __wavex_callback_end__;
extern uint8_t __wavex_callback_load__;
extern uint8_t __dtcmram_bss_start__;
extern uint8_t __dtcmram_bss_end__;
}

namespace WaveX {
namespace MemorySections {

// Zero the DTCM .bss.
//
// libDaisy's startup zeroes only _sbss.._ebss, and .dtcmram_bss is a separate
// (NOLOAD) section, so nothing had ever cleared it. Anything placed there with
// WAVEX_DTCM_DATA started as whatever DTCM happened to hold - the previous
// run's data on a warm reset, undefined on a cold one - and its initializer
// was silently discarded.
//
// That is not just untidy. The DTCM voice manager contains callback-visible
// state, pointers, and counters that must start at zero; explicit Init() calls
// then establish every non-zero default before audio starts. This clear must
// therefore run before any DTCM-placed object is initialized or read.
void InitDtcmBss() {
    const size_t size = static_cast<size_t>(&__dtcmram_bss_end__ - &__dtcmram_bss_start__);
    if (size > 0) {
        std::memset(&__dtcmram_bss_start__, 0, size);
        __DSB();
    }
}

void InitItcm() {
    const size_t size = static_cast<size_t>(&__itcm_text_end__ - &__itcm_text_start__);
    if (size > 0) {
        std::memcpy(&__itcm_text_start__, &__itcm_text_load__, size);
        __DSB();
        __ISB();
    }
}

void InitCallbackSram() {
    const auto size = reinterpret_cast<uintptr_t>(&__wavex_callback_end__) -
                      reinterpret_cast<uintptr_t>(&__wavex_callback_start__);
    if (size == 0)
        return;  // direct-SWD image already executes from internal SRAM
    std::memcpy(&__wavex_callback_start__, &__wavex_callback_load__, size);
    // Dedicated cache-line-aligned code in CPU D2, outside the DMA window.
    // Commit the data writes before fetching instructions from this address.
    SCB_CleanDCache_by_Addr(&__wavex_callback_start__, static_cast<int32_t>(size));
    __DSB();
    SCB_InvalidateICache();
    __DSB();
    __ISB();
}

}  // namespace MemorySections
}  // namespace WaveX
