#pragma once

#include "debug/console_command.h"
#include "ff.h"

#include <cstdio>
#include <cstring>

namespace WaveX::Storage {
// Debug-only, foreground directory cursor. One entry/operation per command;
// the host owns the inventory and deletion manifest. No recursive device job.
class SdFileConsole {
   public:
    void Command(const char* args, int32_t seq, uint32_t generation, char* out, size_t cap) {
        using namespace Debug;
        if (generation_ != generation) {
            open_ = ready_ = false;  // never close an object from removed media
            generation_ = generation;
        }
        if (!std::strcmp(args, "CLOSE")) {
            Result(seq, Close(), out, cap);
            return;
        }
        if (!std::strcmp(args, "NEXT")) {
            if (!open_) {
                FormatErr(seq, "directory_closed", out, cap);
                return;
            }
            info_ = {};
#if defined(FF_USE_LFN) && FF_USE_LFN
            info_.lfname = name_;
            info_.lfsize = sizeof(name_);
            name_[0] = 0;
#endif
            const auto result = f_readdir(&directory_, &info_);
            ready_ = result == FR_OK && info_.fname[0];
            if (!ready_) {
                const auto closed = Close();
                std::snprintf(out,
                              cap,
                              "WAVEX-DBG: %ld OK result=%u end=1",
                              static_cast<long>(seq),
                              unsigned(result == FR_OK ? closed : result));
                return;
            }
#if defined(FF_USE_LFN) && FF_USE_LFN
            if (!name_[0])
                std::snprintf(name_, sizeof(name_), "%s", info_.fname);
#else
            std::snprintf(name_, sizeof(name_), "%s", info_.fname);
#endif
            char hex[161];
            NameChunk(0, hex);
            std::snprintf(out,
                          cap,
                          "WAVEX-DBG: %ld OK result=0 end=0 dir=%u size=%lu len=%u hex=%s",
                          static_cast<long>(seq),
                          unsigned((info_.fattrib & AM_DIR) != 0),
                          static_cast<unsigned long>(info_.fsize),
                          unsigned(std::strlen(name_)),
                          hex);
            return;
        }
        unsigned offset;
        char extra;
        if (std::sscanf(args, "NAME %u %c", &offset, &extra) == 1) {
            const auto length = std::strlen(name_);
            if (!ready_ || offset >= length) {
                FormatErr(seq, "entry_or_offset", out, cap);
                return;
            }
            char hex[161];
            NameChunk(offset, hex);
            std::snprintf(out, cap, "WAVEX-DBG: %ld OK hex=%s", static_cast<long>(seq), hex);
            return;
        }
        const bool opening = !std::strncmp(args, "OPEN ", 5);
        const bool unlinking = !std::strncmp(args, "UNLINK ", 7);
        const bool stat = !std::strncmp(args, "STAT ", 5);
        char path[256];
        if ((!opening && !unlinking && !stat) ||
            !DecodePath(args + (unlinking ? 7 : 5), path, sizeof(path)) ||
            (unlinking && !std::strcmp(path, "0:/"))) {
            FormatErr(seq, "path_or_command", out, cap);
            return;
        }
        if (stat) {
            FILINFO info{};
            const auto result = f_stat(path, &info);
            std::snprintf(out,
                          cap,
                          "WAVEX-DBG: %ld OK result=%u dir=%u size=%lu",
                          static_cast<long>(seq),
                          unsigned(result),
                          unsigned((info.fattrib & AM_DIR) != 0),
                          static_cast<unsigned long>(info.fsize));
            return;
        }
        auto result = Close();
        if (result == FR_OK) {
            result = opening ? f_opendir(&directory_, path) : f_unlink(path);
            open_ = opening && result == FR_OK;
        }
        Result(seq, result, out, cap);
    }

   private:
    void NameChunk(size_t offset, char (&hex)[161]) const {
        size_t n = 0;
        const auto length = std::strlen(name_);
        for (; n < 80 && offset + n < length; ++n) {
            const auto c = static_cast<unsigned char>(name_[offset + n]);
            hex[2 * n] = "0123456789abcdef"[c >> 4];
            hex[2 * n + 1] = "0123456789abcdef"[c & 15];
        }
        hex[2 * n] = 0;
    }
    static bool DecodePath(const char* hex, char* path, size_t cap) {
        const auto n = Debug::ParseHexBytes(hex, reinterpret_cast<uint8_t*>(path), cap - 1);
        if (n < 3)
            return false;
        path[n] = 0;
        if (std::strlen(path) != n || std::strncmp(path, "0:/", 3))
            return false;
        for (size_t i = 3; i < n; ++i) {
            if (static_cast<unsigned char>(path[i]) < 32 || path[i] == '\\' || path[i] == ':')
                return false;
            if (path[i - 1] == '/' &&
                (path[i] == '/' || (path[i] == '.' && (!path[i + 1] || path[i + 1] == '/' ||
                                                       (path[i + 1] == '.' &&
                                                        (!path[i + 2] || path[i + 2] == '/'))))))
                return false;
        }
        return n == 3 || path[n - 1] != '/';
    }
    FRESULT Close() {
        const auto result = open_ ? f_closedir(&directory_) : FR_OK;
        open_ = ready_ = false;
        return result;
    }
    static void Result(int32_t seq, FRESULT result, char* out, size_t cap) {
        std::snprintf(
            out, cap, "WAVEX-DBG: %ld OK result=%u", static_cast<long>(seq), unsigned(result));
    }
    DIR directory_{};
    FILINFO info_{};
    char name_[256]{};
    uint32_t generation_ = 0;
    bool open_ = false, ready_ = false;
};
}  // namespace WaveX::Storage
