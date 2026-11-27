SECTIONS
{
    .wavex_background (NOLOAD) : ALIGN(32)
    {
        *(.wavex_background)
        *(.wavex_background*)
        . = ALIGN(32);
    } > RAM_D2
}

/* Preserve at least 2 KiB for late DMA bookkeeping/alignment growth. */
ASSERT(SIZEOF(.sram1_bss) <= 30K,
       "WaveX D2 DMA budget exceeded: .sram1_bss must remain <= 30 KiB")

/* memory_sections.h promises WAVEX_BACKGROUND_DATA (CDC class records among
   it) sits outside libDaisy's non-cacheable D2 DMA window. The QSPI script
   carves that window out as RAM_D2_DMA; the flash script, which has no such
   region, fails to link here instead of silently mapping RAM_D2 over it. */
ASSERT(ADDR(.wavex_background) >= ORIGIN(RAM_D2_DMA) + LENGTH(RAM_D2_DMA),
       "WaveX .wavex_background must stay outside the non-cacheable D2 DMA window")

/* DTCM grows upward while the main/IRQ stack descends from 0x20020000. */
ASSERT(SIZEOF(.dtcmram_bss) <= 64K,
       "WaveX DTCM static budget exceeded: preserve at least 64 KiB for stacks")

/* Checked by WaveX's _sbrk; end is libDaisy's base of the newlib heap. */
PROVIDE(__wavex_heap_limit = ORIGIN(SRAM) + LENGTH(SRAM));
ASSERT(end + 16K <= __wavex_heap_limit,
       "WaveX AXI heap reserve must remain >= 16 KiB")
PROVIDE(__wavex_stack_floor = ORIGIN(DTCMRAM) + 64K);
PROVIDE(__wavex_stack_top = ORIGIN(DTCMRAM) + LENGTH(DTCMRAM));
