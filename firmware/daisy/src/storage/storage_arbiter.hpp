#pragma once
#include <cstdint>

namespace WaveX::Storage {
// Storage arbitration (Daisy audit 2026-11-25). Every foreground job that can
// own the card, the sample pools or the stop boundary has one owner bit. The
// engine derives the busy set from each job's own Busy() state in one place
// (AudioEngine::BusyStorageOwners), and every admission asks with one named
// conflict set from the table below instead of its own list of predicates.
//
// There is no separate lease token. The main loop is the only admitter and
// each job is Busy() from the call that admits it, so check-then-start is
// already atomic; a second copy of ownership could only drift from the jobs'
// state and, if leaked, lock the card.
using Owners = uint16_t;
enum Owner : Owners {
    kVoicePreview = 1u << 0,   // Voice audition holding Sample leases
    kRecording = 1u << 1,      // capture and its save
    kSampleFile = 1u << 2,     // sample save / trim / export job
    kSampleProcess = 1u << 3,  // resident render and its save
    kUsbStorage = 1u << 4,     // USB host import / copy
    kSampleLoad = 1u << 5,     // sample load from card
    kBank = 1u << 6,           // BankSession job
    kProject = 1u << 7,        // ProjectSession job, Pattern / Song / Scene ops
    kPatterns = 1u << 8,       // PatternStore file job
    kLoader = 1u << 9,         // SfzLoader instrument load
    kCardFormat = 1u << 10,    // CardService format
    kRecovery = 1u << 11,      // SaveRecovery mount-time pass
    kCardCleanup = 1u << 12,   // CardService Clean up card walk (scan or delete)
};
constexpr Owners kAllOwners = (1u << 13) - 1;

// Conflict sets: an admission is refused while any owner in its set is busy.
// A set may include its own owner (the job then refuses a second request
// while it runs); a session that answers its own retransmits leaves itself out.
namespace Conflicts {
// Anything that touches the card or the pools: sample file, process, load,
// USB storage, Voice audition, the SD CRC downgrade, Pool and Preset commands.
constexpr Owners kExclusive = kAllOwners;
// Every job but card format (StorageJobBusy): card format's own admission,
// the retired-PCM collector, the browse tag filter and the debug SD verbs.
constexpr Owners kAnyJob = kAllOwners & ~kCardFormat;
constexpr Owners kRecording = kAllOwners & ~Owner::kRecording;
// Clean up card's own admission: a request while its walk runs is answered by the job.
constexpr Owners kCardCleanup = kAllOwners & ~Owner::kCardCleanup;
// The CV calibration table's deferred save writes one small file: anything
// but the Voice audition, which holds Sample leases, not the card, waits it out.
constexpr Owners kCvCalSave = kAllOwners & ~kVoicePreview;
constexpr Owners kProject = kAllOwners & ~Owner::kProject;
// The Bank's own Loader use is part of its job, so kLoader counts only while
// the Bank is idle (AudioEngine applies that).
constexpr Owners kBank = kAllOwners & ~Owner::kBank;
// Pattern slot and Song ops edit only the retained Project, never the card,
// so the Voice audition and recording do not block them. Pattern file writes
// go through PatternStore (kPatternFile) and the Project save (kProject),
// both of which recording blocks. The Project checks itself.
constexpr Owners kSequence = kAllOwners & ~(kVoicePreview | Owner::kRecording | Owner::kProject);
// Scene ops edit only the retained Project: the Voice audition does not block
// them. The Project checks itself and the Bank through the session.
constexpr Owners kScene = kAllOwners & ~(kVoicePreview | Owner::kBank | Owner::kProject);
// Pattern file and Voice ops: the link gate already drops them while a Bank,
// Project, sample file, USB or card format job runs, so only the rest count.
// The PatternStore and the Loader check themselves. Mount recovery and the Clean
// up card walk (which the gate lets through) block them too.
constexpr Owners kPatternFile =
    Owner::kRecording | kSampleLoad | Owner::kRecovery | Owner::kCardCleanup;
constexpr Owners kVoiceOp =
    kVoicePreview | Owner::kRecording | kSampleLoad | Owner::kRecovery | Owner::kCardCleanup;
}  // namespace Conflicts

constexpr bool Blocks(Owners busy, Owners conflicts) {
    return (busy & conflicts) != 0;
}
}  // namespace WaveX::Storage
