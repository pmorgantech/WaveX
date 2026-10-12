#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace wavex_ui {

// The console owns the immutable RLE bytes for this call. The sink must copy
// each complete, newline-free line before returning true. Stop at the first
// refused line: an incomplete frame must never acquire a successful END.
template <typename WriteLine>
bool WriteScreenshotFrame(const uint8_t* data,
                          size_t len,
                          uint32_t width,
                          uint32_t height,
                          uint32_t crc,
                          WriteLine write_line) {
    char marker[128];
    std::snprintf(marker,
                  sizeof(marker),
                  "=== WAVEX SCREENSHOT BEGIN w=%lu h=%lu fmt=rgb565 enc=rle+b64 len=%zu ===",
                  static_cast<unsigned long>(width),
                  static_cast<unsigned long>(height),
                  len);
    if (!write_line(marker))
        return false;

    static constexpr char table[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char line[89];  // 88 characters = 66 input bytes.
    size_t used = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t value = static_cast<uint32_t>(data[i]) << 16;
        const size_t remaining = len - i;
        if (remaining > 1)
            value |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (remaining > 2)
            value |= data[i + 2];
        line[used++] = table[(value >> 18) & 0x3F];
        line[used++] = table[(value >> 12) & 0x3F];
        line[used++] = remaining > 1 ? table[(value >> 6) & 0x3F] : '=';
        line[used++] = remaining > 2 ? table[value & 0x3F] : '=';
        if (used == 88) {
            line[used] = '\0';
            if (!write_line(line))
                return false;
            used = 0;
        }
    }
    if (used != 0) {
        line[used] = '\0';
        if (!write_line(line))
            return false;
    }
    std::snprintf(marker,
                  sizeof(marker),
                  "=== WAVEX SCREENSHOT END crc=%08lx ===",
                  static_cast<unsigned long>(crc));
    return write_line(marker);
}

}  // namespace wavex_ui
