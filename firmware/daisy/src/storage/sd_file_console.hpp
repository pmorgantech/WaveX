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
            std::snprintf(name_, sizeof(name_), "%s", info_.fname);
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
        if (!std::strncmp(args, "CREATE ", 7)) {
            Create(args + 7, seq, out, cap);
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
    // CREATE <hex path> <bytes>: a new file of that many zero bytes (at most
    // 4096), never an existing one. HIL plants Clean up card fixtures with it.
    // The FIL is a member so its sector window stays in AXI SRAM (SDMMC DMA
    // cannot reach the DTCM stack). Chunks stay under one sector so FatFs
    // copies through that window and never DMAs from the QSPI zero table.
    void Create(const char* args, int32_t seq, char* out, size_t cap) {
        char hex[2 * 255 + 1], path[256];
        unsigned long bytes = 0;
        char extra;
        if (std::sscanf(args, "%510s %lu %c", hex, &bytes, &extra) != 2 || bytes > 4096u ||
            !DecodePath(hex, path, sizeof(path)) || !std::strcmp(path, "0:/")) {
            Debug::FormatErr(seq, "path_or_command", out, cap);
            return;
        }
        auto result = Close();
        if (result == FR_OK)
            result = f_open(&file_, path, FA_CREATE_NEW | FA_WRITE);
        if (result == FR_OK) {
            static constexpr uint8_t kZeros[256]{};
            for (unsigned long left = bytes; left && result == FR_OK;) {
                const UINT n = left < sizeof(kZeros) ? UINT(left) : UINT(sizeof(kZeros));
                UINT wrote = 0;
                result = f_write(&file_, kZeros, n, &wrote);
                if (result == FR_OK && wrote != n)
                    result = FR_DENIED;  // card full
                left -= n;
            }
            const auto closed = f_close(&file_);
            if (result == FR_OK)
                result = closed;
        }
        Result(seq, result, out, cap);
    }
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
    FIL file_{};
    FILINFO info_{};
    char name_[256]{};
    uint32_t generation_ = 0;
    bool open_ = false, ready_ = false;
};
}  // namespace WaveX::Storage
