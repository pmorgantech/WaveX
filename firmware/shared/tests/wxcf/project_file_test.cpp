#include "wxcf/project_file.hpp"

#include <gtest/gtest.h>

#include <cstdio>
#include <limits>
#include <memory>
#include <vector>

namespace {
using namespace WaveX;
using ProjectFile::Result;
struct Memory {
    std::vector<uint8_t> bytes;
    size_t position = 0, transferred = 0, fail_at = SIZE_MAX;
    static bool Read(void* ctx, void* dest, size_t n) {
        auto& m = *static_cast<Memory*>(ctx);
        if (m.position + n > m.bytes.size() || m.position + n > m.fail_at)
            return false;
        std::memcpy(dest, m.bytes.data() + m.position, n);
        m.position += n;
        m.transferred += n;
        return true;
    }
    static bool Write(void* ctx, const void* data, size_t n) {
        auto& m = *static_cast<Memory*>(ctx);
        if (m.bytes.size() + n > m.fail_at)
            return false;
        const auto* b = static_cast<const uint8_t*>(data);
        m.bytes.insert(m.bytes.end(), b, b + n);
        m.transferred += n;
        return true;
    }
    static bool Eof(void* ctx) {
        auto& m = *static_cast<Memory*>(ctx);
        return m.position == m.bytes.size();
    }
    Wxcf::IoContext Io() { return {this, Read, Write, Eof}; }
};
std::unique_ptr<Sequencer::Project> Example() {
    auto p = std::make_unique<Sequencer::Project>();
    std::strcpy(p->name, "Night set");
    std::strcpy(p->sounds, "sounds.wxb");
    p->active_pattern = 127;
    p->selected_song = 15;
    p->patterns[127].used = true;
    std::strcpy(p->patterns[127].name, "Hidden");
    p->patterns[127].pattern.length = 1;
    p->patterns[127].pattern.tracks[15].steps[63].param_locks[3] = {8, 65535};
    p->patterns[127].pattern.tracks[15].steps[63].SetPad(15, 127);
    auto& song = p->songs[15];
    song.used = true;
    std::strcpy(song.name, "Set finale");
    song.tempo_bpm_x100 = 14325;
    song.length = Sequencer::kMaxSongEntries;
    for (auto& e: song.entries)
        e = {127, 255};
    auto& track = p->tracks[15];
    // Track 15 plays Preset slot 127 of the folder Bank: the Project holds no Presets.
    track.preset = 127;
    track.midi_in = 16;
    track.poly_limit = 8;
    track.priority = 255;
    track.program_change = false;
    track.mix.gain = .25f;
    track.mix.pan_offset = -1;
    track.mix.mute = true;
    p->master_gain = .75f;
    p->quantize = true;
    return p;
}
template <class Codec>
Result AdvanceAll(Codec& codec, Memory& memory) {
    Result r = Result::More;
    for (int n = 0; n < 140000 && r == Result::More; ++n) {
        memory.transferred = 0;
        r = codec.Advance();
        EXPECT_LE(memory.transferred, 280u);
    }
    return r;
}
Memory Encode(const Sequencer::Project& p) {
    Memory m;
    ProjectFile::Encoder encoder(m.Io(), p);
    EXPECT_EQ(AdvanceAll(encoder, m), Result::Done);
    return m;
}
Result Decode(Memory& m, Sequencer::Project& p) {
    m.position = 0;
    ProjectFile::Decoder decoder(m.Io(), p);
    return AdvanceAll(decoder, m);
}
size_t ChunkOffset(const Memory& m, uint16_t wanted) {
    for (size_t offset = Wxcf::kHeaderSize; offset + 8 <= m.bytes.size();) {
        const auto id = Wxcf::detail::ReadU16LE(m.bytes.data() + offset);
        const auto len = Wxcf::detail::ReadU32LE(m.bytes.data() + offset + 4);
        if (id == wanted)
            return offset;
        offset += 8 + len;
    }
    return m.bytes.size();
}
TEST(ProjectFile, AllocationOverrideSurvivesAndMalformedPoliciesAreRejected) {
    auto p = Example();
    p->tracks[15].allocation = {{Allocation::PlayMode::Mono, 4, Allocation::StealFrom::OwnOnly},
                                false};
    auto m = Encode(*p);
    auto restored = std::make_unique<Sequencer::Project>();
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    EXPECT_EQ(restored->tracks[15].allocation, p->tracks[15].allocation);
    const auto valid_bytes = m.bytes;
    for (size_t offset = Wxcf::kHeaderSize; offset < m.bytes.size();) {
        const auto* b = valid_bytes.data() + offset;
        const auto id = Wxcf::detail::ReadU16LE(b);
        const auto len = Wxcf::detail::ReadU32LE(b + 4);
        if (id == 0x10f) {
            for (const auto field: {17u, 18u, 19u}) {
                m.bytes = valid_bytes;
                m.bytes[offset + 8 + field] = 9;
                EXPECT_EQ(Decode(m, *restored), Result::Invalid);
            }
            m.bytes = valid_bytes;
            break;
        }
        offset += 8 + len;
    }
}
TEST(ProjectFile, RoundTripSparsePatternsSongsAndSessionSettings) {
    auto p = Example();
    auto m = Encode(*p);
    auto restored = std::make_unique<Sequencer::Project>();
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    EXPECT_STREQ(restored->sounds, "sounds.wxb");
    EXPECT_EQ(restored->tracks[15].preset, 127);
    EXPECT_EQ(restored->tracks[0].preset, kNoPreset);
    EXPECT_EQ(restored->tracks[15].midi_in, 16);
    EXPECT_EQ(restored->tracks[15].poly_limit, 8);
    EXPECT_EQ(restored->tracks[15].priority, 255);
    EXPECT_FALSE(restored->tracks[15].program_change);
    EXPECT_TRUE(restored->tracks[15].mix.mute);
    EXPECT_FLOAT_EQ(restored->tracks[15].mix.gain, .25f);
    EXPECT_FLOAT_EQ(restored->tracks[15].mix.pan_offset, -1);
    EXPECT_FLOAT_EQ(restored->master_gain, .75f);
    EXPECT_TRUE(restored->quantize);
    EXPECT_FALSE(restored->patterns[0].used);
    EXPECT_EQ(restored->patterns[127].pattern.length, 1);
    EXPECT_EQ(restored->patterns[127].pattern.tracks[15].steps[63].PadVelocity(15), 127);
    EXPECT_EQ(restored->patterns[127].pattern.tracks[15].steps[63].pad_mask, 1u << 15);
    EXPECT_EQ(restored->patterns[127].pattern.tracks[15].steps[63].param_locks[3].value, 65535);
    EXPECT_EQ(restored->songs[15].tempo_bpm_x100, 14325);
    EXPECT_EQ(restored->songs[15].entries[127].pattern, 127);
    EXPECT_EQ(restored->songs[15].entries[127].repeats, 255);
    // 128 Patterns of 52 KB each: 7.33 MiB resident in SDRAM (5.33 MiB before the
    // Stage 4 pad data). The file bound below must stay above the full image.
    EXPECT_LT(sizeof(Sequencer::Project), 8u * 1024u * 1024u);
}
// Project 4.0 (Stage 7c) carries no Voices and no Presets: its sounds are the folder
// Bank. The file names that Bank and each Track names a Preset slot in it.
TEST(ProjectFile, VersionIsFourZeroAndHoldsNoVoiceOrPresetTables) {
    EXPECT_EQ(ProjectFile::kVersion, 0x0400);
    auto p = Example();
    auto m = Encode(*p);
    EXPECT_EQ(Wxcf::detail::ReadU16LE(m.bytes.data() + 6), 0x0400);
    // The retired Voice mask (6), Voice records (0x600+) and Preset mask and records
    // (7, 0x700+) are not written.
    EXPECT_EQ(ChunkOffset(m, 6), m.bytes.size());
    EXPECT_EQ(ChunkOffset(m, 7), m.bytes.size());
    for (unsigned slot = 0; slot < kVoicePoolCapacity; ++slot) {
        EXPECT_EQ(ChunkOffset(m, static_cast<uint16_t>(0x600 + slot)), m.bytes.size());
        EXPECT_EQ(ChunkOffset(m, static_cast<uint16_t>(0x700 + slot)), m.bytes.size());
    }
    // The file is far smaller than a 3.2 file with 128 Voice paths and Presets.
    EXPECT_LT(m.bytes.size(), size_t{8} * 1024 * 1024);
}
TEST(ProjectFile, TheSoundsBankIsNamedRelativeToTheProjectFolder) {
    auto p = Example();
    auto m = Encode(*p);
    const auto chunk = ChunkOffset(m, 2);
    ASSERT_LT(chunk, m.bytes.size());
    EXPECT_EQ(Wxcf::detail::ReadU32LE(m.bytes.data() + chunk + 4), Sequencer::kSoundsNameBytes);
    EXPECT_STREQ(reinterpret_cast<const char*>(m.bytes.data() + chunk + 8), "sounds.wxb");
    // Only a plain "<name>.wxb" in the folder is accepted, on save and on load.
    for (const char* bad: {"",
                           "sounds",
                           "sounds.wxp",
                           "../sounds.wxb",
                           "a/b.wxb",
                           "a\\b.wxb",
                           "C:sounds.wxb",
                           ".hidden.wxb",
                           ".wxb"}) {
        auto q = Example();
        std::strcpy(q->sounds, bad);
        Memory out;
        ProjectFile::Encoder encoder(out.Io(), *q);
        EXPECT_EQ(AdvanceAll(encoder, out), Result::Invalid) << bad;
        EXPECT_TRUE(out.bytes.empty());
    }
    auto restored = std::make_unique<Sequencer::Project>();
    for (const char* bad: {"sounds.wxp", "../x.wxb", "dir/x.wxb"}) {
        auto corrupted = m;
        std::memset(corrupted.bytes.data() + chunk + 8, 0, Sequencer::kSoundsNameBytes);
        std::strcpy(reinterpret_cast<char*>(corrupted.bytes.data() + chunk + 8), bad);
        EXPECT_EQ(Decode(corrupted, *restored), Result::Invalid) << bad;
    }
    std::strcpy(p->sounds, "My kit.wxb");
    m = Encode(*p);
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    EXPECT_STREQ(restored->sounds, "My kit.wxb");
}
TEST(ProjectFile, TheBankReferenceIsMandatoryAndTrackPresetSlotsAreRangeChecked) {
    auto p = Example();
    auto m = Encode(*p);
    auto restored = std::make_unique<Sequencer::Project>();
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    const auto valid = m.bytes;
    // Without the Bank reference chunk the sounds are unknown.
    const auto chunk = ChunkOffset(m, 2);
    m.bytes.erase(m.bytes.begin() + chunk,
                  m.bytes.begin() + chunk + 8 + Sequencer::kSoundsNameBytes);
    EXPECT_EQ(Decode(m, *restored), Result::Invalid);
    // A duplicate reference is refused.
    m.bytes = valid;
    m.bytes.insert(m.bytes.end(),
                   valid.begin() + chunk,
                   valid.begin() + chunk + 8 + Sequencer::kSoundsNameBytes);
    EXPECT_EQ(Decode(m, *restored), Result::Invalid);
    // A Track names a Preset slot beyond the Pool: refused on save and on load.
    for (const uint8_t dangling: {kPresetPoolCapacity, uint8_t{200}}) {
        p->tracks[15].preset = dangling;
        Memory output;
        ProjectFile::Encoder encoder(output.Io(), *p);
        EXPECT_EQ(AdvanceAll(encoder, output), Result::Invalid);
        EXPECT_TRUE(output.bytes.empty());
    }
    m.bytes = valid;
    for (size_t offset = Wxcf::kHeaderSize; offset < m.bytes.size();) {
        const auto id = Wxcf::detail::ReadU16LE(m.bytes.data() + offset);
        const auto len = Wxcf::detail::ReadU32LE(m.bytes.data() + offset + 4);
        if (id == 0x10f) {
            m.bytes[offset + 8] = 128;
            break;
        }
        offset += 8 + len;
    }
    EXPECT_EQ(Decode(m, *restored), Result::Invalid);
}
// Decision 5 again at Stage 7c: every Project below 4.0, including the 3.2 files
// that embedded Voice snapshots and the Preset Pool, is refused whatever it holds.
TEST(ProjectFile, ProjectsBelowFourZeroAreRefusedNotConverted) {
    auto p = Example();
    auto restored = std::make_unique<Sequencer::Project>();
    for (const uint16_t older: {uint16_t{0x0200},
                                uint16_t{0x0201},
                                uint16_t{0x0300},
                                uint16_t{0x0301},
                                uint16_t{0x0302}}) {
        auto m = Encode(*p);
        Wxcf::detail::WriteU16LE(m.bytes.data() + 6, older);
        for (size_t offset = Wxcf::kHeaderSize; offset + 8 <= m.bytes.size();) {
            Wxcf::detail::WriteU16LE(m.bytes.data() + offset + 2, older);
            offset += 8 + Wxcf::detail::ReadU32LE(m.bytes.data() + offset + 4);
        }
        EXPECT_EQ(Decode(m, *restored), Result::Invalid) << std::hex << older;
    }
}
TEST(ProjectFile, SceneSnapshotsRoundTripAndRemovedScenesClearReusedSlots) {
    auto p = Example();
    auto& first = p->scenes[0];
    first.used = true;
    std::strcpy(first.name, "Verse");
    first.tracks[0].gain = .5f;
    first.tracks[0].pan_offset = -.25f;
    first.tracks[0].mute = true;
    auto& last = p->scenes[Sequencer::kMaxScenes - 1];
    last.used = true;
    std::strcpy(last.name, "Outro");
    last.tracks[15].gain = .75f;
    last.tracks[15].pan_offset = 1.f;
    auto m = Encode(*p);
    auto restored = std::make_unique<Sequencer::Project>();
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    EXPECT_STREQ(restored->scenes[0].name, "Verse");
    EXPECT_FLOAT_EQ(restored->scenes[0].tracks[0].gain, .5f);
    EXPECT_FLOAT_EQ(restored->scenes[0].tracks[0].pan_offset, -.25f);
    EXPECT_TRUE(restored->scenes[0].tracks[0].mute);
    EXPECT_FALSE(restored->scenes[1].used);
    EXPECT_STREQ(restored->scenes[7].name, "Outro");
    EXPECT_FLOAT_EQ(restored->scenes[7].tracks[15].pan_offset, 1.f);

    first.used = last.used = false;
    m = Encode(*p);
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    EXPECT_FALSE(restored->scenes[0].used);
    EXPECT_EQ(restored->scenes[0].name[0], '\0');
    EXPECT_FALSE(restored->scenes[7].used);
}
TEST(ProjectFile, RejectsMalformedAndDuplicateSceneChunks) {
    auto p = Example();
    auto& scene = p->scenes[0];
    scene.used = true;
    std::strcpy(scene.name, "Verse");
    auto m = Encode(*p);
    auto restored = std::make_unique<Sequencer::Project>();
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    const auto original = m.bytes;
    const size_t scene_offset = ChunkOffset(m, 0x500);
    ASSERT_EQ(Wxcf::detail::ReadU16LE(original.data() + scene_offset), 0x500);
    m.bytes.insert(m.bytes.end(),
                   original.begin() + scene_offset,
                   original.begin() + scene_offset + 8 + ProjectFile::kSceneBytes);
    EXPECT_EQ(Decode(m, *restored), Result::Invalid);
    m.bytes = original;
    m.bytes[scene_offset + 8 + 32] = 2;
    EXPECT_EQ(Decode(m, *restored), Result::Invalid);
    m.bytes = original;
    m.bytes[scene_offset + 8 + 33] = 1;
    EXPECT_EQ(Decode(m, *restored), Result::Invalid);
    m.bytes = original;
    Wxcf::detail::WriteU16LE(m.bytes.data() + scene_offset + 2, 0x0105);
    EXPECT_EQ(Decode(m, *restored), Result::Invalid);
    scene.tracks[0].gain = std::numeric_limits<float>::quiet_NaN();
    Memory invalid;
    ProjectFile::Encoder encoder(invalid.Io(), *p);
    EXPECT_EQ(encoder.Advance(), Result::Invalid);
    EXPECT_TRUE(invalid.bytes.empty());
}
TEST(ProjectFile, FullCapacityRoundTripStaysWithinFileAndPerAdvanceBudgets) {
    auto p = Example();
    for (unsigned i = 0; i < Sequencer::kMaxPatterns; ++i) {
        auto& slot = p->patterns[i];
        slot.used = true;
        std::strcpy(slot.name, "Pattern");
        slot.pattern.tracks[15].steps[63].SetPad(static_cast<uint8_t>(i % 16),
                                                 static_cast<uint8_t>(1 + i % 127));
    }
    for (auto& song: p->songs) {
        song.used = true;
        std::strcpy(song.name, "Song");
        song.length = Sequencer::kMaxSongEntries;
        for (unsigned i = 0; i < Sequencer::kMaxSongEntries; ++i)
            song.entries[i] = {static_cast<uint8_t>(i), 1};
    }
    p->sample_count = Sequencer::kMaxProjectSamples;
    for (unsigned i = 0; i < p->sample_count; ++i) {
        auto& sample = p->samples[i];
        std::snprintf(sample.path, sizeof(sample.path), "/wavex/samples/%u.wav", i);
        sample.sample_rate = 48000;
        sample.total_frames = 48000;
        sample.channels = 2;
        sample.bits_per_sample = 16;
    }
    auto m = Encode(*p);
    EXPECT_LT(m.bytes.size(), ProjectFile::kMaxFileBytes);
    auto restored = std::make_unique<Sequencer::Project>();
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    for (unsigned i = 0; i < Sequencer::kMaxPatterns; ++i) {
        EXPECT_TRUE(restored->patterns[i].used);
        EXPECT_EQ(restored->patterns[i].pattern.tracks[15].steps[63].PadVelocity(i % 16),
                  1 + i % 127);
    }
    EXPECT_EQ(restored->songs[15].entries[127].pattern, 127);
}
TEST(ProjectFile, RejectsMissingPatternReferencesAndInvalidNumbersBeforeWriting) {
    auto p = Example();
    for (int error = 0; error < 3; ++error) {
        if (error == 0)
            p->active_pattern = 128;
        if (error == 1) {
            p->active_pattern = 127;
            p->songs[15].entries[0].pattern = 0;
        }
        if (error == 2) {
            p->songs[15].entries[0].pattern = 127;
            p->master_gain = std::numeric_limits<float>::quiet_NaN();
        }
        Memory m;
        ProjectFile::Encoder encoder(m.Io(), *p);
        EXPECT_EQ(AdvanceAll(encoder, m), Result::Invalid);
        EXPECT_TRUE(m.bytes.empty());
    }
}
TEST(ProjectFile, TruncationAndDuplicateChunksNeverProduceACompleteDocument) {
    auto p = Example();
    const auto original = Encode(*p);
    auto restored = std::make_unique<Sequencer::Project>();
    for (size_t n: {size_t{0}, size_t{11}, size_t{40}, original.bytes.size() - 1}) {
        Memory m = original;
        m.bytes.resize(n);
        EXPECT_NE(Decode(m, *restored), Result::Done);
    }
    Memory duplicate = original;
    duplicate.bytes.insert(duplicate.bytes.end(),
                           original.bytes.begin() + 12,
                           original.bytes.begin() + 12 + 8 + ProjectFile::kHeadBytes);
    EXPECT_EQ(Decode(duplicate, *restored), Result::Invalid);
}
TEST(ProjectFile, UnknownChunksAreSkippedInBoundedSlicesAndFutureMajorIsRejected) {
    auto p = Example();
    auto m = Encode(*p);
    Wxcf::Writer writer(m.Io());
    uint8_t extra[400]{};
    ASSERT_EQ(writer.WriteChunk(0x7000, 0x0200, extra, sizeof(extra)), Wxcf::Result::Ok);
    auto restored = std::make_unique<Sequencer::Project>();
    EXPECT_EQ(Decode(m, *restored), Result::Done);
    m.bytes[7] = 5;
    EXPECT_EQ(Decode(m, *restored), Result::Invalid);
}
TEST(ProjectFile, WriteErrorsAndUnterminatedPathsAreNotSuccessfulSaves) {
    auto p = Example();
    Memory m;
    m.fail_at = 600;
    ProjectFile::Encoder encoder(m.Io(), *p);
    EXPECT_EQ(AdvanceAll(encoder, m), Result::IoError);
    std::memset(p->sounds, 'x', sizeof(p->sounds));  // unterminated
    Memory bad;
    ProjectFile::Encoder invalid(bad.Io(), *p);
    EXPECT_EQ(AdvanceAll(invalid, bad), Result::Invalid);
}
}  // namespace

