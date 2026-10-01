# Daisy / STM32H750 Real-Time Audio Coding Guide

Use this guide when designing or reviewing C++ code for Daisy Seed, STM32H750, libDaisy, CMSIS, and CMSIS-DSP.

The primary design goals are deterministic audio execution, correct DMA/cache behavior, bounded memory use, and predictable interrupt latency.

This guide incorporates the supplied `daisy_h750_embedded_notes-1.md` and the
shared real-time lessons referenced by `esp32p4_embedded_notes.md`. Use the
[ESP32-P4 guide](esp32p4_coding_guide.md#15-shared-real-time-lessons-and-the-frontend-boundary)
for their frontend application. Memory layouts and accepted placement decisions
remain in [architecture §§7–8](architecture.md#7-dma-cache-and-timing-rules-normative).

## 1. Real-time audio is the highest-priority workload

Treat the libDaisy audio callback as a hard real-time interrupt handler.

The callback must complete within:

    deadline = block_size / sample_rate

At 48 kHz:
- 4 samples = 83.3 us
- 8 samples = 166.7 us
- 16 samples = 333.3 us
- 48 samples = 1 ms

Missing this deadline produces audio underruns/glitches.

Inside the audio callback DO NOT:
- allocate or free memory
- grow STL containers
- access FATFS, SD card, QSPI flash, or filesystems
- print or log
- wait on a mutex, semaphore, queue, DMA operation, or task
- call blocking peripheral APIs
- perform unpredictable searches or data-structure traversal
- construct/destruct complicated objects
- initialize DSP objects
- perform cache maintenance over large arbitrary regions

The callback should primarily:
1. consume already-prepared control/state data
2. process fixed-size audio blocks
3. update small deterministic state machines
4. write output samples

Move everything else outside the callback.

These restrictions apply transitively: inspect helpers, library calls,
constructors/destructors and error paths as well as the callback body. A
spinlock, retry-until-success loop, large clear/copy or repeated queue drain can
miss the deadline without using a blocking API. Bound work by admitted voices,
frames and events; bounded linear block processing is valid. Budget control
work per block while preserving sample-offset events and release/Stop behavior.
Define overflow/coalescing and deferred-work policies; the callback never waits
for a producer or catches up by stalling DMA.

libDaisy explicitly describes the audio callback as interrupt-context code with a deadline determined by sample rate and block size.

## 2. Understand STM32H750 memory before placing buffers

The STM32H750 is not a flat-memory machine.

Important regions include:

### DTCM

DTCM is directly connected to the Cortex-M7.

Use it for:
- hot DSP state
- envelopes
- oscillator state
- filter state
- small lookup/state structures
- frequently accessed non-DMA scratch buffers

Advantages:
- deterministic CPU access
- no D-cache involvement
- very low latency

Important: normal DMA1/DMA2 cannot access DTCM.

Do NOT put DMA1/DMA2 buffers in DTCM.

MDMA can reach TCM; that does not make TCM valid for SAI's DMA1/DMA2. Check the
actual bus master and linked buffer address, including driver-owned buffers.
Do not infer placement from a variable being global or from a generic Daisy
linker example. WaveX's static DTCM limit reserves stack space; the chip's
128 KiB DTCM is not an entirely available voice-state budget.

#### DTCM objects get NO static initialization

WaveX places DTCM statics in `.dtcmram_bss` (`WAVEX_DTCM_DATA`). That section is
`(NOLOAD)` and nothing runs constructors for it, so **a default member
initializer written on a DTCM-resident type never executes.** `MemorySections::
InitDtcmBss()` zeroes the section, which makes the state deterministic — but
zero is not the same as correct.

The rule: **every non-zero default on a DTCM-resident object must be assigned at
runtime**, either in that object's `Init()` or in the explicit block in
`AudioEngine::Init()`. An initializer at the member is documentation, not
behaviour.

This has caused silent-audio bugs twice:

- `VoiceLiveParams` zeroed meant `filter_cutoff_hz == 0` (filter shut) and
  `sustain_level == 0`, and `OnNoteOn` copied both into every voice.
- `VoiceManager::live_pitch_scale_` was added with `= 1.0f` but no line in
  `Init()`, so it was 0, `increment = base_increment * 0`, and every voice froze
  on one sample.

Note the second case defeated the obvious guard: "the object has an `Init()`, so
it is covered" is only true if that `Init()` assigns *every* such member — the
one there set only `sample_rate_`. Adding a member to a class that already has
an `Init()` is exactly when this is easiest to miss.

`VoiceManagerLiveParamsTest.InitEstablishesDefaultsFromZeroedMemory` pins the
invariant on the host by zeroing the object before `Init()`; copy that pattern
for other DTCM-resident types rather than relying on a bench check.

libDaisy provides:

    DTCM_MEM_SECTION

for this purpose.

### SRAM1/SRAM2/SRAM3

These are appropriate for peripheral DMA buffers.

libDaisy provides:

    DMA_BUFFER_MEM_SECTION

which currently maps DMA buffers into SRAM1 and is specifically intended for cacheless DMA-safe storage.

Use this instead of inventing arbitrary placement whenever possible.

libDaisy itself uses this mechanism for ADC DMA buffers.

### AXI SRAM / external SDRAM

Use larger memory for:
- sample storage
- waveform data
- large delay lines
- large working sets

These memories are reached through the bus/cache architecture rather than the Cortex-M7 TCM ports.

If CPU and DMA both touch the same cacheable region, explicit cache coherency may be required.

The H750 has distinct D1, D2, and D3 bus domains. DMA1/DMA2 reside in D2; MDMA, SDMMC1 and some high-bandwidth masters reside in D1; BDMA resides in D3. DMA reachability and bus placement therefore matter.

Keep the active DSP working set compact and place cold state separately.
Traverse external PCM/delay data sequentially or in bounded batches; account
for pitch, interpolation and loop boundaries. A staging copy costs bandwidth
and scarce internal RAM too: do not require a new per-voice PCM cache without
before/after evidence. Retain the measured decisions in
[callback optimization notes](callback-optimization-notes.md) and the
[Daisy qualification backlog](roadmap.md#daisy-allocation-and-real-time-efficiency-audit--2026-10-01).
For SD/FatFs, trace the actual DMA payload and staging buffer; a CPU-only file
object does not automatically need DMA placement. WaveX stages SDMMC transfers
in aligned AXI SRAM as specified in architecture §7.1.

### ITCM and executable placement

QSPI instruction-cache misses can add callback jitter. Inspect the linked ELF
and map for measured hot render/filter/interpolation functions and their called
helpers/tables before proposing ITCM or CPU D2 placement. Verify copy-before-use,
cache/barrier initialization, early-boot callers and section capacity in normal
and diagnostic images. An attribute alone is not proof of placement; moving the
entire callback graph to ITCM is not a blanket requirement. Preserve the accepted
placement and startup rules in architecture §7.1.

## 3. Cache coherency and DMA are separate from C++ synchronization

Cortex-M7 has 32-byte L1 cache lines.

CPU writes can remain dirty in D-cache while DMA reads stale RAM.

DMA writes can update RAM while the CPU continues reading stale cached data.

Atomics, `volatile`, mutexes and memory fences DO NOT fix this.

For cacheable DMA buffers:

### CPU -> DMA

Before DMA reads CPU-produced data:

    SCB_CleanDCache_by_Addr(...)

Then ensure ordering before starting the DMA transaction when required.

### DMA -> CPU

After DMA completes and before CPU consumes DMA-written data:

    SCB_InvalidateDCache_by_Addr(...)

Before handing a cacheable RX buffer to DMA, also ensure no dirty CPU line can
later evict over the incoming data. For dedicated, fully overwritten RX lines,
invalidate before starting reception and again after completion; preserve any
required old bytes before the handoff. Do not access the buffer during DMA and
do not clean stale CPU data over a completed RX transfer. Audit both directions
and each independently owned ping-pong half, including padded extents; aligning
only the start of a combined allocation is insufficient.

Buffers and ranges should be aligned to complete 32-byte cache lines.

Never casually invalidate an unaligned cache region: unrelated dirty data sharing the first or last cache line can be destroyed.

Prefer one of these designs, in order:

1. use libDaisy's non-cacheable `DMA_BUFFER_MEM_SECTION`
2. dedicate complete cache-line-aligned buffers to DMA
3. perform explicit clean/invalidate operations
4. create MPU non-cacheable regions only where architectural reasons justify them

Do not disable D-cache globally to make DMA bugs disappear.

AN4839 defines the Cortex-M7's 32-byte cache lines and CMSIS clean/invalidate operations.

## 4. Buffer ownership must be explicit

Every DMA buffer must have an identifiable owner.

Prefer double buffering:

    CPU owns buffer A
    DMA owns buffer B

then exchange ownership.

Never allow CPU and DMA to modify the same buffer concurrently.

Useful states include:

    FREE
    CPU_FILLING
    READY_FOR_DMA
    DMA_ACTIVE
    READY_FOR_CPU

Represent ownership directly rather than relying on timing assumptions.

For audio/sample streaming, prefer fixed-size rings of buffers over a continuously malloc/free model.

## 5. C++ rules for real-time embedded code

Prefer compile-time structure.

Use:
- `constexpr`
- templates for fixed configuration
- `std::array`
- pointer/count views or existing C++17-compatible view types
- `std::optional`
- strongly typed `enum class`
- trivially copyable command/state structures
- RAII for peripheral/resource ownership
- fixed-capacity custom containers where necessary

Prefer:

    std::array<Voice, 8>

over:

    std::vector<Voice>

when the maximum is known.

Templates and `constexpr` should move work to compile time without causing unreasonable code-size expansion.

### Heap policy

Preallocate callback/ISR state and scratch before audio starts; voice stealing
reuses an existing slot. Allocation and deallocation are forbidden throughout
the audio/ISR call graph. Ordinary foreground sample loading, offline rendering
and document work may allocate from their owned arenas/heap while audio runs,
provided failure is handled and publication/retirement keeps callback-visible
addresses alive and stable. Do not turn this into a blanket ban after
`StartAudio`. Prefer fixed pools for bounded latency-sensitive workflows.

Be suspicious of:
- `std::vector`
- `std::string`
- `std::function`
- associative containers
- shared ownership
- libraries hiding allocation internally

### RAII

RAII is desirable for ownership and cleanup.

However, destructors executed in real-time context must themselves be bounded and nonblocking.

Avoid architectures dependent on complicated destruction during active audio processing.

## 6. ISR communication

Do not use `volatile` as a synchronization primitive.

`volatile` is appropriate for hardware registers and certain externally modified objects. It does not provide atomicity or inter-thread ordering.

For tiny shared state use:

    std::atomic<uint32_t>
    std::atomic<bool>

Prefer acquire/release semantics when passing ownership or publishing data.

For ISR -> foreground/task communication, prefer:
- atomic flags/counters
- fixed-capacity SPSC queues
- ring buffers
- deferred processing

A typical SPSC ring should have:
- one producer only
- one consumer only
- fixed storage
- atomic read/write indices
- no locks
- no allocation

Use `static_assert(std::atomic<uint32_t>::is_always_lock_free)` where a lock-free implementation is required.

Publish complete prepared commands/snapshots, not a shared mutable preset.
Identify the producer and consumer before selecting SPSC; multiple producers
need serialization outside the callback or a suitable existing bounded handoff.
Define buffer acknowledgement/reclamation and queue-full behavior. A lock-free
primitive with unbounded retries is not enough for a hard deadline.

C++ memory ordering controls CPU-visible ordering. It does not substitute for M7 D-cache maintenance when DMA is involved.

## 7. State machines over blocking workflows

Peripheral and storage operations should generally be modeled as state machines.

Prefer:

    IDLE -> START_READ -> WAIT_DMA -> COMPLETE -> READY

over:

    start_operation();
    while (!done) {}
    process_result();

Audio code should never wait for another subsystem.

SD/sample streaming should maintain sufficient read-ahead buffering that temporary storage latency does not enter the audio deadline.

## 8. CMSIS-DSP policy

Prefer CMSIS-DSP primitives where they provide a tested and optimized equivalent of custom DSP loops.

STM32H750 supports hardware single- and double-precision floating point;
it is not a single-precision-only target. The current build uses
`-mcpu=cortex-m7 -mthumb -mfloat-abi=hard -mfpu=fpv5-d16`, and generated code
includes double-precision instructions such as `vdiv.f64`.
[ST's H750 specification](https://www.st.com/en/microcontrollers-microprocessors/stm32h750-value-line.html)
confirms the double-precision FPU.

Prefer `float32_t` / `float` where it matches existing CMSIS-DSP kernels and
keeps state compact. Preserve existing fixed-point paths unless measurement
justifies changing them. Do not justify an optimization by assuming `double`
is software-emulated; inspect the generated instructions and measure the
actual operation. `powf` in this build is a linked library routine even though
its arithmetic uses the FPU.

Initialize CMSIS-DSP structures outside the audio callback.

Keep persistent filter/FFT/state buffers allocated permanently.

For performance builds, CMSIS-DSP currently recommends:

    -O3 -ffast-math

and explicitly recommends against `-fno-builtin` / `-ffreestanding` for performance-sensitive builds.

Ensure the build actually targets and enables the Cortex-M7 FPU rather than silently using software floating point.

For FFTs, prefer size-specific initialization such as:

    arm_rfft_fast_init_1024_f32()

instead of a generic initializer where the FFT size is known at compile time. This allows unused tables/code to be removed by the linker.

Place very hot non-DMA DSP state in DTCM where measurements justify it.

Expose rendering as a block or sample-offset slice with a pointer and count;
keep per-sample loops inside the DSP module. Prepare coefficients at the
appropriate control/slice boundary and slew audible parameter changes without
collapsing sample-accurate modulation or events into a once-per-block update.
Avoid per-sample virtual dispatch; select a renderer once per block/slice when
useful. Compiler no-alias annotations require a proven non-overlap contract;
in-place processing must remain valid where supported. Sample format is also a
memory-bandwidth decision: preserve compact q15 paths unless measured audio
quality and timing justify conversion.

The audio engine hides sample representation, voice allocation and placement;
output backends own codec/peripheral details. Review boundaries for decisions
they hide, not setter count or function length alone.

CMSIS-DSP explicitly recommends optimized compilation, fast memory, enabled cache, and DTCM for performance-sensitive data.

## 9. FreeRTOS, if used

Do not turn the audio callback into a normal RTOS task merely because FreeRTOS is available.

Keep the actual audio servicing in the libDaisy/SAI DMA interrupt path.

Use tasks for:
- SD-card streaming
- file management
- user-interface processing
- background sample preparation
- MIDI parsing where latency permits
- control-plane communication

ISR/task handoffs should be short and bounded.

Never take a normal mutex from the audio ISR.

## 10. Profiling is mandatory for performance claims

Do not optimize based solely on intuition.

Measure:
- worst-case audio callback cycles
- average callback cycles
- maximum callback duration
- DMA completion latency
- SD read latency distribution
- sample-buffer low-water marks
- queue overruns
- underruns

Useful techniques:
- toggle a GPIO/test point around the audio callback and measure with a scope/logic analyzer
- use Cortex-M7 DWT cycle counter for fine-grained timing
- maintain high-water/worst-case counters
- benchmark Release builds

Do not log continuously from the audio callback to measure performance; the measurement mechanism must not become the performance problem.

Average utilization does not establish headroom. Include burst admission,
cache/SDRAM stalls and interrupt interference in worst-case measurements, and
count late blocks/underruns without blocking DMA. Measure on the identified
normal QSPI image and workload; SRAM debug timings are not equivalent. End-to-end
audio latency includes codec delay and DMA buffering as well as block duration;
measure physical round trip separately. Preserve the existing capacity thresholds
and full-soak gate in [performance monitoring](performance_monitoring.md).

## 11. Code-review checklist

Before accepting real-time Daisy code, verify:

- No allocation occurs in audio/ISR context.
- No blocking operation occurs in audio/ISR context.
- No filesystem or logging occurs there.
- Audio processing has a measurable worst-case runtime below its deadline with margin.
- DMA buffers are in memory accessible by the selected DMA controller.
- DTCM is not accidentally used for DMA1/DMA2.
- DMA/cache ownership is explicit.
- Cacheable DMA buffers are cache-line aligned.
- Correct clean/invalidate operations surround CPU/DMA ownership transitions.
- Atomics or another legitimate synchronization mechanism protect shared CPU state.
- `volatile` is not being misused as synchronization.
- Queues/rings are bounded.
- DSP objects and buffers are initialized before audio starts.
- CMSIS-DSP routines are used where appropriate.
- Performance-sensitive changes include measurements.
- Failure modes produce silence/drop data/recover rather than blocking the audio path.
- Transitive helpers, bulk work and queue draining have explicit worst-case bounds.
- Linked code/data placement, startup copies and stack/heap reserves are verified.
- RX pre-handoff safety and post-completion invalidation cover whole owned lines.
- Block/slice boundaries retain event timing, smoothing and stable snapshot lifetimes.
- Average load, host tests and short screens are not presented as capacity or latency acceptance.

## Related sources

- [Architecture §§7–8](architecture.md#7-dma-cache-and-timing-rules-normative) and
  [hardware validation](hardware-validation.md) own WaveX placement and bench gates.
- [ST: DMA is not working on STM32H7 devices](https://community.st.com/stm32-mcus-60/dma-is-not-working-on-stm32h7-devices-97/index2.html)
  covers bus reachability and cache handoffs; consult ST AN4839/AN4891 and RM0433
  for the selected controller rather than copying another STM32's memory map.
- [Bencina: Real-time audio programming 101](https://www.rossbencina.com/code/real-time-audio-programming-101-time-waits-for-nothing)
  motivates deadline discipline. Host paging/OS details are not H750 mechanisms.
