#pragma once
// The Stage 6a bridge (docs/voice-preset-roadmap.md): a Track plays a Preset,
// never a Voice, but the Preset editor is Stage 6b. Until it lands the Voices
// page's "Assign to Track" builds the PresetOp that makes a one-ref Preset
// named after the Voice (type from the Voice's mode, full key and velocity
// range, unity gain) in the first free Preset slot and binds it to the chosen
// Track in the same command. Pure functions over the cached Track binding, so
// the exact wire commands are host-testable.
#include "spi_protocol/protocol.h"

namespace wavex_ui::PresetBridge {

// True when the cached binding names a Preset the Track plays now.
inline bool HasPreset(const WaveX::Protocol::TrackBindingMessage& binding) {
    return binding.preset_slot < 128 && binding.preset_id != 0;
}

// Gives `track` the Voice in Pool slot `voice_slot`. `current` is the Track's
// cached binding (null when unknown or empty): the command names the Preset the
// Track must still be playing and carries the confirmation the UI collected
// when that Preset is replaced.
inline WaveX::Protocol::PresetOpMessage AssignVoice(
    uint32_t request_id,
    uint8_t voice_slot,
    uint8_t track,
    const WaveX::Protocol::TrackBindingMessage* current) {
    using namespace WaveX::Protocol;
    PresetOpMessage m;
    m.request_id = request_id;
    m.op = PRESET_NEW;
    m.dest = PRESET_FIRST_FREE;
    m.voice = voice_slot;
    m.track = track;
    if (current && HasPreset(*current)) {
        m.track_id = current->preset_id;
        m.flags = PRESET_CONFIRM;
    }
    return m;
}

// Leaves `track` empty. False when the cached binding names no Preset.
inline bool UnassignTrack(uint32_t request_id,
                          uint8_t track,
                          const WaveX::Protocol::TrackBindingMessage& current,
                          WaveX::Protocol::PresetOpMessage* out) {
    using namespace WaveX::Protocol;
    if (!out || !HasPreset(current))
        return false;
    PresetOpMessage m;
    m.request_id = request_id;
    m.op = PRESET_UNASSIGN;
    m.slot = current.preset_slot;
    m.id = current.preset_id;
    m.revision = current.preset_revision;
    m.track = track;
    *out = m;
    return IsValidPresetOp(m);
}

}  // namespace wavex_ui::PresetBridge