namespace {
void AddSample(Sequencer::Project& p) {
    p.sample_count = 1;
    auto& s = p.samples[0];
    std::strcpy(s.path, "/wavex/samples/Long stereo name.wav");
    s.sample_rate = 48000;
    s.total_frames = 48000;
    s.channels = 2;
    s.bits_per_sample = 16;
    s.start_frame = 120;
    s.end_frame = 40000;
    s.loop_start = 500;
    s.loop_end = 20000;
    s.gain_db_x10 = -123;
    s.fade_in_ms = 7;
    s.loop_crossfade_ms = 17;
    s.fade_out_ms = 23;
    s.loop_enabled = true;
    s.channel_mode = Protocol::SAMPLE_CH_MONO_SUM;
}
TEST(ProjectFile, SampleEditsRoundTripWithBoundedTransfersAndNoRuntimeIdentity) {
    auto p = Example();
    AddSample(*p);
    auto m = Encode(*p);
    auto restored = std::make_unique<Sequencer::Project>();
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    ASSERT_EQ(restored->sample_count, 1);
    const auto& s = restored->samples[0];
    EXPECT_STREQ(s.path, p->samples[0].path);
    EXPECT_EQ(s.sample_rate, 48000u);
    EXPECT_EQ(s.total_frames, 48000u);
    EXPECT_EQ(s.start_frame, 120u);
    EXPECT_EQ(s.end_frame, 40000u);
    EXPECT_EQ(s.loop_start, 500u);
    EXPECT_EQ(s.loop_end, 20000u);
    EXPECT_EQ(s.gain_db_x10, -123);
    EXPECT_EQ(s.fade_in_ms, 7);
    EXPECT_EQ(s.fade_out_ms, 23);
    EXPECT_EQ(s.loop_crossfade_ms, 17);
    EXPECT_EQ(s.channels, 2);
    EXPECT_EQ(s.bits_per_sample, 16);
    EXPECT_TRUE(s.loop_enabled);
    EXPECT_EQ(s.channel_mode, Protocol::SAMPLE_CH_MONO_SUM);
}
TEST(ProjectFile, SampleTableRequiresCompleteUniqueValidRecords) {
    auto p = Example();
    AddSample(*p);
    const auto good = Encode(*p);
    auto restored = std::make_unique<Sequencer::Project>();
    for (size_t missing: {size_t{1}, size_t{ProjectFile::kSampleBytes + 8}}) {
        auto m = good;
        m.bytes.resize(m.bytes.size() - missing);
        EXPECT_NE(Decode(m, *restored), Result::Done);
    }
    auto duplicate = good;
    const auto sample_chunk = ChunkOffset(good, 0x1000);
    duplicate.bytes.insert(duplicate.bytes.end(),
                           good.bytes.begin() + sample_chunk,
                           good.bytes.begin() + sample_chunk + ProjectFile::kSampleBytes + 8);
    EXPECT_EQ(Decode(duplicate, *restored), Result::Invalid);
    p->sample_count = 2;
    p->samples[1] = p->samples[0];
    Memory bad;
    ProjectFile::Encoder duplicates(bad.Io(), *p);
    EXPECT_EQ(AdvanceAll(duplicates, bad), Result::Invalid);
    p->sample_count = 1;
    p->samples[0].end_frame = p->samples[0].start_frame;
    Memory markers;
    ProjectFile::Encoder invalid(markers.Io(), *p);
    EXPECT_EQ(AdvanceAll(invalid, markers), Result::Invalid);
    auto malformed = good;
    malformed.bytes[sample_chunk + 8 + Protocol::BROWSE_PATH_MAX + 32] = 2;  // boolean loop_enabled
    EXPECT_EQ(Decode(malformed, *restored), Result::Invalid);
}
TEST(ProjectFile, MissingMandatoryTablesAndIncompatibleFileVersionsAreRejected) {
    auto p = Example();
    const auto valid = Encode(*p);
    auto restored = std::make_unique<Sequencer::Project>();
    for (const auto version: {uint16_t{0x0100},
                              uint16_t{0x0109},
                              uint16_t{0x0200},
                              uint16_t{0x0201},
                              uint16_t{0x02ff},
                              uint16_t{0x0300},
                              uint16_t{0x0301},
                              uint16_t{0x0302},
                              uint16_t{0x0303},
                              uint16_t{0x0500}}) {
        auto m = valid;
        Wxcf::detail::WriteU16LE(m.bytes.data() + 6, version);
        EXPECT_EQ(Decode(m, *restored), Result::Invalid);
    }
    for (const auto chunk: {uint16_t{1}, uint16_t{2}, uint16_t{3}, uint16_t{4}, uint16_t{5}}) {
        auto m = valid;
        const auto offset = ChunkOffset(m, chunk);
        const auto bytes = 8 + Wxcf::detail::ReadU32LE(m.bytes.data() + offset + 4);
        m.bytes.erase(m.bytes.begin() + offset, m.bytes.begin() + offset + bytes);
        EXPECT_EQ(Decode(m, *restored), Result::Invalid);
    }
}
}  // namespace

