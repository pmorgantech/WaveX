// A read cursor over a resident PCM table, in the file-offset space of a WAV.
//
// A `rom:` waveform has no card file (Voice/Preset roadmap Stage 8b), but audition streams
// through the same refill code as a card WAV. That code speaks file offsets (f_tell,
// f_lseek, f_read), so this cursor stands in for the FIL: the virtual WAV's data chunk
// starts at `data_start` and holds `size` bytes of PCM at `pcm`. Reads past the end return
// short, like a file; reads or seeks before the data chunk are errors.
//
// HAL-free; host-tested (tests/unit/audio/memory_wav_stream_test.cpp).
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace WaveX {
namespace AudioEngine {

struct MemoryWavStream {
    const uint8_t* pcm = nullptr;
    uint32_t size = 0;
    uint32_t data_start = 0;
    uint32_t position = 0;  // file offset

    bool Active() const { return pcm != nullptr; }

    void Open(const void* table, uint32_t bytes, uint32_t data_offset) {
        pcm = static_cast<const uint8_t*>(table);
        size = bytes;
        data_start = data_offset;
        position = data_offset;
    }

    /// False when `offset` is outside [data_start, data_start + size].
    bool Seek(uint32_t offset) {
        if (offset < data_start || offset - data_start > size)
            return false;
        position = offset;
        return true;
    }

    /// Copies up to `bytes` from the cursor; `*done` is how many were available.
    bool Read(void* out, uint32_t bytes, uint32_t* done) {
        if (!pcm || position < data_start || position - data_start > size)
            return false;
        const uint32_t at = position - data_start;
        *done = std::min(bytes, size - at);
        std::memcpy(out, pcm + at, *done);
        position += *done;
        return true;
    }
};

}  // namespace AudioEngine
}  // namespace WaveX
