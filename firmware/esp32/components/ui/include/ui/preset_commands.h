#pragma once
// Preset Pool commands the Presets page sends (Voice/Preset roadmap Stage 6b).
// Pure functions over the cached Pool entry and Track binding, so the exact
// wire commands are host-testable, like preset_bridge.h (which builds the
// one-ref Preset the Voices page's Assign makes). Every command names the
// Preset it expects by slot, identity and revision, so a stale view is refused
// by the Daisy instead of acting on whatever now occupies a slot.
#include "preset_bridge.h"
#include "spi_protocol/protocol.h"

#include <cstdio>

namespace wavex_ui::PresetCommands {
using namespace WaveX::Protocol;

// Copies keep the source name when it is a valid Preset name; other characters
// become underscores and an unusable result becomes "Copy".
inline void CopyName(const char* source, char (&out)[PRESET_NAME_BYTES]) {
    size_t n = 0;
    for (; source && source[n] && n < sizeof(out) - 1; ++n) {
        const char c = source[n];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_';
        out[n] = ok ? c : '_';
    }
    out[n] = 0;
    while (n && out[n - 1] == ' ')
        out[--n] = 0;
    if (!IsValidPresetName(out))
        std::snprintf(out, sizeof(out), "%s", "Copy");
}

inline void SetName(PresetOpMessage& m, const char* name) {
    CopyName(name, m.name);
}

// An empty Preset of `type`, in `dest` (an empty slot) or the first free one.
inline PresetOpMessage NewEmpty(uint32_t request_id,
                                uint8_t dest,
                                const char* name,
                                uint8_t type = PRESET_TYPE_MELODIC) {
    PresetOpMessage m;
    m.request_id = request_id;
    m.op = PRESET_NEW;
    m.dest = dest;
    m.track = PRESET_NONE;
    m.voice = PRESET_NONE;
    m.type = type;
    SetName(m, name);
    return m;
}

// A one-ref Preset over the Voice in Pool slot `voice`, named after it by the
// Daisy and typed by its mode. It binds no Track.
inline PresetOpMessage NewFromVoice(uint32_t request_id, uint8_t voice, uint8_t dest) {
    PresetOpMessage m;
    m.request_id = request_id;
    m.op = PRESET_NEW;
    m.dest = dest;
    m.track = PRESET_NONE;
    m.voice = voice;
    return m;
}

inline PresetOpMessage Duplicate(uint32_t request_id,
                                 uint8_t slot,
                                 const PresetPageEntry& source,
                                 const char* name) {
    PresetOpMessage m;
    m.request_id = request_id;
    m.op = PRESET_DUPLICATE;
    m.slot = slot;
    m.id = source.id;
    m.revision = source.revision;
    m.dest = PRESET_FIRST_FREE;
    SetName(m, name);
    return m;
}

inline PresetOpMessage Rename(uint32_t request_id,
                              uint8_t slot,
                              const PresetPageEntry& source,
                              const char* name) {
    PresetOpMessage m;
    m.request_id = request_id;
    m.op = PRESET_RENAME;
    m.slot = slot;
    m.id = source.id;
    m.revision = source.revision;
    m.name[0] = 0;
    std::snprintf(m.name, sizeof(m.name), "%s", name);
    return m;
}

// Tracks that play the Preset become empty; the UI has named them and asked.
inline PresetOpMessage Remove(uint32_t request_id, uint8_t slot, const PresetPageEntry& source) {
    PresetOpMessage m;
    m.request_id = request_id;
    m.op = PRESET_REMOVE;
    m.slot = slot;
    m.id = source.id;
    m.revision = source.revision;
    m.flags = PRESET_CONFIRM;
    return m;
}

// Track `track` plays the Preset. `current` is the Track's cached binding (null
// when unknown or empty): the command names the Preset the Track must still be
// playing and carries the confirmation the UI collected when it is replaced.
inline PresetOpMessage Assign(uint32_t request_id,
                              uint8_t slot,
                              const PresetPageEntry& source,
                              uint8_t track,
                              const TrackBindingMessage* current) {
    PresetOpMessage m;
    m.request_id = request_id;
    m.op = PRESET_ASSIGN;
    m.slot = slot;
    m.id = source.id;
    m.revision = source.revision;
    m.track = track;
    if (current && PresetBridge::HasPreset(*current)) {
        m.track_id = current->preset_id;
        m.flags = PRESET_CONFIRM;
    }
    return m;
}

// Why the Daisy refused a Preset command or edit, in the user's words.
inline const char* ErrorText(uint8_t error) {
    switch (error) {
        case PRESET_BUSY:
            return "Another Bank, Project or card operation is busy. Try again when it finishes.";
        case PRESET_STALE:
            return "The Preset or Track changed. Review it and try again.";
        case PRESET_EMPTY_SLOT:
            return "That Preset is gone.";
        case PRESET_FULL:
            return "All 128 Preset slots are in use. Remove a Preset first.";
        case PRESET_CONFIRM_REQUIRED:
            return "That needs confirmation.";
        case PRESET_AUDIO_BUSY:
            return "Audio stop was not acknowledged. Nothing changed.";
        case PRESET_NO_MEMORY:
            return "Preset memory is unavailable on this boot.";
        case PRESET_TOO_MANY_KEYS:
            return "Refused: a Track holds at most 128 keys, and those Voices' zones add up to "
                   "more.";
        case PRESET_BAD_REF:
            return "Refused: that Voice is empty, or the Preset already has 8 Voices.";
        default:
            return "The audio engine refused the command.";
    }
}

}  // namespace wavex_ui::PresetCommands
