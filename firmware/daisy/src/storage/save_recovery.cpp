#include "save_recovery.hpp"

#include <cstdio>
#include <cstring>

namespace WaveX::Storage {
namespace {
enum class Kind : uint8_t { ProjectFolders, Projects, Temps, Samples, Recordings };
struct Scan {
    const char* directory;
    Kind kind;
};
// Project folders before the Project files: the folder rule reads the temps the
// second pass removes. The recorder writes without the drive prefix.
constexpr Scan kScans[] = {
    {"0:/wavex/projects", Kind::ProjectFolders},
    {"0:/wavex/projects", Kind::Projects},
    {"0:/wavex/patterns", Kind::Temps},
    {"0:/wavex/voices", Kind::Temps},
    {"0:/wavex/banks", Kind::Temps},
    {"0:/wavex/samples", Kind::Samples},
    {"/wavex/recordings", Kind::Recordings},
    {"/wavex/edits", Kind::Recordings},
};
constexpr char kSoundsPrefix[] = ".sounds-";
bool Hex(const char* s, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        const char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
            return false;
    }
    return true;
}
bool EndsWith(const char* s, const char* suffix) {
    const size_t n = std::strlen(s), m = std::strlen(suffix);
    return n >= m && std::strcmp(s + n - m, suffix) == 0;
}
// "<anything>-<8 hex>.tmp": every per-request temp the save jobs write.
bool RequestTemp(const char* name) {
    const size_t n = std::strlen(name);
    return n >= 14 && EndsWith(name, ".tmp") && name[n - 13] == '-' && Hex(name + n - 12, 8);
}
// The recorder's "<8 hex>.tmp" and "<8 hex>.met", and the SD write probe's
// "wx<6 hex>.tmp".
bool RecorderTemp(const char* name) {
    if (std::strlen(name) != 12)
        return false;
    if (Hex(name, 8) && (EndsWith(name, ".tmp") || EndsWith(name, ".met")))
        return true;
    return name[0] == 'w' && name[1] == 'x' && Hex(name + 2, 6) && EndsWith(name, ".tmp");
}
}  // namespace
static_assert(sizeof(kScans) / sizeof(kScans[0]) == 8);

