#pragma once
#include <cstdint>

namespace WaveX::Audio::Dss1Playback {
// Korg DSS-1 playback (hardware research 2026-12-11, service manual pp. 32-41):
// each of the 16 oscillators runs its own sample clock, 64 Hz to 64 kHz, from
// a 32 MHz master through 82C53 timers and a gate-array predivider. The
// predivider's law is unknown: modelled as 32 MHz over one integer divisor,
// an assumption. One sample is fetched per period and held by the
// sample-and-holds after the time-shared 12-bit DAC. There is no
// reconstruction filter; the per-voice NJM2069 VCF (12 or 24 dB/oct) is the
// only smoothing, for which the Voice's SVF and Ladder filters stand in.
constexpr uint32_t ClockHz = 32000000;
constexpr uint32_t MinDivisor = 500;     // 64 kHz
constexpr uint32_t MaxDivisor = 500000;  // 64 Hz
constexpr uint32_t BootDivisor = 667;    // 47,976 Hz, near a 48 kHz root

// DAC resolution, a per-program playback parameter: the HC08 gates the low
// DAC bits to zero, which truncates rather than rounds. The sample's number
// format is unknown, so two's complement is assumed: truncation floors, a
// bias of half the dropped step toward negative.
constexpr uint8_t ResolutionCount = 5;
// 12, 10, 8, 7, 6 bits. Arithmetic, not a table: note start runs in the
// audio callback and must not read QSPI-resident constants.
constexpr uint8_t Bits(uint8_t index) {
    return index == 0 ? 12 : index == 1 ? 10 : static_cast<uint8_t>(10 - index);
}
constexpr int16_t Mask(uint8_t bits) {
    return static_cast<int16_t>(~((1u << (16 - bits)) - 1u));
}
}  // namespace WaveX::Audio::Dss1Playback
