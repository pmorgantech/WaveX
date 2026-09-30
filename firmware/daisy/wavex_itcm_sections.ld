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
        *(.text.*VoiceManager7ReadDoc*)
        *(.text.*VoiceSampleState15SetDocIncrement*)
        *(.text.*VoiceManager15TriggerChannels*)
        *(.text.*VoiceManager15VoicePitchScale*)
        *(.text.*Allocation5Ownereq*)
        *(.text.*Allocation9Admission*5Count*)
        *libgcc.a:_aeabi_uldivmod.o(.text)
        *libgcc.a:_fixunsdfdi.o(.text)
        *libgcc.a:_udivmoddi4.o(.text)
        . = ALIGN(32);
        __wavex_callback_end__ = .;
    } > RAM_D2 AT > QSPIFLASH
    __wavex_callback_load__ = LOADADDR(.wavex_callback_text);
    ASSERT(SIZEOF(.wavex_callback_text) > 0,
           "WaveX callback SRAM selection is empty: audit emitted sections")
    ASSERT(SIZEOF(.wavex_callback_text) <= 32K,
           "WaveX callback SRAM code exceeds its 32 KiB budget")

    /DISCARD/ : { *libgcc.a:_udivmoddi4.o(.ARM.exidx* .ARM.extab*) }
