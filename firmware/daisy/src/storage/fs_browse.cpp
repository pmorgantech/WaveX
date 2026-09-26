#include "fs_browse.h"

#include <strings.h>  // for strcasecmp

#include "ff.h"

#include <cstring>

namespace WaveX {
namespace Storage {

static bool is_dot_entry(const char* name) {
    // Only filter "." entries, allow ".." entries for navigation
    return (name[0] == '.' && name[1] == '\0');
}

bool ListDir(const char* path,
             FileEntry* out,
             size_t max_entries,
             size_t& total_count,
             size_t start_index,
             size_t& entries_written,
             Protocol::BrowseFilter filter) {
    if (!path || !out || max_entries == 0 || !Protocol::BrowseFilterValid(filter)) {
        total_count = 0;
        entries_written = 0;
        return false;
    }

    DIR dir;
    FILINFO fno;
#if defined(FF_USE_LFN) && FF_USE_LFN
    char lfn_buf[256];
    fno.lfname = lfn_buf;
    fno.lfsize = sizeof(lfn_buf);
#endif

    FRESULT fr = f_opendir(&dir, path);
    if (fr != FR_OK) {
        total_count = 0;
        entries_written = 0;
        return false;
    }

    // Check if we're at root directory (need to manually add ".." when not at root)
    bool is_root =
        (strcmp(path, "/") == 0 || strlen(path) == 0 || (path[0] == '/' && strlen(path) == 1));

    // Count up to the shared bound while retaining only the requested window.
    // No second full-directory array: the caller owns any persistent index.
    size_t all_count = 0;
    size_t written = 0;
    auto append = [&](bool is_dir, uint32_t bytes, const char* name) {
        const size_t index = all_count++;
        if (index < start_index || written == max_entries)
            return;
        auto& entry = out[written++];
        entry.is_dir = is_dir;
        entry.size_bytes = bytes;
        std::strncpy(entry.name, name, sizeof(entry.name) - 1);
        entry.name[sizeof(entry.name) - 1] = '\0';
    };

    // Manually insert ".." entry at the beginning if not at root
    // FatFS may not always return ".." entries reliably
    if (!is_root && filter != Protocol::BrowseFilter::Banks &&
        all_count < Protocol::BROWSE_DIRECTORY_ENTRY_LIMIT) {
        append(true, 0, "..");
    }

    bool read_error = false;

    for (;;) {
        fr = f_readdir(&dir, &fno);
        if (fr != FR_OK) {
            // A mid-directory read error is NOT end-of-directory: returning
            // true here would hand the caller a silently truncated listing
            // presented as complete.
            read_error = true;
            break;
        }
        if (!fno.fname[0])
            break;
#if defined(FF_USE_LFN) && FF_USE_LFN
        const char* name = (fno.lfname && fno.lfname[0]) ? fno.lfname : fno.fname;
#else
        const char* name = fno.fname;
#endif
        if (is_dot_entry(name))
            continue;

        // Always skip a filesystem-returned "..": non-root listings get one
        // inserted manually above, and at root there is no parent to
        // navigate to (real FAT never returns dot entries at root, but the
        // contract shouldn't depend on that).
        if (strcmp(name, "..") == 0) {
            continue;
        }

        bool is_dir = (fno.fattrib & AM_DIR) ? true : false;
        // Portable Banks keep WAVs in same-named folders beside their .wxb.
        // Those folders are not Bank choices and must not consume the 500-file
        // listing budget or hide the final saved Banks.
        if ((is_dir && filter != Protocol::BrowseFilter::Banks) ||
            (!is_dir && Protocol::BrowseFileMatches(name, filter))) {
            if (all_count < Protocol::BROWSE_DIRECTORY_ENTRY_LIMIT) {  // Prevent buffer overflow
                append(is_dir, is_dir ? 0u : static_cast<uint32_t>(fno.fsize), name);
            }
        }

        // The bounded listing is full: further f_readdir() calls would only be
        // discarded, but each one still does real SD I/O on the main loop
        // (shared with the WAV streaming ring buffer). Stop scanning here
        // instead of walking the rest of a large directory.
        if (all_count >= Protocol::BROWSE_DIRECTORY_ENTRY_LIMIT)
            break;
    }
    f_closedir(&dir);

    if (read_error) {
        total_count = 0;
        entries_written = 0;
        return false;
    }

    total_count = all_count;

    entries_written = written;
    return true;
}

}  // namespace Storage
}  // namespace WaveX
