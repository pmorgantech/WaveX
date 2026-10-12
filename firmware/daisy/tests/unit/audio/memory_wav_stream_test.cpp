// The cursor an audition of a `rom:` waveform streams from instead of a card file
// (Voice/Preset roadmap Stage 8b follow-up).
#include "audio/memory_wav_stream.hpp"

#include <gtest/gtest.h>

#include "audio/rom_waveforms.hpp"
#include <cstring>
#include <vector>

namespace {
using WaveX::AudioEngine::MemoryWavStream;
namespace Rom = WaveX::Audio::RomWaveforms;

constexpr uint32_t kDataStart = 44;  // the virtual WAV's header length

MemoryWavStream OpenSaw() {
    MemoryWavStream stream;
    stream.Open(Rom::Table(Rom::TableIndex(Rom::Wave::Saw, 4)), Rom::kTableBytes, kDataStart);
    return stream;
}

TEST(MemoryWavStream, StartsAtTheDataChunkAndNeverTouchesACard) {
    MemoryWavStream stream;
    EXPECT_FALSE(stream.Active());
    stream = OpenSaw();
    EXPECT_TRUE(stream.Active());
    EXPECT_EQ(stream.position, kDataStart);
}

TEST(MemoryWavStream, ReadsTheWholeTableInChunks) {
    MemoryWavStream stream = OpenSaw();
    std::vector<uint8_t> out(Rom::kTableBytes);
    uint32_t total = 0;
    while (total < out.size()) {
        uint32_t done = 0;
        ASSERT_TRUE(stream.Read(out.data() + total, 1000, &done));
        ASSERT_GT(done, 0u);
        total += done;
    }
    EXPECT_EQ(total, Rom::kTableBytes);
    EXPECT_EQ(
        std::memcmp(out.data(), Rom::Table(Rom::TableIndex(Rom::Wave::Saw, 4)), Rom::kTableBytes),
        0);
    EXPECT_EQ(stream.position, kDataStart + Rom::kTableBytes);
}

TEST(MemoryWavStream, ReadsPastTheEndComeBackShort) {
    MemoryWavStream stream = OpenSaw();
    ASSERT_TRUE(stream.Seek(kDataStart + Rom::kTableBytes - 6));
    uint8_t out[16] = {};
    uint32_t done = 99;
    ASSERT_TRUE(stream.Read(out, sizeof(out), &done));
    EXPECT_EQ(done, 6u);
    ASSERT_TRUE(stream.Read(out, sizeof(out), &done));  // at the end: 0 bytes, still OK
    EXPECT_EQ(done, 0u);
}

TEST(MemoryWavStream, SeekRewindsForLoopsAndRefusesOutsideTheData) {
    MemoryWavStream stream = OpenSaw();
    uint8_t first[8], again[8];
    uint32_t done = 0;
    ASSERT_TRUE(stream.Read(first, sizeof(first), &done));
    ASSERT_TRUE(stream.Seek(kDataStart));  // the loop rewind
    ASSERT_TRUE(stream.Read(again, sizeof(again), &done));
    EXPECT_EQ(std::memcmp(first, again, sizeof(first)), 0);
    EXPECT_TRUE(stream.Seek(kDataStart + 100));
    EXPECT_EQ(stream.position, kDataStart + 100);
    EXPECT_FALSE(stream.Seek(kDataStart - 1));
    EXPECT_FALSE(stream.Seek(kDataStart + Rom::kTableBytes + 1));
    EXPECT_EQ(stream.position, kDataStart + 100);  // a refused seek leaves the cursor
}

TEST(MemoryWavStream, AnInactiveStreamRefusesReads) {
    MemoryWavStream stream;
    uint8_t out[4];
    uint32_t done = 0;
    EXPECT_FALSE(stream.Read(out, sizeof(out), &done));
}

}  // namespace