TEST(ProjectFile, MelodicLanesAndKitPadsRoundTripIndependently) {
    auto p = Example();
    auto& step = p->patterns[127].pattern.tracks[15].steps[63];
    step.notes[3] = {0, 127, 32767};
    for (uint8_t pad = 0; pad < 16; ++pad)
        step.SetPad(pad, static_cast<uint8_t>(8 * pad + 1));
    auto m = Encode(*p);
    auto restored = std::make_unique<Sequencer::Project>();
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    const auto& got = restored->patterns[127].pattern.tracks[15].steps[63];
    EXPECT_EQ(got.notes[3].gate_ticks, 32767);
    EXPECT_EQ(got.pad_mask, 0xffffu);
    for (uint8_t pad = 0; pad < 16; ++pad)
        EXPECT_EQ(got.PadVelocity(pad), 8 * pad + 1);
}
TEST(ProjectFile, NonCanonicalPadDataIsRejected) {
    auto p = Example();
    p->patterns[127].pattern.tracks[15].steps[0].pad_mask = 1;  // bit without a velocity
    Memory out;
    ProjectFile::Encoder encoder(out.Io(), *p);
    EXPECT_EQ(AdvanceAll(encoder, out), Result::Invalid);
}

TEST(ProjectFile, EiiPreparationRoundTripAndUnknownFlagsAreRejected) {
    auto p = Example();
    AddSample(*p);
    p->samples[0].preparation_flags = Protocol::SAMPLE_META_EII_PREPARED;
    auto file = Encode(*p);
    auto out = std::make_unique<Sequencer::Project>();
    ASSERT_EQ(Decode(file, *out), Result::Done);
    EXPECT_EQ(out->samples[0].preparation_flags, Protocol::SAMPLE_META_EII_PREPARED);
    const auto chunk = ChunkOffset(file, 0x1000);
    file.bytes[chunk + 8 + Protocol::BROWSE_PATH_MAX + 35] = Protocol::SAMPLE_META_PINNED;
    EXPECT_EQ(Decode(file, *out), Result::Invalid);
    p->samples[0].preparation_flags = 0x80;
    Memory invalid;
    ProjectFile::Encoder encoder(invalid.Io(), *p);
    EXPECT_EQ(AdvanceAll(encoder, invalid), Result::Invalid);
}

