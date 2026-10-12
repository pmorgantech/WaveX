// ROM waveform tables (Voice/Preset roadmap Stage 8b): the generated data and the
// path/layout helpers. The Daisy-side registration and boot defaults are tested in
// firmware/daisy/tests/unit/audio/sfz_loader_test.cpp.
#include "audio/rom_waveforms.hpp"

#include <gtest/gtest.h>

#include "audio/rom_waveform_generator.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {
namespace Rom = WaveX::Audio::RomWaveforms;

constexpr double kPi = 3.14159265358979323846;

// Amplitude (int16 LSB) of harmonic `n` of table `index`, by a direct DFT.
double Harmonic(uint8_t index, uint32_t n) {
    static std::vector<double> cosine, sine;
    if (cosine.empty()) {
        for (uint32_t i = 0; i < Rom::kTableFrames; ++i) {
            cosine.push_back(std::cos(2.0 * kPi * i / Rom::kTableFrames));
            sine.push_back(std::sin(2.0 * kPi * i / Rom::kTableFrames));
        }
    }
    const int16_t* table = Rom::Table(index);
    double re = 0, im = 0;
    for (uint32_t k = 0; k < Rom::kTableFrames; ++k) {
        const uint32_t phase =
            static_cast<uint32_t>((static_cast<uint64_t>(n) * k) % Rom::kTableFrames);
        re += table[k] * cosine[phase];
        im += table[k] * sine[phase];
    }
    return 2.0 * std::hypot(re, im) / Rom::kTableFrames;
}

// The cap the generator documents: harmonics below 0.45 of the engine rate at the zone's
// highest key, never above the table's own Nyquist bin.
uint32_t ExpectedCap(uint8_t zone) {
    const double top = 440.0 * std::pow(2.0, (Rom::ZoneKeyHigh(zone) - 69) / 12.0);
    const double cap = std::floor(0.45 * Rom::kEngineRateHz / top);
    return static_cast<uint32_t>(cap > 1023.0 ? 1023.0 : cap);
}

TEST(RomWaveforms, ZonesCoverTheWholeKeyboardInOctaveSteps) {
    EXPECT_EQ(Rom::kZones, 11);
    EXPECT_EQ(Rom::kTableCount, 34);
    EXPECT_EQ(Rom::ZoneKeyLow(0), 0);
    for (uint8_t z = 0; z + 1 < Rom::kZones; ++z)
        EXPECT_EQ(Rom::ZoneKeyHigh(z) + 1, Rom::ZoneKeyLow(z + 1));
    EXPECT_EQ(Rom::ZoneKeyHigh(Rom::kZones - 1), 127);
    for (uint8_t key = 0; key < 128; ++key) {
        const uint8_t index = Rom::TableForKey(Rom::Wave::Saw, key);
        const uint8_t zone = Rom::TableZone(index);
        EXPECT_GE(key, Rom::ZoneKeyLow(zone));
        EXPECT_LE(key, Rom::ZoneKeyHigh(zone));
        EXPECT_EQ(Rom::TableWave(index), Rom::Wave::Saw);
    }
}

TEST(RomWaveforms, PathsRoundTripAndOnlyTheCanonicalSpellingParses) {
    char path[Rom::kMaxPathBytes];
    for (uint8_t i = 0; i < Rom::kTableCount; ++i) {
        ASSERT_TRUE(Rom::FormatPath(i, path, sizeof(path)));
        EXPECT_TRUE(Rom::IsRomPath(path));
        EXPECT_EQ(Rom::ParsePath(path), i) << path;
    }
    ASSERT_TRUE(Rom::FormatPath(Rom::TableIndex(Rom::Wave::Saw, 4), path, sizeof(path)));
    EXPECT_STREQ(path, "rom:/saw/o4");
    ASSERT_TRUE(Rom::FormatPath(Rom::TableIndex(Rom::Wave::Sine, 0), path, sizeof(path)));
    EXPECT_STREQ(path, "rom:/sine/all");
    ASSERT_TRUE(Rom::FormatPath(Rom::TableIndex(Rom::Wave::Triangle, 10), path, sizeof(path)));
    EXPECT_STREQ(path, "rom:/triangle/o10");
    for (const char* bad: {"rom:/saw/o11",
                           "rom:/saw/o04",
                           "rom:/saw",
                           "rom:/",
                           "rom:",
                           "rom:/SAW/o4",
                           "rom:/sine/o0",
                           "rom:/saw/o4/",
                           "0:/rom:/saw/o4"})
        EXPECT_EQ(Rom::ParsePath(bad), -1) << bad;
    EXPECT_TRUE(Rom::IsRomPath("rom:/anything"));  // reserved even when it names no table
    EXPECT_FALSE(Rom::IsRomPath("/rom:/saw/o4"));
    EXPECT_FALSE(Rom::IsRomPath(nullptr));
    EXPECT_FALSE(Rom::FormatPath(Rom::kTableCount, path, sizeof(path)));
    char tiny[8];
    EXPECT_FALSE(Rom::FormatPath(0, tiny, sizeof(tiny)));
}

