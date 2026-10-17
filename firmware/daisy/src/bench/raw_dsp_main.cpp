// Separate entry point with strict raw isolation by default. Explicit add-back
// bits enable only the selected component workloads; no production AudioEngine
// singleton, USB console or CV peripherals are linked.
#include "daisy_seed.h"
#include "memory_sections.h"
#include "stm32h7xx_hal.h"

#include "bench/raw_dsp_addback.hpp"
#include "bench/raw_dsp_workload.hpp"

#if WAVEX_RAW_DSP_OUTPUT_PROBE
#include "profiling/output_probe.hpp"
#endif

using namespace WaveX::RawDspBench;

namespace {
daisy::DaisySeed hw;
Workload workload WAVEX_DTCM_DATA;
Tables tables DSY_SDRAM_BSS;
#if WAVEX_RAW_DSP_OUTPUT_PROBE
WaveX::Profiling::OutputProbe output_probe WAVEX_DTCM_DATA;
#endif
uint32_t callback_serial = 0, callback_cycles = 0, callback_exit = 0;
uint32_t shape_errors = 0;
constexpr uint64_t kCaptureFrames = uint64_t{WAVEX_RAW_DSP_SECONDS} * kSampleRate;
}  // namespace

// Stable ELF symbols for scripts/raw_dsp_report.py, read only AFTER capture
// freezes automatically. DTCM avoids stale debugger reads through D-cache.
extern "C" {
Report wavex_raw_dsp_report WAVEX_DTCM_DATA;
uint32_t wavex_raw_dsp_dma_errors WAVEX_DTCM_DATA;
uint32_t wavex_raw_dsp_sai_errors WAVEX_DTCM_DATA;
void __real_HAL_DMA_IRQHandler(DMA_HandleTypeDef* handle);
// System::Init always calls this hook. The production-owned UART driver and
// libDaisy's UART scheduler are both absent; no peripheral is initialized.
#if !(WAVEX_RAW_DSP_ADDBACK & 12)
void dsy_uart_global_init() {}
#endif
}

#if WAVEX_RAW_DSP_DETAIL
namespace WaveX::RawDspBench {
std::array<uint32_t, kStages> stage_cycles WAVEX_DTCM_DATA;
}
#endif

namespace {
void AudioCallback(daisy::AudioHandle::InputBuffer,
                   daisy::AudioHandle::OutputBuffer out,
                   size_t frames) {
    const uint32_t start = DWT->CYCCNT;
#if WAVEX_RAW_DSP_DETAIL
    stage_cycles.fill(0);
#endif
    if (frames != WAVEX_RAW_DSP_BLOCK_SIZE)
        ++shape_errors;
    Addback::BeforeAudio();
    workload.Process(out[0], out[1], frames);
    Addback::AfterAudio(out[0], out[1], frames);
#if WAVEX_RAW_DSP_OUTPUT_PROBE
    // Separate continuity image: render the full stereo workload first, then
    // replace only the left output. Include probe work in callback timing.
    output_probe.Process(out[0], frames);
#endif
    ++callback_serial;
    callback_cycles = DWT->CYCCNT - start;
    callback_exit = DWT->CYCCNT;
}
}  // namespace