TEST(ProjectFile, MusicalSettingsRoundTripAndValidation) {
    auto p = Example();
    p->quantize = 2;
    p->global_lfo = {7.25f, 3, 4, 2, 0};
    auto m = Encode(*p);
    auto restored = Example();
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    EXPECT_EQ(restored->quantize, 2);
    EXPECT_FLOAT_EQ(restored->global_lfo.rate_hz, 7.25f);
    EXPECT_EQ(restored->global_lfo.wave, 3);
    EXPECT_EQ(restored->global_lfo.sync_div, 4);
    EXPECT_EQ(restored->global_lfo.restart, 2);
    const auto offset = 12 + 8 + ProjectFile::kHeadBytes;
    auto invalid = m;
    invalid.bytes[offset + 8 + 7] = 1;
    EXPECT_EQ(Decode(invalid, *restored), Result::Invalid);
    invalid = m;
    const std::vector<uint8_t> chunk(m.bytes.begin() + offset, m.bytes.begin() + offset + 16);
    invalid.bytes.insert(invalid.bytes.end(), chunk.begin(), chunk.end());
    EXPECT_EQ(Decode(invalid, *restored), Result::Invalid);
    p->quantize = 3;
    Memory bad;
    ProjectFile::Encoder encoder(bad.Io(), *p);
    EXPECT_EQ(encoder.Advance(), Result::Invalid);
}

