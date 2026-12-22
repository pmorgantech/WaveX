/*
 * WaveX direct-SWD SRAM layout.
 *
 * Based on libDaisy v8.1.0's core/STM32H750IB_sram.lds, with WaveX's
 * project-specific sections and memory budgets folded in. The stock layout
 * places all .data and .bss in 128 KiB of DTCM; WaveX's foreground state is
 * larger, so ordinary .bss lives in D2 SRAM and a small, explicitly-cleared
 * spill range lives in D3 SRAM. Late CPU runtime uses a debug-only SDRAM
 * reservation initialized after SDRAM bring-up; DMA buffers remain internal. Code and initialization images remain wholly
 * in internal SRAM -- this script never places or loads a section in QSPI.
 */

ENTRY(Reset_Handler)

MEMORY
{
    FLASH       (RX)  : ORIGIN = 0x08000000, LENGTH = 128K
    DTCMRAM     (RWX) : ORIGIN = 0x20000000, LENGTH = 128K
    SRAM        (RWX) : ORIGIN = 0x24000000, LENGTH = 512K - 32K
    RAM_D2_DMA  (RWX) : ORIGIN = 0x30000000, LENGTH = 32K
    RAM_D2      (RWX) : ORIGIN = 0x30008000, LENGTH = 256K
    RAM_D3      (RWX) : ORIGIN = 0x38000000, LENGTH = 64K
    BACKUP_SRAM (RWX) : ORIGIN = 0x38800000, LENGTH = 4K
    ITCMRAM     (RWX) : ORIGIN = 0x00000000, LENGTH = 64K
    SDRAM       (RWX) : ORIGIN = 0xc0000000, LENGTH = 64M - 512K
    DEBUG_SDRAM (RWX) : ORIGIN = 0xc3f80000, LENGTH = 512K
}

_estack = 0x20020000;