TEST(RomWaveforms, EveryTablePeaksAtMinusOneDbfs) {
    const int expected = static_cast<int>(std::lround(32767.0 * std::pow(10.0, -1.0 / 20.0)));
    for (uint8_t i = 0; i < Rom::kTableCount; ++i) {
        int peak = 0;
        for (uint32_t k = 0; k < Rom::kTableFrames; ++k)
            peak = std::max(peak, std::abs(static_cast<int>(Rom::Table(i)[k])));
        EXPECT_NEAR(peak, expected, 1) << "table " << int(i);
    }
}

TEST(RomWaveforms, HarmonicCapsFollowTheHighestNoteOfEachZone) {
    EXPECT_EQ(Rom::kTableHarmonics[0], 1);  // sine
    for (uint8_t wave = 1; wave < Rom::kWaveCount; ++wave)
        for (uint8_t z = 0; z < Rom::kZones; ++z) {
            const uint8_t index = Rom::TableIndex(static_cast<Rom::Wave>(wave), z);
            EXPECT_EQ(Rom::kTableHarmonics[index], ExpectedCap(z)) << int(index);
            EXPECT_LE(Rom::kTableHarmonics[index], 1023);
        }
    EXPECT_EQ(Rom::kTableHarmonics[Rom::TableIndex(Rom::Wave::Saw, 0)], 1023);
    EXPECT_EQ(Rom::kTableHarmonics[Rom::TableIndex(Rom::Wave::Saw, 10)], 1);
}

// No energy above the zone's cap (beyond int16 rounding noise), and the harmonics below
// it carry the waveform's own series.
TEST(RomWaveforms, NoHarmonicSitsAboveTheZoneCap) {
    const double noise_floor = 2.0;  // LSB; rounding noise is ~0.02 per bin
    for (uint8_t i = 0; i < Rom::kTableCount; ++i) {
        const uint32_t cap = Rom::kTableHarmonics[i];
        for (uint32_t n = cap + 1; n < Rom::kTableFrames / 2; n += (n < cap + 8 ? 1 : 13))
            ASSERT_LT(Harmonic(i, n), noise_floor) << "table " << int(i) << " harmonic " << n;
        ASSERT_GT(Harmonic(i, 1), 1000.0) << "table " << int(i);
    }
}

TEST(RomWaveforms, EachWaveHasItsSeries) {
    const uint8_t saw = Rom::TableIndex(Rom::Wave::Saw, 4);  // 87 harmonics
    const uint8_t square = Rom::TableIndex(Rom::Wave::Square, 4);
    const uint8_t tri = Rom::TableIndex(Rom::Wave::Triangle, 4);
    // Saw: every harmonic, 1/n.
    for (uint32_t n = 2; n <= 8; ++n)
        EXPECT_NEAR(Harmonic(saw, n) / Harmonic(saw, 1), 1.0 / n, 0.01) << n;
    // Square: odd harmonics only, 1/n.
    for (uint32_t n = 2; n <= 8; n += 2)
        EXPECT_LT(Harmonic(square, n), 2.0) << n;
    for (uint32_t n = 3; n <= 9; n += 2)
        EXPECT_NEAR(Harmonic(square, n) / Harmonic(square, 1), 1.0 / n, 0.01) << n;
    // Triangle: odd harmonics, 1/n^2, alternating sign (the signs show in the samples).
    for (uint32_t n = 2; n <= 8; n += 2)
        EXPECT_LT(Harmonic(tri, n), 2.0) << n;
    for (uint32_t n = 3; n <= 9; n += 2)
        EXPECT_NEAR(Harmonic(tri, n) / Harmonic(tri, 1), 1.0 / (n * n), 0.002) << n;
    const int16_t* t = Rom::Table(tri);
    EXPECT_GT(t[Rom::kTableFrames / 4], 29000);       // rises to the peak at a quarter
    EXPECT_LT(t[3 * Rom::kTableFrames / 4], -29000);  // and the trough at three quarters
    EXPECT_EQ(t[0], 0);
    // A cycle has no DC.
    for (uint8_t i = 0; i < Rom::kTableCount; ++i) {
        int64_t sum = 0;
        for (uint32_t k = 0; k < Rom::kTableFrames; ++k)
            sum += Rom::Table(i)[k];
        EXPECT_LT(static_cast<double>(std::llabs(sum)) / Rom::kTableFrames, 2.0) << int(i);
    }
}

