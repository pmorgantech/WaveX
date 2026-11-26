#pragma once
#include <cstdint>

namespace WaveX::AudioEngine {
// Outcome of a non-blocking Track stop for main-loop callers that retry
// (TrackStopGate): Pending asks again on a later pass, Refused changed nothing.
enum class StopState : uint8_t { Stopped, Pending, Refused };
}  // namespace WaveX::AudioEngine
