#pragma once
#include "audio/dss1_playback.hpp"
#include <cstdint>

namespace WaveX::Audio::Playback {
// Persisted oscillator choices. Existing 0/1/2 sounds retain their meanings.
// DSS-1 takes one value per DAC resolution: Dss1 is 12-bit, then 10, 8, 7
// and 6 bits (Dss1Playback::Bits), so the resolution persists in the same
// byte and is chosen with the mode, at the next note.
constexpr uint8_t Interpolated = 0, Held = 1, MirageDoc32 = 2, Eii = 3, Dss1 = 4;
constexpr uint8_t Last = Dss1 + Dss1Playback::ResolutionCount - 1;
constexpr bool Valid(uint8_t mode) {
    return mode <= Last;
}
constexpr bool IsDss1(uint8_t mode) {
    return mode >= Dss1 && mode <= Last;
}
// The next mode family, entering DSS-1 at 12 bits and leaving it from any
// resolution.
constexpr uint8_t Next(uint8_t mode) {
    return mode < Dss1 ? mode + 1 : Interpolated;
}
// The next DSS-1 resolution, wrapping 6 bits back to 12; other modes enter
// DSS-1 at 12 bits.
constexpr uint8_t NextResolution(uint8_t mode) {
    return mode >= Dss1 && mode < Last ? mode + 1 : Dss1;
}
constexpr uint8_t Dss1Bits(uint8_t mode) {
    return IsDss1(mode) ? Dss1Playback::Bits(mode - Dss1) : 16;
}
// Modes that hold each DAC level for a period of their own sample clock and
// render every edge as a band-limited step.
constexpr bool Clocked(uint8_t mode) {
    return mode == MirageDoc32 || mode == Eii || IsDss1(mode);
}
// Callback cost of one render lane, in WAVEX_CLOCKED_VOICE_BUDGET units of
// 7,200 cycles per block (hardware_config.h); zero is unbudgeted. Measured
// 2026-12-19 at +7 semitones over the Held peak: 50,069 cycles per EII lane
// (7 units) and 27,164 per DSS-1 lane at its 64 kHz clamp (4 units).
constexpr uint8_t ClockedCost(uint8_t mode) {
    return mode == Eii ? 7 : IsDss1(mode) ? 4 : 0;
}
constexpr const char* Name(uint8_t mode) {
    constexpr const char* kDss1[Dss1Playback::ResolutionCount] = {
        "DSS-1 12-bit", "DSS-1 10-bit", "DSS-1 8-bit", "DSS-1 7-bit", "DSS-1 6-bit"};
    return IsDss1(mode)          ? kDss1[mode - Dss1]
           : mode == Eii         ? "EII"
           : mode == MirageDoc32 ? "Mirage DOC32"
           : mode == Held        ? "Held"
                                 : "Interpolated";
}
}  // namespace WaveX::Audio::Playback
