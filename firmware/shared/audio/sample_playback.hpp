#pragma once
#include <cstdint>

namespace WaveX::Audio::Playback {
// Persisted oscillator choices. Existing 0/1 sounds retain their meanings.
constexpr uint8_t Interpolated = 0, Held = 1, MirageDoc32 = 2;
constexpr bool Valid(uint8_t mode) {
    return mode <= MirageDoc32;
}
constexpr uint8_t Next(uint8_t mode) {
    return mode < MirageDoc32 ? mode + 1 : 0;
}
constexpr const char* Name(uint8_t mode) {
    return mode == MirageDoc32 ? "Mirage DOC32" : mode == Held ? "Held" : "Interpolated";
}
}  // namespace WaveX::Audio::Playback
