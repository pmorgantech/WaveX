#include "fs_browse.h"

#include <strings.h>  // for strcasecmp

#include "ff.h"

#include <cstdint>
#include <cstring>

namespace WaveX {
namespace Storage {

static bool is_dot_entry(const char* name) {
    // Ancestor navigation belongs to the frontend breadcrumb.
    return std::strcmp(name, ".") == 0 || std::strcmp(name, "..") == 0;
}

bool DirScan::Begin(const char* path,
                    FileEntry* out,
                    size_t max_entries,
                    size_t start_index,
                    Protocol::BrowseFilter filter) {
    Cancel();
    total_ = written_ = 0;
    ok_ = false;
    if (!path || !out || max_entries == 0 || !Protocol::BrowseFilterValid(filter))
        return false;
    if (f_opendir(&dir_, path) != FR_OK)
        return false;
    out_ = out;
    max_entries_ = max_entries;
    start_index_ = start_index;
    filter_ = filter;
    open_ = true;
    return true;
}

bool DirScan::Step(size_t budget) {
    if (!open_)
        return true;
    FILINFO fno;
    for (size_t reads = 0; reads < budget; ++reads) {
        if (f_readdir(&dir_, &fno) != FR_OK) {
            // A mid-directory read error is NOT end-of-directory: finishing
            // as a success would hand the caller a silently truncated listing
            // presented as complete.
            Finish(false);
            return true;
        }
        if (!fno.fname[0]) {
            Finish(true);
            return true;
        }
        const char* name = fno.fname;
        if (is_dot_entry(name))
            continue;

        const bool is_dir = (fno.fattrib & AM_DIR) != 0;
        // Portable Banks keep WAVs in same-named folders beside their .wxb, and
        // Projects keep sounds in same-named folders beside their .wxp. Those
        // folders are not saved-file choices and must not consume the 500-file
        // listing budget or hide the final saved files.
        if ((is_dir && !Protocol::BrowseFilterListsFilesOnly(filter_)) ||
            (!is_dir && Protocol::BrowseFileMatches(name, filter_))) {
            // Count up to the shared bound while retaining only the
            // requested window: no second full-directory array.
            if (total_ >= start_index_ && written_ < max_entries_) {
                auto& entry = out_[written_++];
                entry.is_dir = is_dir;
                entry.size_bytes = is_dir ? 0u : static_cast<uint32_t>(fno.fsize);
                std::strncpy(entry.name, name, sizeof(entry.name) - 1);
                entry.name[sizeof(entry.name) - 1] = '\0';
            }
            ++total_;
        }

        // The bounded listing is full: further f_readdir() calls would only be
        // discarded, but each one still does real SD I/O on the main loop
        // (shared with the WAV streaming ring buffer). Stop scanning here
        // instead of walking the rest of a large directory.
        if (total_ >= Protocol::BROWSE_DIRECTORY_ENTRY_LIMIT) {
            Finish(true);
            return true;
        }
    }
    return false;
}

void DirScan::Cancel() {
    if (open_)
        f_closedir(&dir_);
    open_ = false;
}

void DirScan::Finish(bool ok) {
    Cancel();
    ok_ = ok;
    if (!ok)
        total_ = written_ = 0;
}

bool ListDir(const char* path,
             FileEntry* out,
             size_t max_entries,
             size_t& total_count,
             size_t start_index,
             size_t& entries_written,
             Protocol::BrowseFilter filter) {
    DirScan scan;
    const bool opened = scan.Begin(path, out, max_entries, start_index, filter);
    if (opened)
        scan.Step(SIZE_MAX);
    total_count = scan.Total();
    entries_written = scan.Written();
    return opened && scan.Ok();
}

}  // namespace Storage
}  // namespace WaveX
