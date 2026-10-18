#pragma once
#include "audio/preset_pool.hpp"
#include "audio/voice.hpp"

namespace WaveX::AudioEngine {
// Foreground identity boundary. Selection and Use both check the working
// copies, including unsaved revisions. Constructing the edit changes nothing;
// PresetSession remains the only writer and checks identity again at commit.
inline bool PrepareVoicePreviewUse(const Protocol::VoicePreviewOpMessage& selected,
                                   const VoicePool* voices,
                                   const PresetPool* presets,
                                   uint32_t request_id,
                                   Protocol::PresetEditOpMessage& edit) {
    if (!voices || !presets || !request_id || selected.voice >= VoicePool::kCapacity ||
        selected.preset >= PresetPool::kCapacity || selected.index >= kMaxPresetRefs)
        return false;
    const auto& voice = voices->At(selected.voice);
    const auto& preset = presets->At(selected.preset);
    if (!selected.voice_id || !selected.preset_id || voice.id != selected.voice_id ||
        voice.revision != selected.voice_revision || preset.id != selected.preset_id ||
        preset.revision != selected.preset_revision || selected.index > preset.preset.count)
        return false;
    Protocol::PresetEditOpMessage candidate;
    candidate.request_id = request_id;
    candidate.op = Protocol::PRESET_EDIT_SET_REF;
    candidate.slot = selected.preset;
    candidate.id = selected.preset_id;
    candidate.revision = selected.preset_revision;
    candidate.index = selected.index;
    if (candidate.index < preset.preset.count)
        candidate.ref = Protocol::ToWire(preset.preset.refs[candidate.index]);
    candidate.ref.voice = selected.voice;
    edit = candidate;
    return true;
}
}  // namespace WaveX::AudioEngine