SECTIONS
{
    /*
     * Ahead of .text: the first rule to match an input section claims it, so
     * .text's generic *(.text*) would otherwise take the objects below.
     */
    .itcm_text : ALIGN(4)
    {
        /*
         * Keep code off address 0. libDaisy's QSPIHandle::Impl::Init calls
         * HAL_QSPI_DeInit before setting the handle's Instance, so
         * __HAL_QSPI_DISABLE clears bit 0 of the word at address 0. The QSPI
         * image copies ITCM after DaisySeed::Init and never sees it. Loaded in
         * place, the first ITCM function's push became an stmdb through r12
         * and the UART4 IRQ took an imprecise bus fault (2026-12-01).
         */
        . += 32;
        __itcm_text_start__ = .;
        *(.itcm_text)
        *(.itcm_text*)
        *(.wavex_itcm_tail*)
        /*
         * Foreground storage code, moved out of the 480 KB SRAM region, which
         * also holds every other .text and the 16 KiB heap reserve. ITCM loads
         * in place over SWD, so these run from reset. On 2026-12-21 this
         * section was 28 KB of 64 KB and SRAM missed the reserve by 4,448 B.
         */
        *bank_session.cpp.obj(.text .text.*)
        *project_session.cpp.obj(.text .text.*)
        *sample_file_job.cpp.obj(.text .text.*)
        . = ALIGN(4);
        __itcm_text_end__ = .;
    } > ITCMRAM

    .isr_vector :
    {
        . = ALIGN(4);
        KEEP(*(.isr_vector))
        . = ALIGN(4);
    } > SRAM

    .text :
    {
        . = ALIGN(4);
        _stext = .;
        *(.text)
        *(.text*)
        *(.wavex_d2_text*)
        *(.rodata)
        *(.rodata*)
        *(.qspiflash_text)
        *(.qspiflash_text*)
        *(.glue_7)
        *(.glue_7t)
        KEEP(*(.init))
        KEEP(*(.fini))
        . = ALIGN(4);
        _etext = .;
    } > SRAM

    .ARM.extab :
    {
        . = ALIGN(4);
        *(.ARM.extab)
        *(.gnu.linkonce.armextab.*)
        . = ALIGN(4);
    } > SRAM

    .exidx :
    {
        . = ALIGN(4);
        PROVIDE(__exidx_start = .);
        *(.ARM.exidx*)
        . = ALIGN(4);
        PROVIDE(__exidx_end = .);
    } > SRAM

    .ARM.attributes 0 : { *(.ARM.attributes) }

    .preinit_array :
    {
        PROVIDE_HIDDEN(__preinit_array_start = .);
        KEEP(*(.preinit_array*))
        PROVIDE_HIDDEN(__preinit_array_end = .);
    } > SRAM

    .init_array :
    {
        PROVIDE_HIDDEN(__init_array_start = .);
        KEEP(*(SORT(.init_array.*)))
        KEEP(*(.init_array*))
        PROVIDE_HIDDEN(__init_array_end = .);
    } > SRAM

    .fini_array :
    {
        PROVIDE_HIDDEN(__fini_array_start = .);
        KEEP(*(.fini_array*))
        KEEP(*(SORT(.fini_array.*)))
        PROVIDE_HIDDEN(__fini_array_end = .);
    } > SRAM

    /*
     * SDMMC1's internal DMA is a D1-domain bus master and cannot reach D2 or
     * D3 SRAM on STM32H750. Keep every FatFS sector buffer and every direct
     * read/write staging buffer in AXI SRAM. The normal QSPI layout already
     * puts these objects here; this section preserves that hardware contract
     * when the SRAM-only image spills ordinary .bss into D2/D3.
     */
    .sram_debug_sd_axi_bss (NOLOAD) :
    {
        . = ALIGN(32);
        PROVIDE(__wavex_sram_debug_sd_axi_bss_start__ = .);
        *(.bss._ZN5WaveX7Storage6SdSdioL7s_sd_fsE)
        *(.bss._ZL15s_metadata_file)
        *(.bss._ZL14s_metadata_buf)
        *(.bss._ZN5WaveX11AudioEngineL12s_cvcal_fileE)
        *(.bss._ZN5WaveX11AudioEngineL5s_wavE)
        /* SampleLoadJob owns the FIL sector window used by SDMMC. */
        *(.bss._ZN5WaveX11AudioEngineL13s_sample_loadE)
        /* Project file adapter and Bank-reference reader embed FIL windows. */
        *(.bss._ZN5WaveX11AudioEngineL17s_project_sessionE)
        /* Saved Sample metadata uses its own read-only FIL sector window. */
        *(.bss._ZN5WaveX7Storage12_GLOBAL__N_114reader_storageE)
        *(.bss._ZN5WaveX11AudioEngineL12s_sd_buffersE)
        *(.bss._ZN5WaveX11AudioEngineL14s_prebuffer_sdE)
        *(.bss._ZN5WaveX11AudioEngineL11s_sample_ioE)
        /* SdIo bounces every SDMMC transfer whose buffer is outside AXI SRAM. */
        *(.bss._ZN5WaveX7Storage4SdIo12_GLOBAL__N_16bounceE)
        *(.bss._ZN5WaveX11AudioEngine9SfzLoader12_GLOBAL__N_1L6s_fileE)
        *(.bss._ZN5WaveX11AudioEngine9SfzLoader12_GLOBAL__N_1L10s_out_fileE)
        . = ALIGN(32);
        PROVIDE(__wavex_sram_debug_sd_axi_bss_end__ = .);
    } > SRAM

    .sram1_bss (NOLOAD) :
    {
        . = ALIGN(4);
        _ssram1_bss = .;
        PROVIDE(__sram1_bss_start__ = _ssram1_bss);
        *(.sram1_bss)
        *(.sram1_bss*)
        . = ALIGN(4);
        _esram1_bss = .;
        PROVIDE(__sram1_bss_end__ = _esram1_bss);
    } > RAM_D2_DMA

    .data :
    {
        . = ALIGN(4);
        _sdata = .;
        PROVIDE(__data_start__ = _sdata);
        *(.data)
        *(.data*)
        *(.qspiflash_data)
        *(.qspiflash_data*)
        . = ALIGN(4);
        _edata = .;
        PROVIDE(__data_end__ = _edata);
    } > DTCMRAM  /* loaded in place: see .itcm_text */

    _sidata = LOADADDR(.data);

    /*
     * Keep the startup file's automatic .bss range empty. Its Reset_Handler
     * clears that range before SystemInit() enables D2 SRAM; WaveX clears the
     * actual D2/D3 ranges from a preinit hook after SystemInit instead.
     */
    .bss (NOLOAD) :
    {
        . = ALIGN(4);
        _sbss = .;
        PROVIDE(__bss_start__ = _sbss);
        _ebss = .;
        PROVIDE(__bss_end__ = _ebss);
    } > DTCMRAM

    /*
     * These are large CPU-only parser buffers and streaming cursor tags, never DMA buffers. Moving them makes the remaining SRAM-only state fit in D2. The
     * preinit hook clears every SRAM-only BSS range before constructors.
     */
    .sram_debug_bss (NOLOAD) :
    {
        . = ALIGN(32);
        PROVIDE(__wavex_sram_debug_bss_start__ = .);
        *(.sram_debug_cpu_d3)
        *(.bss._ZN5WaveX11AudioEngine9SfzLoader12_GLOBAL__N_1L8s_parserE)
        *(.bss._ZN5WaveX11AudioEngine9SfzLoader12_GLOBAL__N_1L18s_fallback_subdirsE)
        . = ALIGN(32);
        PROVIDE(__wavex_sram_debug_bss_end__ = .);
    } > RAM_D3

    /* CPU-only state, cleared/constructed by main AFTER SDRAM initialization. */
    .sram_debug_runtime (NOLOAD) : ALIGN(32)
    {
        __wavex_debug_runtime_start__ = .;
        *(.sram_debug_runtime)
        . = ALIGN(32);
        __wavex_debug_runtime_end__ = .;
    } > DEBUG_SDRAM

    .wavex_background (NOLOAD) : ALIGN(32)
    {
        *(.wavex_background)
        *(.wavex_background*)
        . = ALIGN(32);
    } > SRAM

    .sram_debug_d2_bss (NOLOAD) :
    {
        . = ALIGN(4);
        PROVIDE(__wavex_sram_debug_d2_bss_start__ = .);
        *(.bss)
        *(.bss*)
        *(.qspiflash_bss)
        *(.qspiflash_bss*)
        *(COMMON)
        . = ALIGN(4);
        PROVIDE(__wavex_sram_debug_d2_bss_end__ = .);
    } > RAM_D2

    .dtcmram_bss (NOLOAD) :
    {
        . = ALIGN(4);
        _sdtcmram_bss = .;
        PROVIDE(__dtcmram_bss_start__ = _sdtcmram_bss);
        *(.dtcmram_bss)
        *(.dtcmram_bss*)
        . = ALIGN(4);
        _edtcmram_bss = .;
        PROVIDE(__dtcmram_bss_end__ = _edtcmram_bss);
    } > DTCMRAM

    /*
     * .data and .itcm_text load straight to their run addresses: GDB writes
     * the TCMs over SWD after "reset halt", and nothing resets afterward (a
     * reset returns to the QSPI image). A staging copy in SRAM would cost
     * the 480 KB region their whole size again (about 42 KB on 2026-12-01,
     * when the image overflowed SRAM by 3,352 B). The .data copy in
     * Reset_Handler then sees source == destination, and InitItcm skips
     * because __itcm_text_load__ equals __itcm_text_start__.
     */
    __itcm_text_load__ = __itcm_text_start__;  /* not LOADADDR: that is the pad */
    /* Ordinary .text is already in SRAM for direct SWD loading. */
    /* The DTCM lookup tables stay in ordinary .rodata here: nothing to copy. */
    __wavex_dtcm_rodata_start__ = ORIGIN(DTCMRAM);
    __wavex_dtcm_rodata_end__ = __wavex_dtcm_rodata_start__;
    __wavex_dtcm_rodata_load__ = __wavex_dtcm_rodata_start__;
    __wavex_callback_start__ = ORIGIN(RAM_D2);
    __wavex_callback_end__ = __wavex_callback_start__;
    __wavex_callback_load__ = __wavex_callback_start__;


    .sdram_bss (NOLOAD) :
    {
        . = ALIGN(4);
        _ssdram_bss = .;
        PROVIDE(__sdram_bss_start = _ssdram_bss);
        *(.sdram_bss)
        *(.sdram_bss*)
        . = ALIGN(4);
        _esdram_bss = .;
        PROVIDE(__sdram_bss_end = _esdram_bss);
    } > SDRAM

    .backup_sram (NOLOAD) :
    {
        . = ALIGN(4);
        _sbackup_sram = .;
        PROVIDE(__backup_sram_start = _sbackup_sram);
        *(.backup_sram)
        *(.backup_sram*)
        . = ALIGN(4);
        _ebackup_sram = .;
        PROVIDE(__backup_sram_end = _ebackup_sram);
    } > BACKUP_SRAM

    .heap (NOLOAD) :
    {
        . = ALIGN(4);
        PROVIDE(__heap_start__ = .);
        PROVIDE(__heap_start = .);
        KEEP(*(.heap))
        . = ALIGN(4);
        PROVIDE(__heap_end = .);
        PROVIDE(__heap_end__ = .);
    } > SRAM

    PROVIDE(end = .);
    PROVIDE(__wavex_heap_limit = ORIGIN(SRAM) + LENGTH(SRAM));
    PROVIDE(__wavex_stack_floor = ORIGIN(DTCMRAM) + 64K);
    PROVIDE(__wavex_stack_top = ORIGIN(DTCMRAM) + LENGTH(DTCMRAM));

    .reserved_for_stack (NOLOAD) :
    {
        . = ALIGN(4);
        PROVIDE(__reserved_for_stack_start__ = .);
        KEEP(*(.reserved_for_stack))
        . = ALIGN(4);
        PROVIDE(__reserved_for_stack_end__ = .);
    } > DTCMRAM

    /* libDaisy's scripts end with an output section named DISCARD listing
     * libc.a, libm.a and libgcc.a. Naming an archive as an input section
     * makes ld open it, which pulls the full newlib libc.a in ahead of the
     * -lc_nano the specs select. Deliberately omitted - see CMakeLists.txt. */
}

ASSERT(end + 16K <= __wavex_heap_limit,
       "WaveX AXI heap reserve must remain >= 16 KiB")
ASSERT(SIZEOF(.sram1_bss) <= 30K,
       "WaveX D2 DMA budget exceeded: .sram1_bss must remain <= 30 KiB")
ASSERT(SIZEOF(.sram_debug_sd_axi_bss) <= 80K,
       "WaveX SRAM debug SD/AXI budget exceeded 80 KiB")
ASSERT(SIZEOF(.sram_debug_bss) <= LENGTH(RAM_D3),
       "WaveX SRAM debug D3 spill exceeded 64 KiB")
ASSERT(SIZEOF(.data) + SIZEOF(.dtcmram_bss) <= 64K,
       "WaveX SRAM debug DTCM budget exceeded: preserve at least 64 KiB for stacks")
