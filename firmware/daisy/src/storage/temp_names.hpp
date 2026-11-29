#pragma once
#include <cstddef>
#include <cstring>

namespace WaveX::Storage::TempNames {
// The names WaveX's save jobs give their temporaries. Mount recovery
// (save_recovery.hpp) and Clean up card (card_cleanup_job.hpp) both read them,
// so a writer that adds a name updates one place.
inline bool Hex(const char* s, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        const char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
            return false;
    }
    return true;
}
inline bool EndsWith(const char* s, const char* suffix) {
    const size_t n = std::strlen(s), m = std::strlen(suffix);
    return n >= m && std::strcmp(s + n - m, suffix) == 0;
}
// "<anything>-<8 hex>.tmp": every per-request temp the save jobs write.
inline bool RequestTemp(const char* name) {
    const size_t n = std::strlen(name);
    return n >= 14 && EndsWith(name, ".tmp") && name[n - 13] == '-' && Hex(name + n - 12, 8);
}
// The recorder's "<8 hex>.tmp" and "<8 hex>.met", and the SD write probe's
// "wx<6 hex>.tmp".
inline bool RecorderTemp(const char* name) {
    if (std::strlen(name) != 12)
        return false;
    if (Hex(name, 8) && (EndsWith(name, ".tmp") || EndsWith(name, ".met")))
        return true;
    return name[0] == 'w' && name[1] == 'x' && Hex(name + 2, 6) && EndsWith(name, ".tmp");
}
// A Voice snapshot's "<name>.wxv.tmp".
inline bool VoiceTemp(const char* name) {
    return EndsWith(name, ".wxv.tmp");
}
// A USB import's ".usb-<8 hex>.part".
inline bool ImportTemp(const char* name) {
    return std::strlen(name) == 18 && std::strncmp(name, ".usb-", 5) == 0 && Hex(name + 5, 8) &&
           EndsWith(name, ".part");
}
}  // namespace WaveX::Storage::TempNames
