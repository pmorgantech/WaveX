#pragma once

#include <cstdint>

namespace WaveX::AudioDeadline {

// Whole-interrupt view of the SAI1 receive DMA event that runs the audio
// callback, from a link-time wrap of HAL_DMA_IRQHandler (audio_deadline.cpp).
// Unlike the callback's own DWT interval it includes HAL dispatch and
// libDaisy's int/float conversion, and it reads the DMA's own position, so it
// can tell a slow callback from a late one and see a block the codec missed.
// All builds; the interrupt owns the counters, the main loop reads them.
struct Stats {
    uint32_t events = 0;        // receive half/complete interrupts serviced
    uint32_t service_last = 0;  // cycles from wrapper entry to exit
    uint32_t service_max = 0;
    uint32_t service_ge90 = 0;  // events at or above 90% of the block budget
    uint32_t budget = 0;        // cycles per block
    // Frames the receive stream had already moved past its half boundary when
    // the wrapper started: interrupt entry latency, one frame resolution.
    uint32_t late_max = 0;
    // Frames the transmit stream still had to read before reaching the half
    // the callback just wrote, at wrapper exit: the true headroom in the
    // DMA's own clock. UINT32_MAX until one is measured.
    uint32_t slack_min = UINT32_MAX;
    uint32_t tx_inside = 0;     // transmit was already reading the half just written
    uint32_t missed = 0;        // the next receive event was already pending at exit
    uint32_t sai_underrun = 0;  // OVRUDR on the transmitting SAI1 block
    uint32_t sai_overrun = 0;   // OVRUDR on the receiving SAI1 block
    uint32_t sai_sync = 0;      // anticipated or late frame sync on either block
};

// Before audio starts. Sets the per-block budget the 90% count uses.
void Init(uint32_t core_hz, uint32_t sample_rate, uint32_t block_frames);
// Main loop. Snapshot copies with interrupts masked; Reset clears all but the
// budget.
Stats Snapshot();
void Reset();

}  // namespace WaveX::AudioDeadline
