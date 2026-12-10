#include "audio_deadline.hpp"

#include "memory_sections.h"
#include "stm32h7xx_hal.h"

extern "C" void __real_HAL_DMA_IRQHandler(DMA_HandleTypeDef* handle);

namespace WaveX::AudioDeadline {
namespace {
WAVEX_DTCM_DATA Stats s_stats;
WAVEX_DTCM_DATA uint32_t s_block_frames;

constexpr uint32_t kSaiErrors = SAI_xSR_OVRUDR | SAI_xSR_AFSDET | SAI_xSR_LFSDET;

// SAI1 block A and B run on DMA1 streams 0 and 1 (libDaisy sai.cpp); the
// one moving peripheral-to-memory is the receive stream whose half/complete
// events run the callback.
[[gnu::always_inline]] inline bool IsAudioReceive(const DMA_Stream_TypeDef* stream) {
    return (stream == DMA1_Stream0 || stream == DMA1_Stream1) && (stream->CR & DMA_SxCR_DIR) == 0;
}

[[gnu::always_inline]] inline void PollSai(SAI_Block_TypeDef* block) {
    const uint32_t sr = block->SR & kSaiErrors;
    if (!sr)
        return;
    block->CLRFR = sr;  // flag bits and clear bits share positions
    if (sr & SAI_xSR_OVRUDR)
        ++((block->CR1 & SAI_xCR1_MODE_0) ? s_stats.sai_overrun : s_stats.sai_underrun);
    if (sr & (SAI_xSR_AFSDET | SAI_xSR_LFSDET))
        ++s_stats.sai_sync;
}
}  // namespace

void Init(uint32_t core_hz, uint32_t sample_rate, uint32_t block_frames) {
    s_block_frames = block_frames;
    s_stats.slack_min = UINT32_MAX;
    s_stats.budget =
        sample_rate
            ? static_cast<uint32_t>(static_cast<uint64_t>(core_hz) * block_frames / sample_rate)
            : 0u;
}

Stats Snapshot() {
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    const Stats copy = s_stats;
    __set_PRIMASK(primask);
    return copy;
}

void Reset() {
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    const uint32_t budget = s_stats.budget;
    s_stats = Stats{};
    s_stats.budget = budget;
    s_stats.slack_min = UINT32_MAX;
    __set_PRIMASK(primask);
}

}  // namespace WaveX::AudioDeadline

// Every HAL_DMA_IRQHandler call passes through here (libDaisy's SAI and UART
// DMA vectors); all but the audio receive stream go straight to HAL. Placed
// last in ITCM (.wavex_itcm_tail) so the hot code before it keeps its
// addresses. Runs only after InitItcm, like the HAL handler it wraps.
extern "C" __attribute__((section(".wavex_itcm_tail"))) void __wrap_HAL_DMA_IRQHandler(
    DMA_HandleTypeDef* handle) {
    using namespace WaveX::AudioDeadline;
    auto* const rx = static_cast<DMA_Stream_TypeDef*>(handle->Instance);
    if (!IsAudioReceive(rx)) {
        __real_HAL_DMA_IRQHandler(handle);
        return;
    }
    const uint32_t start = DWT->CYCCNT;
    // HAL's ISR word for this stream (LISR or HISR) and its flag shift.
    const volatile uint32_t& isr = *reinterpret_cast<volatile uint32_t*>(handle->StreamBaseAddress);
    const uint32_t shift = handle->StreamIndex & 0x1Fu;
    const uint32_t half_flag = DMA_FLAG_HTIF0_4 << shift;
    const uint32_t full_flag = DMA_FLAG_TCIF0_4 << shift;
    const uint32_t events = isr & (half_flag | full_flag);
    const uint32_t rx_remaining = rx->NDTR;

    __real_HAL_DMA_IRQHandler(handle);

    const uint32_t pending = isr & (half_flag | full_flag);
    auto* const tx = rx == DMA1_Stream0 ? DMA1_Stream1 : DMA1_Stream0;
    const uint32_t tx_remaining = tx->NDTR;
    const uint32_t end = DWT->CYCCNT;
    if (!events)
        return;  // error-only interrupt: no callback ran

    auto& s = s_stats;
    const uint32_t service = end - start;
    ++s.events;
    s.service_last = service;
    s.service_max = service > s.service_max ? service : s.service_max;
    if (s.budget && static_cast<uint64_t>(service) * 10u >= static_cast<uint64_t>(s.budget) * 9u)
        ++s.service_ge90;
    // Both flags at entry: HAL ran two callbacks in this one interrupt, so the
    // first was a whole block late.
    if (pending || events == (half_flag | full_flag))
        ++s.missed;

    const auto* sai = static_cast<const SAI_HandleTypeDef*>(handle->Parent);
    const uint32_t items = sai ? sai->XferSize : 0u;  // whole circular buffer
    const uint32_t half = items / 2u;
    const uint32_t per_frame = s_block_frames ? half / s_block_frames : 0u;
    if (half && per_frame && rx_remaining <= items && tx_remaining <= items) {
        // Complete: the second half just filled, the boundary is the wrap.
        const uint32_t boundary = (events & full_flag) ? 0u : half;
        const uint32_t rx_pos = (items - rx_remaining) % items;
        const uint32_t late = (rx_pos + items - boundary) % items / per_frame;
        s.late_max = late > s.late_max ? late : s.late_max;
        // The callback wrote the half the receive stream just filled.
        const uint32_t written = (events & full_flag) ? half : 0u;
        const uint32_t tx_pos = (items - tx_remaining) % items;
        const uint32_t ahead = (written + items - tx_pos) % items;
        if (ahead == 0u || ahead > half) {
            ++s.tx_inside;
        } else {
            const uint32_t slack = ahead / per_frame;
            s.slack_min = slack < s.slack_min ? slack : s.slack_min;
        }
    }
    PollSai(SAI1_Block_A);
    PollSai(SAI1_Block_B);
}
