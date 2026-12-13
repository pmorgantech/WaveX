#pragma once
#include "ff.h"

#include <cstddef>
#include <cstdint>

namespace WaveX::Storage {
// Mount-time recovery of interrupted saves (Daisy audit 2026-11-25). Every save
// writes beside its destination and renames into place, so a power cut leaves
// one of a few known shapes on the card. One pass after each mount, one
// directory entry per Pump(), puts each back:
//  - `<Project>/.sounds-<id>.old` is the Bank a Project Save moved aside. That
//    Save committed only once the rename that publishes its Project file
//    consumed `projects/.<Project>-<id>.tmp` (ProjectSession keeps that temp
//    until the end, success or failure). Temp gone and sounds.wxb present: the
//    backup goes. Otherwise the backup is put back over sounds.wxb.
//  - `<Project>.wxp.old` is the Project file a Save moved aside: removed when
//    `<Project>.wxp` exists, put back when it does not.
//  - request temps (`-<8 hex>.tmp`, recording `<8 hex>.tmp` / `.met`) are
//    removed, after the rules above have read them.
//  - a sidecar `<x>.wav.wxs` beside no `<x>.wav` in recordings, edits or
//    samples is removed: those writers publish the WAV first, so it is a
//    leftover that would block the name.
// Sample copies and sidecar edits beside a WAV elsewhere on the card are not
// swept (an unbounded walk); their temps carry a request id and never collide.
// The engine starts a pass only while no other storage job runs and blocks
// every job while it does (Owner::kRecovery).
class SaveRecovery {
   public:
    void Start();
    void Pump();
    void Cancel();  // the card went away: the next mount starts over
    bool Busy() const { return stage_ < kStageCount; }
    bool ProjectsFailed() const { return projects_failed_; }
    uint16_t Restored() const { return restored_; }
    uint16_t Removed() const { return removed_; }
    uint16_t Failed() const { return failed_; }

   private:
    static constexpr uint8_t kStageCount = 8;
    void Fail() {
        if (failed_ != UINT16_MAX)
            ++failed_;
    }
    void NextStage();
    void Entry(const char* name, bool folder);
    void FolderEntry(const char* name);
    void SoundsBackup(const char* name);
    void ProjectBackup(const char* name);
    void Sidecar(const char* directory, const char* name);
    void Remove(const char* path);
    void Restore(const char* from, const char* to);
    static bool Join(char* out, size_t size, const char* directory, const char* name);
    DIR dir_{}, folder_{};
    char folder_path_[128]{};
    char path_[192]{}, other_[192]{}, bank_[192]{};
    uint8_t stage_ = kStageCount;
    bool projects_failed_ = false;
    bool dir_open_ = false, folder_open_ = false;
    uint16_t restored_ = 0, removed_ = 0, failed_ = 0;
};
}  // namespace WaveX::Storage
