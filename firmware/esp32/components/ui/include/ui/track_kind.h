#pragma once

#include "inter_mcu.h"
#include "spi_protocol/protocol.h"

#include <cstdint>

namespace wavex_ui {

/// The single place the UI decides how a Track's pattern row is shown: a
/// kit Track (its bound Voice is a kit, VoiceMode::Drum on the backend) gets
/// the pads x steps grid, every other Track the note-lane view. The mode rides
/// MSG_TRACK_BINDING. Voice/Preset roadmap Stage 6 moves this decision to the
/// bound Preset's type; callers do not change.
inline bool trackIsKit(uint8_t track) {
    WaveX::Protocol::TrackBindingMessage binding;
    return inter_mcu_get_track_binding(track, &binding) &&
           binding.state == WaveX::Protocol::TRACK_BINDING_PATCH &&
           binding.mode == WaveX::Protocol::POOL_MODE_KIT;
}

}  // namespace wavex_ui
