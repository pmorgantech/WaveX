// WaveX: hint shown by Voice editors when the cursor Voice is not on the current Track
#pragma once

#include "ui/current_cursor.h"
#include "ui/current_track.h"

#include <cstdio>

namespace wavex_ui {

/// Writes "Not on Track n - notes play Track n's Preset" into `out` when the cursor
/// Voice is not one of the current Track's refs (the editor's keys and pads still
/// play the current Track). Returns whether the hint applies; `out` is left empty
/// otherwise.
inline bool formatVoiceNotOnTrackHint(char* out, unsigned cap) {
    if (!out || !cap)
        return false;
    out[0] = '\0';
    const uint8_t track = getCurrentTrack();
    if (currentVoiceOnTrack(track))
        return false;
    std::snprintf(out,
                  cap,
                  "Not on Track %u - notes play Track %u's Preset",
                  trackDisplayNumber(track),
                  trackDisplayNumber(track));
    return true;
}

}  // namespace wavex_ui
