#pragma once
// The ESP32's decision logic for Project Load / New when the Daisy reports unsaved
// work (Voice/Preset roadmap Stage 7c, decision 16). Pure functions, so the rule is
// host-tested without a page: the Daisy owns the dirty state
// (ProjectStatusMessage::dirty) and refuses a Load / New that would lose it unless the
// request carries PROJECT_DISCARD_CHANGES, so a stale view can never lose work.
#include "spi_protocol/protocol.h"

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
}  // namespace Protocol
}  // namespace WaveX
