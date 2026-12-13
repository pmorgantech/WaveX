#pragma once

#include "ff.h"

#include "wxcf/project_file.hpp"
#include <optional>

namespace WaveX::Storage {
// Foreground-only file transaction. The owner supplies private, immutable save
// input or private load scratch and keeps it alive until Busy() becomes false.
// Loading NEVER installs runtime state. Place this FIL-bearing object in AXI
// SRAM, not the DTCM stack; codec adapters transfer less than one sector.
class ProjectFileJob {
   public:
    enum class Result {
        Idle,
        Working,
        Prepared,  // a held save: the new file is written beside the old, not yet in place
        Saved,
        Loaded,
        Cancelled,
        BadName,
        Exists,
        NoSpace,
        NotFound,
        Invalid,
        IoError
    };
    // A new file. With `replace`, an existing Project of that name is overwritten
    // atomically from the caller's view: the new file is written beside it, the
    // old one is renamed to a backup, the new one takes its place and the backup is
    // removed, or restored if the rename fails.
    //
    // With `hold`, the job stops at Prepared once the temporary file is complete
    // and publishes only on Commit(). The temporary then belongs to the caller
    // until Discard(), even after a failure or Cancel(), so a caller with its own
    // files to put back removes it last: mount recovery (save_recovery.hpp) reads
    // its presence as "this Save never committed".
    bool SaveCopy(const Sequencer::Project& project,
                  uint32_t request_id,
                  bool replace = false,
                  bool hold = false);
    bool Commit();
    // Removes a held save's temporary file; false when the unlink failed.
    bool Discard();
    // After Cancel(), a failed Bank rollback needs this marker on the next mount.
    void LeaveForRecovery() { owned_temp_ = false; }
    bool Load(const char* name, Sequencer::Project& scratch);
    void Pump();
    void Cancel();
    bool Busy() const { return result_ == Result::Working; }
    Result Status() const { return result_; }
    uint32_t FileBytes() const { return bytes_; }

    ProjectFileJob() = default;
    ProjectFileJob(const ProjectFileJob&) = delete;
    ProjectFileJob& operator=(const ProjectFileJob&) = delete;

   private:
    enum class Phase { Validate, OpenSave, Write, Publish, OpenLoad, Read };
    bool Begin(const char* name);
    void Finish(Result result);
    static bool Count(void* context, const void*, size_t bytes);
    static bool Read(void* context, void* data, size_t bytes);
    static bool Write(void* context, const void* data, size_t bytes);
    static bool Eof(void* context);
    FIL file_{};
    const Sequencer::Project* source_ = nullptr;
    Sequencer::Project* scratch_ = nullptr;
    std::optional<ProjectFile::Encoder> encoder_;
    std::optional<ProjectFile::Decoder> decoder_;
    char destination_[96]{}, temporary_[112]{};
    uint32_t bytes_ = 0;
    bool open_ = false, owned_temp_ = false, io_failed_ = false, replace_ = false, hold_ = false;
    Phase phase_ = Phase::Validate;
    Result result_ = Result::Idle;
};
}  // namespace WaveX::Storage