// HAL is a separate archive, so --wrap intercepts the driver's external call
// without editing libDaisy. The interval includes input conversion, DSP and
// final float-to-SAI conversion, unlike the application callback alone.
extern "C" WAVEX_ITCM_CODE void __wrap_HAL_DMA_IRQHandler(DMA_HandleTypeDef* handle) {
    // UART DMA can be preempted by audio. Never attribute that nested audio
    // callback to a second, non-audio DMA handler.
    if (handle->Instance != DMA1_Stream0 && handle->Instance != DMA1_Stream1) {
        __real_HAL_DMA_IRQHandler(handle);
        return;
    }
    const uint32_t start = DWT->CYCCNT;
    const uint32_t before = callback_serial;
    __real_HAL_DMA_IRQHandler(handle);
    const uint32_t end = DWT->CYCCNT;
    auto& report = wavex_raw_dsp_report;
    if (before == callback_serial || report.frozen)
        return;  // TX-only DMA interrupts have no application callback.
    const uint32_t elapsed = end - start;
    const bool peak = elapsed > report.dma_service.max;
    report.callback.Record(callback_cycles, report.budget);
    report.dma_service.Record(elapsed, report.budget);
    // Includes the short driver return after conversion. Never label this as
    // just floating-point conversion or event-to-IRQ entry latency.
    report.output_conversion.Record(end - callback_exit);
    report.rendered_frames = workload.Frames();
    report.control_ticks = workload.ControlTicks();
    report.envelope_retriggers = workload.EnvelopeRetriggers();
    report.callback_shape_errors = shape_errors + (callback_serial - before != 1);
#if WAVEX_RAW_DSP_DETAIL
    for (size_t i = 0; i < kStages; ++i) {
        report.stages[i].Record(stage_cycles[i]);
        if (peak)
            report.peak_stages[i] = stage_cycles[i];
    }
#else
    (void)peak;
#endif
    if (report.rendered_frames >= kCaptureFrames) {
        report.frozen = 1;
        Addback::Freeze();
    }
    const uint32_t accounted = DWT->CYCCNT;
    report.accounting_max = std::max(report.accounting_max, accounted - end);
    report.service_with_accounting_max =
        std::max(report.service_with_accounting_max, accounted - start);
}

// DMA transfer faults are real hardware events. They do not count stale audio
// replayed by otherwise functioning circular DMA; that requires an output capture.
extern "C" void HAL_SAI_ErrorCallback(SAI_HandleTypeDef* handle) {
    if (wavex_raw_dsp_report.frozen)
        return;
    ++wavex_raw_dsp_sai_errors;
    if (handle->ErrorCode & HAL_SAI_ERROR_DMA)
        ++wavex_raw_dsp_dma_errors;
}

int main() {
    WaveX::MemorySections::InitStackWatermark();
    hw.Configure();
    hw.Init(true);
    WaveX::MemorySections::InitDtcmBss();
    WaveX::MemorySections::InitItcm();
    WaveX::MemorySections::InitCallbackSram();
    wavex_raw_dsp_report = Report{};
    auto& report = wavex_raw_dsp_report;
    report.core_hz = SystemCoreClock;
    report.block_size = WAVEX_RAW_DSP_BLOCK_SIZE;
    report.control_hz = WAVEX_RAW_DSP_CONTROL_HZ;
    report.budget =
        static_cast<uint32_t>(uint64_t{SystemCoreClock} * report.block_size / kSampleRate);
    report.scenario = WAVEX_RAW_DSP_CASE;
    report.topology = WAVEX_RAW_DSP_FILTER;
    report.detail = WAVEX_RAW_DSP_DETAIL;
    report.output_probe = WAVEX_RAW_DSP_OUTPUT_PROBE;
    report.oscillators = WAVEX_RAW_DSP_CASE == 1 ? 1 : 2;
    report.capture_frames = kCaptureFrames;
    // Seed::Init initializes SDRAM; explicitly check availability before using
    // our NOLOAD table storage, just as the normal application does.
    if (hw.sdram_handle.Init() != SdramHandle::Result::OK) {
        report.ready = 2;
        while (true) {
        }
    }
    tables.Init();
    if (!workload.Init(tables,
                       static_cast<Scenario>(WAVEX_RAW_DSP_CASE),
                       static_cast<WaveX::AudioEngine::FilterTopology>(WAVEX_RAW_DSP_FILTER))) {
        report.ready = 3;
        while (true) {
        }
    }
    if (!Addback::Init(hw)) {
        report.ready = 4;
        while (true) {
        }
    }
    hw.SetAudioBlockSize(WAVEX_RAW_DSP_BLOCK_SIZE);
#if WAVEX_RAW_DSP_OUTPUT_PROBE
    output_probe.Init();
#endif
    hw.SetAudioSampleRate(daisy::SaiHandle::Config::SampleRate::SAI_48KHZ);
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    __DSB();
    __ISB();
    HAL_NVIC_SetPriority(DMA1_Stream0_IRQn, 5, 0);
    HAL_NVIC_SetPriority(DMA1_Stream1_IRQn, 5, 0);
    report.ready = 1;
    hw.StartAudio(AudioCallback);
    // Busy idle avoids changing core sleep/DWT behavior relative to production.
    // Only the selected add-back components run; reports remain SWD-only.
    while (true) {
        Addback::Pump();
    }
}
