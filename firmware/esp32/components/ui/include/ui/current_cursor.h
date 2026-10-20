// WaveX global cursor: the Preset and Voice every page acts on
#pragma once

#include <cstdint>

namespace wavex_ui {

constexpr uint8_t kCursorNoSlot = 0xFF;
constexpr unsigned kCursorNameBytes = 24;  // matches TrackBindingMessage / Voice and Preset names

/// A Preset or Voice the cursor names: its Pool slot and the Daisy's boot-scoped
/// identity (architecture.md §5.3), so a command can name exactly what the user
/// picked and be refused if the slot has since been reused. `name` is only a
/// label for the header; the identity is what addresses.
struct CursorObject {
    uint8_t slot = kCursorNoSlot;
    uint32_t id = 0;
    char name[kCursorNameBytes] = {};

    bool valid() const { return slot != kCursorNoSlot && id != 0; }
    bool sameObject(const CursorObject& other) const {
        return slot == other.slot && id == other.id;
    }
};

/// The global cursor (Voice/Preset roadmap Stage 7a): current Track
/// (ui/current_track.h), current Sample (ui/current_sample.h), and these two.
/// Edits act on the cursor, never on a private copy a page keeps.
///
/// Rules:
///  * Selecting or changing the Track sets the current Preset to the Track's bound
///    Preset and the current Voice to that Preset's first ref, read from the
///    Track binding the Daisy pushed. A Track with no Preset leaves both none.
///  * Focusing or opening a Preset (Presets page) sets the current Preset and its
///    first ref's Voice: setCurrentPreset().
///  * Selecting a Voice (Voices page, a ref row of the Preset editor) sets the
///    current Voice only: setCurrentVoice().
///  * The Daisy rebinding the current Track (its Preset changes) does the same: the cursor
///    follows the new binding.
///  * A Preset or Voice the cursor holds being removed or replaced in its Pool slot clears
///    that entry (notePresetSlot / noteVoiceSlot).
///  * A backend session or sample epoch change clears both, like the current
///    Sample, and the cursor then follows the Track again.
///
/// The Track change is detected here rather than hooked into setCurrentTrack(), so
/// every page that selects a Track moves the cursor the same way; the binding it
/// reads may arrive after the Track changes, so the lookup is retried until the
/// Daisy's binding for the Track is known. UI task only.
const CursorObject& getCurrentPreset();
const CursorObject& getCurrentVoice();

/// Presets page focus / editor open: the Preset and its first ref's Voice (an
/// empty `first_voice` when the Preset has no refs).
void setCurrentPreset(const CursorObject& preset, const CursorObject& first_voice);
/// Voices page selection, Preset-editor ref row: the Voice only.
void setCurrentVoice(const CursorObject& voice);
/// The Voice was removed or is otherwise gone.
void clearCurrentVoice();
void clearCurrentPreset();
/// A Pool page read says what `slot` holds now (`id` 0: empty). A cursor entry naming that
/// slot under another identity has been removed or replaced, so it is cleared; pages call
/// these for every entry they receive, so a removal made from anywhere reaches the cursor.
void notePresetSlot(uint8_t slot, uint32_t id);
void noteVoiceSlot(uint8_t slot, uint32_t id);
/// Move the cursor back to the current Track's Preset and first Voice, as if the
/// Track had just been selected (the Track page selecting the Track again).
void followCurrentTrack();

/// Whether the current Voice is one of the refs of `track`'s Preset, per the
/// Track binding. True when there is no current Voice (nothing to warn about).
bool currentVoiceOnTrack(uint8_t track);

/// Compact header text for the cursor chips: "T3", "P7 Warm Pad", "V12 Kick".
/// An empty string for a none entry. Slots print 1-based, like the Pool pages.
void formatTrackChip(char* out, unsigned cap, uint8_t track);
/// A destination card's text for an action that will claim `track` (Load & Play, Play on
/// keys): the Track and what it holds now, from the binding the Daisy pushed. "Track 3 -
/// Init Saw", "Track 5 - empty", "Track 3 - loading", or "Track 3 - reading..." until the
/// binding is known. Naming the occupant before the action is track-and-patch-model.md
/// §1.3; the Replace confirmation on the action itself stays.
void formatTrackTarget(char* out, unsigned cap, uint8_t track);
void formatPresetChip(char* out, unsigned cap);
void formatVoiceChip(char* out, unsigned cap);

}  // namespace wavex_ui