TEST(ProjectFile, TrackArpRoundTripAndMalformedChunks) {
    auto p = Example();
    for (uint8_t t = 0; t < 16; ++t)
        p->tracks[t].arp = {1,
                            static_cast<uint8_t>(t % 6),
                            static_cast<uint8_t>(1 + t % 4),
                            static_cast<uint8_t>(t % 12),
                            static_cast<uint8_t>(40 + t),
                            static_cast<uint8_t>(t % 2),
                            static_cast<uint8_t>(t % 3),
                            static_cast<uint8_t>(90 + t)};
    auto file = Encode(*p);
    auto restored = Example();
    ASSERT_EQ(Decode(file, *restored), Result::Done);
    for (uint8_t t = 0; t < 16; ++t)
        EXPECT_TRUE(Arp::Equal(p->tracks[t].arp, restored->tracks[t].arp));
    size_t offset = Wxcf::kHeaderSize;
    while (offset < file.bytes.size() && Wxcf::detail::ReadU16LE(file.bytes.data() + offset) != 5)
        offset += 8 + Wxcf::detail::ReadU32LE(file.bytes.data() + offset + 4);
    ASSERT_LT(offset, file.bytes.size());
    const size_t size = 8 + 16 * sizeof(Arp::Config);
    auto invalid = file;
    invalid.bytes[offset + 8 + 15 * sizeof(Arp::Config) + 2] = 0;
    EXPECT_EQ(Decode(invalid, *restored), Result::Invalid);
    invalid = file;
    const std::vector<uint8_t> duplicate(file.bytes.begin() + offset,
                                         file.bytes.begin() + offset + size);
    invalid.bytes.insert(invalid.bytes.end(), duplicate.begin(), duplicate.end());
    EXPECT_EQ(Decode(invalid, *restored), Result::Invalid);
    invalid = file;
    Wxcf::detail::WriteU32LE(invalid.bytes.data() + offset + 4, 127);
    EXPECT_EQ(Decode(invalid, *restored), Result::Invalid);
    file.bytes.erase(file.bytes.begin() + offset, file.bytes.begin() + offset + size);
    EXPECT_EQ(Decode(file, *restored), Result::Invalid);
}
