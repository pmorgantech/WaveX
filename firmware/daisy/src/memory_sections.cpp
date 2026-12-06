#include "memory_sections.h"

#include "stm32h7xx.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

extern "C" {
extern uint8_t __itcm_text_start__;
extern uint8_t __itcm_text_end__;
extern uint8_t __itcm_text_load__;
extern uint8_t __wavex_dtcm_rodata_start__;
extern uint8_t __wavex_dtcm_rodata_end__;
extern uint8_t __wavex_dtcm_rodata_load__;
extern uint8_t __wavex_callback_start__;
extern uint8_t __wavex_callback_end__;
extern uint8_t __wavex_callback_load__;
extern uint8_t __dtcmram_bss_start__;
extern uint8_t __dtcmram_bss_end__;
extern uint8_t __wavex_stack_floor;
extern uint8_t __wavex_stack_top;
}

namespace WaveX {
namespace MemorySections {

namespace {
constexpr uint32_t kStackColor = 0xa5c39e71;
uint32_t stack_free_min = 0;
}  // namespace

[[gnu::noinline]] void InitStackWatermark() {
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    const auto floor = reinterpret_cast<uintptr_t>(&__wavex_stack_floor);
    const auto top = reinterpret_cast<uintptr_t>(&__wavex_stack_top);
    const auto stop = static_cast<uintptr_t>(__get_MSP()) & ~uintptr_t{3};
    if (stop >= floor && stop <= top) {
        // Volatile stores prevent an out-of-line memset from creating a frame
        // inside the region being colored. No calls after reading MSP.
        for (auto address = floor; address < stop; address += sizeof(uint32_t))
            *reinterpret_cast<volatile uint32_t*>(address) = kStackColor;
        stack_free_min = static_cast<uint32_t>(stop - floor);
    }
    __set_PRIMASK(primask);
}

StackStats StackWatermark() {
    const auto floor = reinterpret_cast<uintptr_t>(&__wavex_stack_floor);
    auto address = floor;
    const auto stop = floor + stack_free_min;
    while (address < stop && *reinterpret_cast<volatile const uint32_t*>(address) == kStackColor)
        address += sizeof(uint32_t);
    stack_free_min = static_cast<uint32_t>(address - floor);
    return {static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&__wavex_stack_top) - floor),
            stack_free_min};
}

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
    // The SRAM debug image loads ITCM in place over SWD (wavex_sram_debug.lds)
    // and makes the two symbols equal. GCC folds a direct comparison of two
    // distinct objects' addresses to "different", so hide it from the optimiser.
    auto load = reinterpret_cast<uintptr_t>(&__itcm_text_load__);
    asm("" : "+r"(load));
    if (size > 0 && load != reinterpret_cast<uintptr_t>(&__itcm_text_start__)) {
        std::memcpy(&__itcm_text_start__, &__itcm_text_load__, size);
        __DSB();
        __ISB();
    }
    // Read-only tables linked into DTCM (wavex_itcm_sections.ld). The SRAM
    // debug image leaves them in .rodata and makes this range empty.
    const size_t tables =
        static_cast<size_t>(&__wavex_dtcm_rodata_end__ - &__wavex_dtcm_rodata_start__);
    if (tables > 0) {
        std::memcpy(&__wavex_dtcm_rodata_start__, &__wavex_dtcm_rodata_load__, tables);
        __DSB();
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
