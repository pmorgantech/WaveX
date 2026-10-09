#pragma once
// Test helpers for the Voice/Preset model (Stage 6a): tests that used to bind a
// Voice straight to a Track go through a one-ref Preset instead.
#include "audio/sequencer_voice_map.hpp"
#include "audio/voice.hpp"

namespace WaveX::AudioEngine::TestSupport {
// Resolves Voice Pool slot 0 to `voice` and every other slot to nothing.
inline SequencerVoiceMap::VoiceSource SingleVoice(const Voice& voice) {
    return {&voice, [](const void* context, uint8_t slot) -> const Voice* {
                return slot == 0 ? static_cast<const Voice*>(context) : nullptr;
            }};
}
// Prepares `track` as a one-ref Preset over `voice` (full range, unity gain,
// type from the Voice's mode): the interim bridge's Preset shape.
inline bool PrepareOneRef(SequencerVoiceMap& map,
                          uint8_t track,
                          const Voice& voice,
                          const SampleResolver& resolver,
                          const Arp::Config& arp = {},
                          const Allocation::Override& allocation = {}) {
    Preset preset;
    FillOneRefPreset(preset, voice, 0);
    return map.PrepareTrack(track, &preset, SingleVoice(voice), resolver, arp, allocation);
}
}  // namespace WaveX::AudioEngine::TestSupport
