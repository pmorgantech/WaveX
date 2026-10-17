#pragma once

#include <cstddef>
#include <cstdint>

#ifndef WAVEX_RAW_DSP_ADDBACK
#define WAVEX_RAW_DSP_ADDBACK 0
#endif

namespace daisy {
class DaisySeed;
}

namespace WaveX::RawDspBench::Addback {
// Independent bits; telemetry needs TX, but never implicitly enables RX.
enum : uint32_t { Sequencer = 1, Controls = 2, Rx = 4, Tx = 8, Telemetry = 16, Sd = 32 };
struct Report {
    uint32_t version = 1, mask = WAVEX_RAW_DSP_ADDBACK, ready = 0, finished = 0;
    // Callback-owned until Freeze(), then immutable.
    uint32_t ticks = 0, events = 0, commands = 0, checksum = 0, meter_blocks = 0;
    // Foreground-owned. finished is published only after the final snapshot.
    uint32_t foreground_calls = 0, control_published = 0, control_drops = 0;
    uint32_t received = 0, rx_bytes = 0, rx_frames = 0, rx_overflows = 0;
    uint32_t rx_crc = 0, rx_sync = 0, rx_seq_drops = 0, rx_errors = 0, rx_restarts = 0;
    uint32_t tx_queued = 0, tx_rejected = 0, tx_completed = 0, tx_errors = 0;
    uint32_t sd_reads = 0, sd_bytes = 0, sd_errors = 0, sd_first_error = 0;
    uint32_t sd_max_cycles = 0, sd_speed = 0;
};

#if WAVEX_RAW_DSP_ADDBACK
bool Init(daisy::DaisySeed& hw);
void BeforeAudio();
void AfterAudio(const float* left, const float* right, size_t frames);
void Freeze();
void Pump();
#else
inline bool Init(daisy::DaisySeed&) {
    return true;
}
inline void BeforeAudio() {}
inline void AfterAudio(const float*, const float*, size_t) {}
inline void Freeze() {}
inline void Pump() {}
#endif
}  // namespace WaveX::RawDspBench::Addback
