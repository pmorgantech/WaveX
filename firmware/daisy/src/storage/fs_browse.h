#pragma once

#include "ff.h"
#include "spi_protocol/protocol.h"

#include <cstddef>
#include <cstdint>

namespace WaveX {
namespace Storage {

struct FileEntry {
    uint8_t is_dir;       // 1 if directory, 0 if file
    uint32_t size_bytes;  // file size (0 for directories)
    char name[48];        // base name (no path), UTF-8 truncated
};

// List directory entries starting at start_index (for pagination).
// - path: directory to list (e.g., "/" or "/SOUNDS").
// - out: array of FileEntry to fill (max elements = max_entries).
// - max_entries: capacity of out array.
// - total_count: returns total number of entries in directory (excluding . and ..).
// - start_index: first entry index to return.
// - entries_written: returns actual number of entries written to out array.
// Returns true on success.
bool ListDir(const char* path,
             FileEntry* out,
             size_t max_entries,
             size_t& total_count,
             size_t start_index,
             size_t& entries_written,
             Protocol::BrowseFilter filter = Protocol::BrowseFilter::All);

// ListDir in bounded steps, so a large directory does not stall the main loop
// (an 86 ms scan of 1,289 non-matching entries underran a streaming audition).
// The directory stays open between Step calls; a remount invalidates it and
// the next Step fails the listing. Same counting and window as ListDir.
class DirScan {
   public:
    // False when the arguments are invalid or the directory cannot be opened.
    bool Begin(const char* path,
               FileEntry* out,
               size_t max_entries,
               size_t start_index,
               Protocol::BrowseFilter filter);
    // Reads at most `budget` directory entries. True once the listing has
    // finished, successfully or not; Ok() then tells which.
    bool Step(size_t budget);
    void Cancel();
    bool Active() const { return open_; }
    bool Ok() const { return ok_; }
    size_t Total() const { return total_; }
    size_t Written() const { return written_; }

   private:
    void Finish(bool ok);

    DIR dir_{};
    FileEntry* out_ = nullptr;
    size_t max_entries_ = 0;
    size_t start_index_ = 0;
    size_t total_ = 0;
    size_t written_ = 0;
    Protocol::BrowseFilter filter_ = Protocol::BrowseFilter::All;
    bool open_ = false;
    bool ok_ = false;
};

}  // namespace Storage
}  // namespace WaveX
