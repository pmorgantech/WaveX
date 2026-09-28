/* Included inside the generated QSPI SECTIONS before its generic .text.
   First match owns an input section; a trailing -T script cannot reclaim it.
   Interrupt vector entry points and early-boot dependencies remain in QSPI. */
    .itcm_text : ALIGN(4)
    {
        __itcm_text_start__ = .;
        *(.itcm_text)
        *(.itcm_text*)

        /* Only callback-time vendor code. Seed::Init runs before InitItcm:
           leave startup-used accessors and libc memory routines in QSPI. */
        *(.text._ZN5daisy11AudioHandle4Impl16InternalCallbackE*)
        *(.text.HAL_DMA_IRQHandler)
        *(.text.SAI_DMARxCplt)
        *(.text.SAI_DMARxHalfCplt)
        *(.text.HAL_SAI_RxCpltCallback)
        *(.text.HAL_SAI_RxHalfCpltCallback)

        /* Global/voice LFO first use follows InitItcm. Keep the kernel in
           QSPI to measure this read-only lookup table independently. */
        *(.rodata.sinTable_f32)

        /* Shared by exp2f/expf/powf, none called before InitItcm. Keep their
           code in QSPI; only this table showed a useful measured mean gain. */
        *libm.a:libm_a-sf_exp2_data.o(.rodata)
        /* Filter initialization and tanf first use follow InitItcm.
           Wrapper/kernel placement is measured; range reduction stays QSPI. */
        *libm.a:libm_a-sf_tan.o(.text)
        *libm.a:libm_a-kf_tan.o(.text)
        . = ALIGN(4);
        __itcm_text_end__ = .;
    } > ITCMRAM AT > QSPIFLASH
    __itcm_text_load__ = LOADADDR(.itcm_text);
