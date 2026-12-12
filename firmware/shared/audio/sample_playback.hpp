#pragma once
#include <cstdint>

namespace WaveX::Audio::Playback {
// Persisted oscillator choices. Existing 0/1/2 sounds retain their meanings.
constexpr uint8_t Interpolated = 0, Held = 1, MirageDoc32 = 2, Eii = 3;
constexpr uint8_t Last = Eii;
constexpr bool Valid(uint8_t mode) {
    return mode <= Last;
}
constexpr uint8_t Next(uint8_t mode) {
    return mode < Last ? mode + 1 : 0;
}
// Modes that hold each DAC level for a period of their own sample clock and
// render every edge as a band-limited step.
constexpr bool Clocked(uint8_t mode) {
    return mode == MirageDoc32 || mode == Eii;
}
constexpr const char* Name(uint8_t mode) {
    return mode == Eii           ? "EII"
           : mode == MirageDoc32 ? "Mirage DOC32"
           : mode == Held        ? "Held"
                                 : "Interpolated";
}
}  // namespace WaveX::Audio::Playback
