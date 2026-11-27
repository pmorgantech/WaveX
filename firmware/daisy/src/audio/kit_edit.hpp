#pragma once
#include "voice.hpp"
#include <cmath>
#include <cstring>

namespace WaveX {
namespace AudioEngine {
namespace KitEdit {
// File-safe, nonempty ASCII names; one source for UI/wire validation is in
// protocol.h. This helper tests whether a map can be edited without hiding
// imported ranges/layers outside the sixteen fixed pads.
inline bool Editable(const Voice& ins) {
    if (ins.origin == VoiceOrigin::None || ins.mode != VoiceMode::Drum)
        return false;
    for (uint8_t i = 0; i < kMaxZones; ++i) {
        const auto& z = ins.osc.zones[i];
        if (!z.in_use)
            continue;
        if (i >= Protocol::VOICE_PAD_COUNT || z.key_lo != Protocol::VOICE_PAD_FIRST_NOTE + i ||
            z.key_hi != z.key_lo || z.vel_lo != 1 || z.vel_hi != 127)
            return false;
    }
    return true;
}
// Conversion is explicit: Pads remaps stable slots to fixed notes/full velocity.
// Refuse hidden zones before changing anything. Keys retains the current ranges.
inline bool SetMode(Voice& ins, uint8_t mode) {
    if (mode > 1 || ins.origin == VoiceOrigin::None)
        return false;
    if (mode == static_cast<uint8_t>(ins.mode))
        return true;
    if (mode == 1)
        for (uint8_t i = Protocol::VOICE_PAD_COUNT; i < kMaxZones; ++i)
            if (ins.osc.zones[i].in_use)
                return false;
    for (uint8_t i = 0; i < kMaxZones; ++i) {
        auto& z = ins.osc.zones[i];
        if (!z.in_use)
            continue;
        if (mode == 1) {
            z.key_lo = z.key_hi = static_cast<uint8_t>(Protocol::VOICE_PAD_FIRST_NOTE + i);
            z.vel_lo = 1;
            z.vel_hi = 127;
            z.flags |= ZONE_FLAG_ONE_SHOT;
        } else
            z.flags &= static_cast<uint8_t>(~ZONE_FLAG_ONE_SHOT);
    }
    ins.mode = static_cast<VoiceMode>(mode);
    return true;
}
inline void Assign(Voice& ins, uint8_t pad, uint16_t sample, uint8_t choke) {
    auto& z = ins.osc.zones[pad];
    // Sample assignment preserves that pad's edits; removal resets its zone.
    if (!sample) {
        z = Zone{};
        return;
    }
    if (!z.in_use)
        z.loop_mode = ZONE_LOOP_OFF;
    z.in_use = true;
    z.sample_id = sample;
    z.key_lo = z.key_hi = static_cast<uint8_t>(Protocol::VOICE_PAD_FIRST_NOTE + pad);
    z.root_note = 60;
    z.vel_lo = 1;
    z.vel_hi = 127;
    z.choke_group = choke;
    z.choked_by = kChokedByOwnGroup;  // a pad's choke is the symmetric hat group
    z.flags |= ZONE_FLAG_ONE_SHOT;
}
// Effective readback is quantized for controls only; an untouched float
// field keeps its exact stored value when a different field is edited.
inline uint16_t SoundWire(float value, float scale, uint16_t maximum) {
    if (!std::isfinite(value) || value <= 0.0f)
        return 0;
    const float scaled = value * scale;
    return scaled >= maximum ? maximum : static_cast<uint16_t>(scaled + 0.5f);
}
inline void ReadSound(const Voice& ins, uint8_t pad, Protocol::VoicePadSoundSyncMessage& out) {
    if (pad >= Protocol::VOICE_PAD_COUNT || !Editable(ins) || !ins.osc.zones[pad].in_use)
        return;
    const auto& z = ins.osc.zones[pad];
    out.valid = 1;
    out.sample_id = z.sample_id;
    out.own = (z.flags & ZONE_FLAG_OWN_FILTER_ENV) != 0;
    out.cutoff_hz = SoundWire(out.own ? z.cutoff_hz : ins.filter.cutoff_hz, 1, 20000);
    out.attack_ms = SoundWire(out.own ? z.attack_s : ins.env[0].attack_s, 1000, 10000);
    out.decay_ms = SoundWire(out.own ? z.decay_s : ins.env[0].decay_s, 1000, 10000);
    out.sustain = SoundWire(out.own ? z.sustain : ins.env[0].sustain, 1000, 1000);
    out.pad_limit = z.pad_limit;
    out.steal_group = z.steal_group;
    out.protect = z.protect ? 1 : 0;
}
inline bool SetSound(Voice& ins, const Protocol::VoicePadSoundOpMessage& m) {
    using namespace Protocol;
    if (!IsValidPadSoundOp(m) || m.op == PAD_SOUND_GET || !Editable(ins))
        return false;
    auto& z = ins.osc.zones[m.pad];
    if (!z.in_use || z.sample_id != m.sample_id)
        return false;
    if (m.op == PAD_SOUND_INHERIT) {
        z.flags &= static_cast<uint8_t>(~ZONE_FLAG_OWN_FILTER_ENV);
        return true;
    }
    // Allocation settings are not sound overrides: leave the envelope flag alone.
    if (m.op == PAD_SOUND_LIMIT || m.op == PAD_SOUND_STEAL || m.op == PAD_SOUND_PROTECT) {
        if (m.op == PAD_SOUND_LIMIT)
            z.pad_limit = static_cast<uint8_t>(m.value);
        else if (m.op == PAD_SOUND_STEAL)
            z.steal_group = static_cast<uint8_t>(m.value);
        else
            z.protect = m.value != 0;
        return true;
    }
    if (!(z.flags & ZONE_FLAG_OWN_FILTER_ENV)) {
        z.cutoff_hz = ins.filter.cutoff_hz;
        z.attack_s = ins.env[0].attack_s;
        z.decay_s = ins.env[0].decay_s;
        z.sustain = ins.env[0].sustain;
        z.release_s = ins.env[0].release_s;
        z.flags |= ZONE_FLAG_OWN_FILTER_ENV;
    }
    switch (m.op) {
        case PAD_SOUND_CUTOFF:
            z.cutoff_hz = m.value;
            break;
        case PAD_SOUND_ATTACK:
            z.attack_s = m.value / 1000.0f;
            break;
        case PAD_SOUND_DECAY:
            z.decay_s = m.value / 1000.0f;
            break;
        case PAD_SOUND_SUSTAIN:
            z.sustain = m.value / 1000.0f;
            break;
        default:
            return false;
    }
    return true;
}
// The Sample ids a Voice plays (repeats included). Uses and the loader's
// RefreshOwnership both read references through here, so they agree.
template <typename Fn>
inline void ForEachSample(const Voice& ins, Fn fn) {
    for (const auto& z: ins.osc.zones)
        if (z.in_use && z.sample_id)
            fn(z.sample_id);
}
inline bool Uses(const Voice& ins, uint16_t sample) {
    bool used = false;
    ForEachSample(ins, [&](uint16_t id) { used = used || id == sample; });
    return used;
}
}  // namespace KitEdit
}  // namespace AudioEngine
}  // namespace WaveX
