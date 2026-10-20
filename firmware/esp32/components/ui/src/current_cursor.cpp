#include "ui/current_cursor.h"

#include "inter_mcu.h"
#include "spi_protocol/protocol.h"
#include "ui/current_track.h"

#include <cstdio>
#include <cstring>

namespace wavex_ui {

namespace {
// Written and read only from the LVGL/UI task (same ownership as current_track).
CursorObject s_preset;
CursorObject s_voice;
// A Track change leaves these set until the Daisy's binding for the Track is read.
bool s_preset_follows = true;
bool s_voice_follows = true;
uint8_t s_followed_track = kCursorNoSlot;
// The identity of the current Track's binding as last read, to notice a rebind the
// Daisy made behind the UI's back (a load, a Program Change, a bind from the bench).
struct BoundIdentity {
    uint8_t preset_slot = kCursorNoSlot;
    uint32_t preset_id = 0;
    uint8_t voice_slot = kCursorNoSlot;
    uint32_t voice_id = 0;
    bool operator==(const BoundIdentity& o) const {
        return preset_slot == o.preset_slot && preset_id == o.preset_id &&
               voice_slot == o.voice_slot && voice_id == o.voice_id;
    }
};
BoundIdentity s_bound;
bool s_bound_known = false;
WaveX::Comm::SampleSessionSnapshot s_session;

void copyName(char* out, const char* in) {
    std::snprintf(out, kCursorNameBytes, "%s", in ? in : "");
}

void clearAll() {
    s_preset = CursorObject{};
    s_voice = CursorObject{};
    s_preset_follows = s_voice_follows = true;
    s_bound_known = false;
}

// Mirrors current_sample: a backend reboot or an epoch change invalidates every
// boot-scoped identity the cursor holds.
void syncSessionAndTrack() {
    const auto session = inter_mcu_sample_session();
    if (!session.boot || session.boot != s_session.boot || session.epoch != s_session.epoch) {
        clearAll();
        s_session = session;
    }
    const uint8_t track = getCurrentTrack();
    if (track != s_followed_track) {
        s_followed_track = track;
        s_preset_follows = s_voice_follows = true;
        s_bound_known = false;
    }
}

// The Daisy can rebind the current Track on its own (a bank load, a Program Change, a
// bind over the debug console). That moves the cursor exactly as selecting the Track
// would: it follows the new binding. Only the Preset's identity counts when the Track has
// a Preset (an edit that swaps its first ref must not drag a Voice the user picked); a
// Track bound to a bare Voice is watched by that Voice.
void watchBinding() {
    WaveX::Protocol::TrackBindingMessage binding;
    if (!inter_mcu_get_track_binding(getCurrentTrack(), &binding))
        return;
    BoundIdentity now;
    now.preset_slot = binding.preset_id ? binding.preset_slot : kCursorNoSlot;
    now.preset_id = binding.preset_id;
    if (!binding.preset_id) {
        now.voice_slot = binding.pool_slot;
        now.voice_id = binding.voice_id;
    }
    if (s_bound_known && !(now == s_bound))
        s_preset_follows = s_voice_follows = true;
    s_bound = now;
    s_bound_known = true;
}

void resolve() {
    watchBinding();
    if (!s_preset_follows && !s_voice_follows)
        return;
    WaveX::Protocol::TrackBindingMessage binding;
    if (!inter_mcu_get_track_binding(getCurrentTrack(), &binding))
        return;  // not known yet; asked again on the next read
    if (s_preset_follows) {
        s_preset = CursorObject{};
        if (binding.preset_slot != kCursorNoSlot && binding.preset_id) {
            s_preset.slot = binding.preset_slot;
            s_preset.id = binding.preset_id;
            copyName(s_preset.name, binding.name);
        }
        s_preset_follows = false;
    }
    if (s_voice_follows) {
        s_voice = CursorObject{};
        if (binding.pool_slot != kCursorNoSlot && binding.voice_id) {
            s_voice.slot = binding.pool_slot;
            s_voice.id = binding.voice_id;
            copyName(s_voice.name, binding.voice_name);
        }
        s_voice_follows = false;
    }
}

void formatChip(char* out, unsigned cap, char prefix, const CursorObject& object) {
    if (!out || !cap)
        return;
    out[0] = '\0';
    if (!object.valid())
        return;
    if (object.name[0])
        std::snprintf(out, cap, "%c%u %s", prefix, object.slot + 1u, object.name);
    else
        std::snprintf(out, cap, "%c%u", prefix, object.slot + 1u);
}
}  // namespace

const CursorObject& getCurrentPreset() {
    syncSessionAndTrack();
    resolve();
    return s_preset;
}

const CursorObject& getCurrentVoice() {
    syncSessionAndTrack();
    resolve();
    return s_voice;
}

void setCurrentPreset(const CursorObject& preset, const CursorObject& first_voice) {
    syncSessionAndTrack();
    s_preset = preset;
    s_voice = first_voice;
    s_preset_follows = s_voice_follows = false;
}

void setCurrentVoice(const CursorObject& voice) {
    syncSessionAndTrack();
    s_voice = voice;
    s_voice_follows = false;
}

void clearCurrentVoice() {
    syncSessionAndTrack();
    s_voice = CursorObject{};
    s_voice_follows = false;
}

void clearCurrentPreset() {
    syncSessionAndTrack();
    s_preset = CursorObject{};
    s_preset_follows = false;
}

void notePresetSlot(uint8_t slot, uint32_t id) {
    syncSessionAndTrack();
    if (s_preset.valid() && s_preset.slot == slot && s_preset.id != id) {
        s_preset = CursorObject{};
        s_preset_follows = false;
    }
}

void noteVoiceSlot(uint8_t slot, uint32_t id) {
    syncSessionAndTrack();
    if (s_voice.valid() && s_voice.slot == slot && s_voice.id != id) {
        s_voice = CursorObject{};
        s_voice_follows = false;
    }
}

void followCurrentTrack() {
    syncSessionAndTrack();
    s_preset_follows = s_voice_follows = true;
}

bool currentVoiceOnTrack(uint8_t track) {
    const CursorObject& voice = getCurrentVoice();
    if (!voice.valid())
        return true;
    WaveX::Protocol::TrackBindingMessage binding;
    if (!inter_mcu_get_track_binding(track, &binding))
        return true;  // unknown binding: do not warn on a guess
    for (uint8_t i = 0; i < binding.ref_count && i < WaveX::kMaxPresetRefs; ++i)
        if (binding.ref_voices[i] == voice.slot)
            return true;
    return false;
}

void formatTrackChip(char* out, unsigned cap, uint8_t track) {
    if (out && cap)
        std::snprintf(out, cap, "T%u", trackDisplayNumber(track));
}

void formatTrackTarget(char* out, unsigned cap, uint8_t track) {
    using namespace WaveX::Protocol;
    if (!out || !cap)
        return;
    TrackBindingMessage binding{};
    const bool known = inter_mcu_get_track_binding(track, &binding);
    const char* holds = !known                                   ? "reading..."
                        : binding.state == TRACK_BINDING_EMPTY   ? "empty"
                        : binding.state == TRACK_BINDING_LOADING ? "loading"
                        : binding.name[0]                        ? binding.name
                                                                 : "unnamed";
    std::snprintf(out, cap, "Track %u - %.24s", trackDisplayNumber(track), holds);
}

void formatPresetChip(char* out, unsigned cap) {
    formatChip(out, cap, 'P', getCurrentPreset());
}

void formatVoiceChip(char* out, unsigned cap) {
    formatChip(out, cap, 'V', getCurrentVoice());
}

}  // namespace wavex_ui