void SaveRecovery::Start() {
    Cancel();
    restored_ = removed_ = failed_ = 0;
    stage_ = 0;
}
void SaveRecovery::Cancel() {
    if (folder_open_)
        f_closedir(&folder_);
    if (dir_open_)
        f_closedir(&dir_);
    folder_open_ = dir_open_ = false;
    stage_ = kStageCount;
}
void SaveRecovery::NextStage() {
    if (folder_open_)
        f_closedir(&folder_);
    if (dir_open_)
        f_closedir(&dir_);
    folder_open_ = dir_open_ = false;
    ++stage_;
}
bool SaveRecovery::Join(char* out, size_t size, const char* directory, const char* name) {
    const int n = std::snprintf(out, size, "%s/%s", directory, name);
    return n > 0 && static_cast<size_t>(n) < size;
}
void SaveRecovery::Remove(const char* path) {
    if (f_unlink(path) == FR_OK)
        ++removed_;
    else
        ++failed_;
}
void SaveRecovery::Restore(const char* from, const char* to) {
    if (f_rename(from, to) == FR_OK)
        ++restored_;
    else
        ++failed_;
}
void SaveRecovery::Pump() {
    if (!Busy())
        return;
    FILINFO info{};
#if defined(FF_USE_LFN) && FF_USE_LFN
    lfn_[0] = '\0';
    info.lfname = lfn_;
    info.lfsize = sizeof(lfn_);
#endif
    const auto name_of = [&]() -> const char* {
#if defined(FF_USE_LFN) && FF_USE_LFN
        if (lfn_[0])
            return lfn_;
#endif
        return info.fname;
    };
    if (folder_open_) {
        const auto read = f_readdir(&folder_, &info);
        if (read != FR_OK || !info.fname[0]) {
            if (read != FR_OK)
                ++failed_;
            f_closedir(&folder_);
            folder_open_ = false;
            return;
        }
        if (!(info.fattrib & AM_DIR))
            FolderEntry(name_of());
        return;
    }
    if (!dir_open_) {
        const auto opened = f_opendir(&dir_, kScans[stage_].directory);
        if (opened != FR_OK) {
            if (opened != FR_NO_PATH && opened != FR_NO_FILE)
                ++failed_;
            NextStage();  // a folder never made holds nothing to recover
            return;
        }
        dir_open_ = true;
        return;
    }
    const auto read = f_readdir(&dir_, &info);
    if (read != FR_OK || !info.fname[0]) {
        if (read != FR_OK)
            ++failed_;
        NextStage();
        return;
    }
    Entry(name_of(), info.fattrib & AM_DIR);
}
void SaveRecovery::Entry(const char* name, bool folder) {
    const Scan& scan = kScans[stage_];
    if (name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2])))
        return;
    switch (scan.kind) {
        case Kind::ProjectFolders:
            if (folder && Join(folder_path_, sizeof(folder_path_), scan.directory, name) &&
                f_opendir(&folder_, folder_path_) == FR_OK)
                folder_open_ = true;
            return;
        case Kind::Projects:
            if (!folder)
                ProjectBackup(name);
            return;
        case Kind::Temps:
            if (!folder && RequestTemp(name) && Join(path_, sizeof(path_), scan.directory, name))
                Remove(path_);
            return;
        case Kind::Samples:
        case Kind::Recordings:
            if (folder)
                return;
            if (scan.kind == Kind::Samples ? RequestTemp(name) : RecorderTemp(name)) {
                if (Join(path_, sizeof(path_), scan.directory, name))
                    Remove(path_);
            } else
                Sidecar(scan.directory, name);
            return;
    }
}
void SaveRecovery::FolderEntry(const char* name) {
    if (std::strncmp(name, kSoundsPrefix, sizeof(kSoundsPrefix) - 1) == 0 &&
        std::strlen(name) == sizeof(kSoundsPrefix) - 1 + 12 && EndsWith(name, ".old") &&
        Hex(name + sizeof(kSoundsPrefix) - 1, 8)) {
        SoundsBackup(name);
        return;
    }
    // The folder Bank's temp, and a Voice snapshot's "<name>.wxv.tmp".
    if ((RequestTemp(name) || EndsWith(name, ".wxv.tmp")) &&
        Join(path_, sizeof(path_), folder_path_, name))
        Remove(path_);
}
void SaveRecovery::SoundsBackup(const char* name) {
    // folder_path_ is "<projects>/<Project>"; the Project file's temp sits beside it.
    const char* project = std::strrchr(folder_path_, '/') + 1;
    const int t = std::snprintf(other_,
                                sizeof(other_),
                                "%.*s.%s-%.8s.tmp",
                                static_cast<int>(project - folder_path_),
                                folder_path_,
                                project,
                                name + sizeof(kSoundsPrefix) - 1);
    if (t <= 0 || static_cast<size_t>(t) >= sizeof(other_) ||
        !Join(path_, sizeof(path_), folder_path_, name) ||
        !Join(bank_, sizeof(bank_), folder_path_, "sounds.wxb")) {
        ++failed_;
        return;
    }
    FILINFO info{};
    const auto bank = f_stat(bank_, &info);
    const auto temp = f_stat(other_, &info);
    if ((bank != FR_OK && bank != FR_NO_FILE) || (temp != FR_OK && temp != FR_NO_FILE)) {
        ++failed_;
        return;
    }
    if (bank == FR_OK && temp == FR_NO_FILE) {
        Remove(path_);  // that Save committed: the new Bank and Project file match
        return;
    }
    if (bank == FR_OK && f_unlink(bank_) != FR_OK) {
        ++failed_;
        return;
    }
    Restore(path_, bank_);  // the Project file on the card still names the old Bank
}
void SaveRecovery::ProjectBackup(const char* name) {
    const char* directory = kScans[stage_].directory;
    if (RequestTemp(name)) {
        if (Join(path_, sizeof(path_), directory, name))
            Remove(path_);
        return;
    }
    if (!EndsWith(name, ".wxp.old") || !Join(path_, sizeof(path_), directory, name))
        return;
    std::snprintf(other_, sizeof(other_), "%s", path_);
    other_[std::strlen(other_) - 4] = '\0';  // drop ".old"
    FILINFO info{};
    const auto found = f_stat(other_, &info);
    if (found == FR_OK)
        Remove(path_);  // the new Project file is in place
    else if (found == FR_NO_FILE)
        Restore(path_, other_);
    else
        ++failed_;
}
void SaveRecovery::Sidecar(const char* directory, const char* name) {
    if (!EndsWith(name, ".wav.wxs") || !Join(path_, sizeof(path_), directory, name))
        return;
    std::snprintf(other_, sizeof(other_), "%s", path_);
    other_[std::strlen(other_) - 4] = '\0';  // the WAV it describes
    FILINFO info{};
    const auto found = f_stat(other_, &info);
    if (found == FR_NO_FILE)
        Remove(path_);
    else if (found != FR_OK)
        ++failed_;
}
}  // namespace WaveX::Storage