// Playback ratio as the voice computes it: (rate / engine rate) * 2^((note - root) / 12),
// in float. Every key must land within 0.1 cent of 12-TET, A4 on 440 Hz.
TEST(RomWaveforms, PitchIsExactWithinATenthOfACentOnEveryKey) {
    const float rate_ratio =
        static_cast<float>(Rom::kSampleRateHz) / static_cast<float>(Rom::kEngineRateHz);
    double worst = 0;
    for (int note = 0; note < 128; ++note) {
        const float key_ratio = std::pow(2.0f, static_cast<float>(note - Rom::kRootNote) / 12.0f);
        const double hz = double(rate_ratio * key_ratio) * Rom::kEngineRateHz / Rom::kTableFrames;
        const double exact = 440.0 * std::pow(2.0, (note - 69) / 12.0);
        const double cents = 1200.0 * std::log2(hz / exact);
        worst = std::max(worst, std::fabs(cents));
        EXPECT_LT(std::fabs(cents), 0.1) << "note " << note;
    }
    const float a4 = rate_ratio * std::pow(2.0f, static_cast<float>(69 - Rom::kRootNote) / 12.0f);
    EXPECT_NEAR(double(a4) * Rom::kEngineRateHz / Rom::kTableFrames, 440.0, 0.01);
    EXPECT_LT(worst, 0.01);  // float rounding only; the metadata itself is exact
    // The metadata is exact: A0 root, 27.5 Hz * 2048 frames.
    EXPECT_EQ(Rom::kSampleRateHz, 27.5 * Rom::kTableFrames);
}

// The SRAM debug image builds the tables at boot with the C++ generator. It must be the
// script's algorithm: every sample of every table within one LSB of the baked table.
TEST(RomWaveformGenerator, MatchesTheScriptTablesWithinOneLsb) {
    static WaveX::Audio::RomWaveforms::Generator::Workspace ws;
    WaveX::Audio::RomWaveforms::Generator::Prepare(ws);
    std::vector<int16_t> out(Rom::kTableFrames);
    int worst = 0;
    uint32_t exact = 0, total = 0;
    for (uint8_t index = 0; index < Rom::kTableCount; ++index) {
        ASSERT_TRUE(WaveX::Audio::RomWaveforms::Generator::Generate(index, out.data(), ws));
        const int16_t* baked = Rom::Table(index);
        for (uint32_t k = 0; k < Rom::kTableFrames; ++k) {
            const int diff = std::abs(int(out[k]) - int(baked[k]));
            EXPECT_LE(diff, 1) << "table " << int(index) << " frame " << k;
            worst = std::max(worst, diff);
            exact += diff == 0;
            ++total;
        }
    }
    RecordProperty("worst_lsb", worst);
    RecordProperty("exact_percent", int(100.0 * exact / total));
}

TEST(RomWaveformGenerator, HarmonicCapsMatchTheScript) {
    for (uint8_t z = 0; z < Rom::kZones; ++z)
        for (Rom::Wave wave: {Rom::Wave::Triangle, Rom::Wave::Saw, Rom::Wave::Square})
            EXPECT_EQ(WaveX::Audio::RomWaveforms::Generator::HarmonicCap(z),
                      Rom::kTableHarmonics[Rom::TableIndex(wave, z)])
                << int(z);
}

TEST(RomWaveformGenerator, RejectsAnIndexPastTheLastTable) {
    static WaveX::Audio::RomWaveforms::Generator::Workspace ws;
    int16_t out[Rom::kTableFrames];
    EXPECT_FALSE(WaveX::Audio::RomWaveforms::Generator::Generate(Rom::kTableCount, out, ws));
}

}  // namespace
