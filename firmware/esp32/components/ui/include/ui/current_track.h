// WaveX current-track: which Track every page acts on
#pragma once

#include <cstdint>

namespace wavex_ui {

/// The Track that Play sends notes on, Sample Manager's Select binds to,
/// Voice edits, and the Sample Browser loads an SFZ Voice into
/// (track-and-patch-model.md §1). Before this existed each of those pages
/// kept a private copy, so "which Track?" had four different answers at once
/// and a Voice always landed on Track 1 regardless of what was selected.
///
/// Stored 0-based, because that is what MSG_NOTE_ON's channel and
/// kNumTracks use on the wire. Every user-facing string is 1-based:
/// format it through trackDisplayNumber() rather than adding 1 by hand, so
/// the convention lives in one place.
uint8_t getCurrentTrack();
/// Changing to a different Track resets the current layer to 0.
void setCurrentTrack(uint8_t track);

/// Which Preset ref (0-7, "layer") of the current Track's Preset the Voice
/// editors address (Voice/Preset roadmap Stage 6b). The Preset editor's "Edit
/// Voice" sets it; every other way of reaching the Voice editors leaves it at
/// 0, the Track's first Voice. A layer the Preset does not have is not
/// rejected here: the Daisy answers that edit as "no Voice loaded".
uint8_t getCurrentLayer();
void setCurrentLayer(uint8_t layer);

/// 1-based number to print for a 0-based Track index.
inline unsigned trackDisplayNumber(uint8_t track) {
    return static_cast<unsigned>(track) + 1u;
}

}  // namespace wavex_ui
