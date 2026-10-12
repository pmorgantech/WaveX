#pragma once
// The ESP32's decision logic for Project Load / New when the Daisy reports unsaved
// work (Voice/Preset roadmap Stage 7c, decision 16). Pure functions, so the rule is
// host-tested without a page: the Daisy owns the dirty state
// (ProjectStatusMessage::dirty) and refuses a Load / New that would lose it unless the
// request carries PROJECT_DISCARD_CHANGES, so a stale view can never lose work.
#include "spi_protocol/protocol.h"

#include <cstdio>

namespace WaveX {
namespace Protocol {
enum class UnsavedChoice : uint8_t { Save, Discard, Cancel };
// What the page does after the user's answer.
enum class UnsavedAction : uint8_t {
    Abort,         // Cancel: change nothing
    SaveThenGo,    // Save the current Project (its own name), then do the Load / New
    SaveAsThenGo,  // never saved: ask for a name, Save as it, then do the Load / New
    GoDiscarding   // send the Load / New with PROJECT_DISCARD_CHANGES
};
// True when Load / New must first ask Save / Discard / Cancel.
inline bool ProjectNeedsUnsavedPrompt(const ProjectStatusMessage& status) {
    return status.dirty != 0;
}
// A Project that was never saved or loaded has no name; Save then needs Save as.
inline bool ProjectIsNamed(const ProjectStatusMessage& status) {
    return status.name[0] != 0;
}
inline UnsavedAction ResolveUnsaved(UnsavedChoice choice, const ProjectStatusMessage& status) {
    switch (choice) {
        case UnsavedChoice::Save:
            return ProjectIsNamed(status) ? UnsavedAction::SaveThenGo : UnsavedAction::SaveAsThenGo;
        case UnsavedChoice::Discard:
            return UnsavedAction::GoDiscarding;
        default:
            return UnsavedAction::Abort;
    }
}
// The Load / New that waited for a Save runs only when that Save succeeded; any error
// leaves the session, and the question, as it was.
inline bool ProjectSaveAllowsContinuing(uint8_t error) {
    return error == PROJECT_OK;
}
// The request flags for the Load / New that follows a decision.
inline uint8_t ProjectFlagsFor(UnsavedAction action) {
    return action == UnsavedAction::GoDiscarding ? PROJECT_DISCARD_CHANGES : uint8_t{0};
}
// Clear all sounds (Voice/Preset roadmap Stage 8a, decision 23). The same rule as
// Load / New, narrowed to the sounds: the Daisy refuses PROJECT_CLEAR_SOUNDS with
// PROJECT_UNSAVED when the sounds have unsaved changes and the request does not
// carry PROJECT_DISCARD_CHANGES. The dialog offers Save as Bank / Clear / Cancel
// then, and Clear / Cancel otherwise.
enum class ClearChoice : uint8_t { SaveAsBank, Clear, Cancel };
enum class ClearAction : uint8_t {
    Abort,            // Cancel: change nothing
    SaveThenClear,    // Save as Bank (it asks for a name), then clear
    ClearDiscarding,  // the sounds are unsaved and the user chose Clear: send the flag
    Clear             // nothing to lose: send without the flag, so a stale view is refused
};
inline bool ClearNeedsUnsavedChoice(const ProjectStatusMessage& status) {
    return (status.dirty & PROJECT_DIRTY_SOUNDS) != 0;
}
inline ClearAction ResolveClear(ClearChoice choice, bool unsaved) {
    switch (choice) {
        case ClearChoice::SaveAsBank:
            return unsaved ? ClearAction::SaveThenClear : ClearAction::Abort;
        case ClearChoice::Clear:
            return unsaved ? ClearAction::ClearDiscarding : ClearAction::Clear;
        default:
            return ClearAction::Abort;
    }
}
// Save as Bank writes a file but does not make the Daisy's digests clean, so the clear
// that follows it states plainly that the sounds were saved.
inline uint8_t ProjectFlagsFor(ClearAction action) {
    return action == ClearAction::ClearDiscarding || action == ClearAction::SaveThenClear
               ? PROJECT_DISCARD_CHANGES
               : uint8_t{0};
}
// "Clear 12 Voices and 9 Presets? Tracks 1-4 go silent." `track_mask` bit t: Track t plays
// a Preset. `unsaved` adds the warning line. Returns the length written.
inline size_t FormatClearSummary(
    char* out, size_t cap, unsigned voices, unsigned presets, uint16_t track_mask, bool unsaved) {
    if (!out || !cap)
        return 0;
    size_t n = 0;
    const auto put = [&](const char* format, auto... args) {
        if (n + 1 < cap) {
            const int w = std::snprintf(out + n, cap - n, format, args...);
            if (w > 0)
                n = n + static_cast<size_t>(w) < cap ? n + static_cast<size_t>(w) : cap - 1;
        }
    };
    out[0] = 0;
    put("Clear %u Voice%s and %u Preset%s?",
        voices,
        voices == 1 ? "" : "s",
        presets,
        presets == 1 ? "" : "s");
    unsigned count = 0;
    for (unsigned t = 0; t < 16; ++t)
        count += (track_mask >> t) & 1u;
    if (!count)
        put("%s", " No Track plays a Preset.");
    else {
        put("%s", count == 1 ? " Track " : " Tracks ");
        bool first = true;
        for (unsigned t = 0; t < 16;) {
            if (!((track_mask >> t) & 1u)) {
                ++t;
                continue;
            }
            unsigned end = t;
            while (end + 1 < 16 && ((track_mask >> (end + 1)) & 1u))
                ++end;
            if (!first)
                put("%s", ", ");
            first = false;
            if (end == t)
                put("%u", t + 1);
            else
                put("%u%s%u", t + 1, end == t + 1 ? ", " : "-", end + 1);
            t = end + 1;
        }
        put("%s", count == 1 ? " goes silent." : " go silent.");
    }
    if (unsaved)
        put("%s", "\nThe sounds have unsaved changes. Save as Bank first, or they are lost.");
    return n;
}
}  // namespace Protocol
}  // namespace WaveX
