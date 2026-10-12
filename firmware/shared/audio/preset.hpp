#pragma once
// Preset: the playable patch (Voice/Preset roadmap, Stage 6a). A stack of up to
// eight Voice references with per-reference key and velocity windows, volume,
// pan and tune, plus Preset-wide master volume, transpose, effect send and a
// type (drum or melodic). Shared by both MCUs: the Daisy owns the Preset Pool
// and flattens it into each Track's prepared keys; the ESP32 only names Presets
// on the wire. A Preset refers to Voices by Voice Pool slot and owns no Voice
// data. HAL-free; the pool class itself lives with the engine.
#include "config/hardware_config.h"

#include "audio/voice_pool_limits.hpp"
#include <cmath>
#include <cstdint>

namespace WaveX {
constexpr uint8_t kPresetPoolCapacity = WAVEX_PRESET_POOL_CAPACITY;
constexpr uint8_t kNoPreset = 0xff;
constexpr uint8_t kMaxPresetRefs = 8;
constexpr uint8_t kPresetNameBytes = 24;
// Prepared keys a Track holds after flattening every ref of its Preset.
constexpr uint8_t kMaxPresetKeys = 128;
static_assert(WAVEX_PRESET_POOL_CAPACITY > 0 && WAVEX_PRESET_POOL_CAPACITY <= 128,
              "Preset slots are uint8_t with 0xff meaning none; Program Change reaches 128");

enum class PresetType : uint8_t { Melodic = 0, Drum = 1 };

// Set on a Preset the Stage 6a bridge made (assigning a Voice to a Track) and
// cleared by any edit or rename. Rebinding or unassigning the only Track that
// plays such a Preset rewrites or drops it, so the bridge cannot exhaust the
// pool before the Preset UI (6b) exists. Presets a user shaped never carry it.
constexpr uint8_t kPresetFlagBridge = 1u << 0;

constexpr float kMaxRefVolume = 4.0f;
constexpr int8_t kMaxRefCoarse = 48;
constexpr int8_t kMaxRefFine = 100;

struct VoiceRef {
    uint8_t voice = kNoVoice;  // Voice Pool slot
    uint8_t key_lo = 0, key_hi = 127;
    uint8_t vel_lo = 1, vel_hi = 127;
    float volume = 1.0f;                    // linear gain
    float pan = 0.0f;                       // offset on the 0..1 pan axis, -1..1
    int8_t coarse_tune = 0, fine_tune = 0;  // semitones, cents
};

struct Preset {
    char name[kPresetNameBytes] = {};
    uint8_t tags = 0;
    uint8_t flags = 0;  // kPresetFlag*
    PresetType type = PresetType::Melodic;
    float master_volume = 1.0f;  // linear
    int8_t transpose = 0;        // semitones
    float effect_send = 0.0f;    // 0..1; saved and shown, no effect engine yet
    uint8_t count = 0;
    VoiceRef refs[kMaxPresetRefs];
};

namespace PresetCheck {
inline bool Gain(float v) {
    return std::isfinite(v) && v >= 0.0f && v <= kMaxRefVolume;
}
// A reference that names a Voice slot. Empty reference rows are not valid refs.
inline bool Ref(const VoiceRef& r) {
    return r.voice < kVoicePoolCapacity && r.key_lo <= r.key_hi && r.key_hi <= 127 &&
           r.vel_lo >= 1 && r.vel_lo <= r.vel_hi && r.vel_hi <= 127 && Gain(r.volume) &&
           std::isfinite(r.pan) && r.pan >= -1.0f && r.pan <= 1.0f &&
           r.coarse_tune >= -kMaxRefCoarse && r.coarse_tune <= kMaxRefCoarse &&
           r.fine_tune >= -kMaxRefFine && r.fine_tune <= kMaxRefFine;
}
inline bool Globals(const Preset& p) {
    return static_cast<uint8_t>(p.type) <= 1 && !(p.flags & ~kPresetFlagBridge) &&
           Gain(p.master_volume) && p.transpose >= -kMaxRefCoarse && p.transpose <= kMaxRefCoarse &&
           std::isfinite(p.effect_send) && p.effect_send >= 0.0f && p.effect_send <= 1.0f;
}
inline bool NameTerminated(const char (&name)[kPresetNameBytes]) {
    for (const char c: name)
        if (!c)
            return true;
    return false;
}
// Whole-Preset validity (name charset is checked by the wire/file layers).
inline bool Valid(const Preset& p) {
    if (p.count > kMaxPresetRefs || !Globals(p) || !NameTerminated(p.name))
        return false;
    for (uint8_t i = 0; i < p.count; ++i)
        if (!Ref(p.refs[i]))
            return false;
    return true;
}
}  // namespace PresetCheck

// Appends `ref`; false when the stack is full or the ref is invalid.
inline bool PresetAddRef(Preset& p, const VoiceRef& ref) {
    if (p.count >= kMaxPresetRefs || !PresetCheck::Ref(ref))
        return false;
    p.refs[p.count++] = ref;
    return true;
}
// Removes row `index`, closing the gap so the remaining refs keep their order.
inline bool PresetRemoveRef(Preset& p, uint8_t index) {
    if (index >= p.count)
        return false;
    for (uint8_t i = index; i + 1 < p.count; ++i)
        p.refs[i] = p.refs[i + 1];
    p.refs[--p.count] = VoiceRef{};
    return true;
}
}  // namespace WaveX
