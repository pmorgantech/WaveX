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

        /* Filter initialization and tanf first use follow InitItcm.
           Wrapper/kernel placement is measured; range reduction stays QSPI. */
        *libm.a:libm_a-sf_tan.o(.text)
        *libm.a:libm_a-kf_tan.o(.text)
        /* Heavy per-slice math: exp2f and arm_linear_interp_q31 run per
           route per voice in EvaluateModMatrix, arm_sin_f32 per LFO. First
           callers (EvaluateModMatrix, ApplyParamLocks, PublishLayerLive, the
           LFOs, AudioEngine::Init) all follow InitItcm. exp2f's rare
           overflow/underflow helpers stay in QSPI. */
        *(.text.arm_sin_f32)
        *(.text.arm_linear_interp_q31)
        *libm.a:libm_a-sf_exp2.o(.text)
        /* Additions go last so everything above keeps its address and fetch
           alignment: the audio DMA deadline wrapper (audio_deadline.cpp). */
        *(.wavex_itcm_tail*)
        . = ALIGN(4);
        __itcm_text_end__ = .;
    } > ITCMRAM AT > QSPIFLASH
    __itcm_text_load__ = LOADADDR(.itcm_text);

    /* Read-only lookup tables the callback reads every block. DTCM is as fast
       as ITCM for data loads and has room; ITCM does not. Linked ahead of
       .dtcmram_bss and copied by InitItcm, so first use must follow it.
       - sinTable_f32: global/voice LFOs (arm_sin_f32 is in ITCM).
       - __exp2f_data: shared by exp2f/expf/powf, none called before InitItcm
         (exp2f is in ITCM; expf/powf stay in QSPI). */
    .wavex_dtcm_rodata : ALIGN(4)
    {
        __wavex_dtcm_rodata_start__ = .;
        *(.rodata.sinTable_f32)
        *libm.a:libm_a-sf_exp2_data.o(.rodata)
        . = ALIGN(4);
        __wavex_dtcm_rodata_end__ = .;
    } > DTCMRAM AT > QSPIFLASH
    __wavex_dtcm_rodata_load__ = LOADADDR(.wavex_dtcm_rodata);
    /* The tables sit below .dtcmram_bss; both must stay under the stack floor
       (wavex_memory_sections.ld budgets .dtcmram_bss's size alone). */
    ASSERT(ADDR(.dtcmram_bss) + SIZEOF(.dtcmram_bss) <= ORIGIN(DTCMRAM) + 64K,
           "WaveX DTCM tables + .dtcmram_bss reach the 64 KiB stack reserve")

    /* Measured burst admission, event sorting and voice setup. Templates and
       header COMDAT bodies may ignore section attributes: select their emitted
       sections before the generic .text rule and verify the linked ELF.
       Every first use follows InitCallbackSram; startup libc stays in QSPI. */
    .wavex_callback_text : ALIGN(32)
    {
        __wavex_callback_start__ = .;
        *(.text._ZN5WaveX11AudioEngine12VoiceManager12TriggerBatchI*)
        *(.text._ZN5WaveX9Sequencer12NoteRecorder5Input*)
        *(.text._ZN5WaveX9Sequencer15PatternExchange7Process*)
        *(.text._ZN5WaveX11AudioEngine16RecordingSession7Monitor*)
        *(.text._ZN5WaveX11AudioEngine16RecordingSession7Process*)
        *(.text._ZN5WaveX11AudioEngine16RecordingSession8Commands*)
        *(.text._ZN5WaveX11AudioEngine19MixerControlHandoff11ApplyRecall*)
        *(.text._ZN5WaveX11AudioEngine19MixerControlHandoff7ApplyTo*)
        *(.text._ZN5WaveX11AudioEngineL9RecordArp*)
        *(.text._ZN5WaveX9Sequencer18SequencerTransport20CommitPendingPattern*)
        *(.text.*Arpeggiator4Next*)
        *(.text._ZSt*TriggerEvent*)
        *(.text.*VoiceFilter5Reset*)
        *(.text.*VoiceFilter7SetMode*)
        *(.text.*VoiceFilter9SetConfig*)
        *(.text.*8Envelope9SetParams*)
        /* DOC addition: source setup and optional playback math live in
           cacheable CPU SRAM to retain profiling ITCM headroom. */
        *(.text.*VoiceManager10InitSource*)
        *(.text.*VoiceManager11ReadClocked*)
        *(.text.*VoiceSampleState15SetDocIncrement*)
        *(.text.*VoiceSampleState17SetClockIncrement*)
        *(.text.*VoiceManager15TriggerChannels*)
        *(.text.*VoiceManager15VoicePitchScale*)
        *(.text.*Allocation5Ownereq*)
        *(.text.*Allocation9Admission*5Count*)
        *libgcc.a:_aeabi_uldivmod.o(.text)
        *libgcc.a:_fixunsdfdi.o(.text)
        *libgcc.a:_udivmoddi4.o(.text)
        /* Rare callback code (WAVEX_CALLBACK_SRAM_CODE_NAMED). Last, so
           adding to it leaves the measured code above at its address. */
        *(.wavex_d2_text*)
        . = ALIGN(32);
        __wavex_callback_end__ = .;
    } > RAM_D2 AT > QSPIFLASH
    __wavex_callback_load__ = LOADADDR(.wavex_callback_text);
    ASSERT(SIZEOF(.wavex_callback_text) > 0,
           "WaveX callback SRAM selection is empty: audit emitted sections")
    ASSERT(SIZEOF(.wavex_callback_text) <= 32K,
           "WaveX callback SRAM code exceeds its 32 KiB budget")

    /DISCARD/ : { *libgcc.a:_udivmoddi4.o(.ARM.exidx* .ARM.extab*) }
