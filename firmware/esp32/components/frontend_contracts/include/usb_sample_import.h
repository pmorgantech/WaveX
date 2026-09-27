#pragma once
#include <cstdint>

namespace wavex_usb {
constexpr unsigned kPageEntries = 8;
struct Entry {
    char name[64]{};
    bool directory = false;
};
enum class State : uint8_t { Disabled, Waiting, Scanning, Ready, Importing, Done, Failed, Unknown };
struct Snapshot {
    uint32_t revision = 0, received = 0, total = 0;
    State state = State::Disabled;
    uint8_t error = 0, count = 0;
    bool more = false;
    uint16_t page = 0;
    char path[256]{};
    char filename[64]{};
    Entry entries[kPageEntries]{};
};
Snapshot ReadImport();
// UI submits one immutable action; worker owns paths, USB, files and link I/O.
bool BrowseImport(const char* path, uint16_t page = 0);
bool SelectImport(uint32_t revision, uint8_t index);
bool CancelImport();
}  // namespace wavex_usb
