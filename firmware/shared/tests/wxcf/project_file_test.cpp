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
    std::strcpy(p->bank_path, "/wavex/banks/Night.wxb");
    p->active_pattern = 127;
    p->selected_song = 15;
    p->patterns[127].used = true;
    std::strcpy(p->patterns[127].name, "Hidden");
    p->patterns[127].pattern.length = 1;
    p->patterns[127].pattern.tracks[15].steps[63].param_locks[3] = {8, 65535};
    p->patterns[127].pattern.tracks[15].steps[63].note = 127;
    auto& song = p->songs[15];
    song.used = true;
    std::strcpy(song.name, "Set finale");
    song.tempo_bpm_x100 = 14325;
    song.length = Sequencer::kMaxSongEntries;
    for (auto& e: song.entries)
        e = {127, 255};
    auto& track = p->tracks[15];
    std::strcpy(track.instrument_path, "/wavex/instruments/Keys.wxi");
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
TEST(ProjectFile, BankMapFullRangeCapacityLegacyAndMalformedRecords) {
    auto p = Example();
    for (unsigned i = 0; i < Protocol::BANK_MAP_CAPACITY; ++i)
        ASSERT_TRUE(p->bank_map.Set(i * 129, "Mapped Bank"));
    EXPECT_FALSE(p->bank_map.Set(1, "Overflow"));
    auto m = Encode(*p);
    auto restored = Example();
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    EXPECT_EQ(restored->bank_map.Count(), 128);
    EXPECT_STREQ(restored->bank_map.Find(16383), "Mapped Bank");
    EXPECT_FALSE(restored->bank_map.Set(16384, "Invalid"));
    EXPECT_TRUE(restored->bank_map.Set(16383, ""));
    EXPECT_EQ(restored->bank_map.Count(), 127);
    EXPECT_TRUE(restored->bank_map.Set(1, "Replacement"));
    // Final map chunk duplicated: reject duplicate slot before publishing.
    const std::vector<uint8_t> last(m.bytes.end() - 34, m.bytes.end());
    m.bytes.insert(m.bytes.end(), last.begin(), last.end());
    EXPECT_EQ(Decode(m, *restored), Result::Invalid);
    // Optional map chunks absent in pre-map Projects; clear reused scratch.
    p->bank_map = {};
    m = Encode(*p);
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    EXPECT_EQ(restored->bank_map.Count(), 0);
    p->bank_map.Set(0, "One");
    p->bank_map.Set(1, "Two");
    p->bank_map.entries[1].number = 0;
    Memory invalid;
    ProjectFile::Encoder encoder(invalid.Io(), *p);
    EXPECT_EQ(encoder.Advance(), Result::Invalid);
}
TEST(ProjectFile, AllocationOverrideSurvivesAndLegacyDefaultsToInstrument) {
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
            for (const auto field: {269u, 270u, 271u}) {
                m.bytes = valid_bytes;
                m.bytes[offset + 8 + field] = 9;
                EXPECT_EQ(Decode(m, *restored), Result::Invalid);
            }
            m.bytes = valid_bytes;
            break;
        }
        offset += 8 + len;
    }
    for (size_t offset = Wxcf::kHeaderSize; offset < m.bytes.size();) {
        auto* b = m.bytes.data() + offset;
        const auto id = Wxcf::detail::ReadU16LE(b);
        const auto len = Wxcf::detail::ReadU32LE(b + 4);
        if (id >= 0x100 && id < 0x110) {
            Wxcf::detail::WriteU16LE(b + 2, 0x0101);
            b[8 + 269] = b[8 + 270] = b[8 + 271] = 0;
        }
        offset += 8 + len;
    }
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    EXPECT_EQ(restored->tracks[15].allocation, Allocation::Override{});
}
TEST(ProjectFile, RoundTripSparsePatternsSongsAndSessionSettings) {
    auto p = Example();
    auto m = Encode(*p);
    auto restored = std::make_unique<Sequencer::Project>();
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    EXPECT_STREQ(restored->bank_path, p->bank_path);
    EXPECT_STREQ(restored->tracks[15].instrument_path, p->tracks[15].instrument_path);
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
    EXPECT_EQ(restored->patterns[127].pattern.tracks[15].steps[63].note, 127);
    EXPECT_EQ(restored->patterns[127].pattern.tracks[15].steps[63].param_locks[3].value, 65535);
    EXPECT_EQ(restored->songs[15].tempo_bpm_x100, 14325);
    EXPECT_EQ(restored->songs[15].entries[127].pattern, 127);
    EXPECT_EQ(restored->songs[15].entries[127].repeats, 255);
    EXPECT_LT(sizeof(Sequencer::Project), 6u * 1024u * 1024u);
}
TEST(ProjectFile, SceneSnapshotsRoundTripAndLegacyFilesClearReusedSlots) {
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
    const size_t scene_offset = original.size() - 8 - ProjectFile::kSceneBytes;
    ASSERT_EQ(Wxcf::detail::ReadU16LE(original.data() + scene_offset), 0x500);
    m.bytes.insert(m.bytes.end(), original.begin() + scene_offset, original.end());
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
        slot.pattern.tracks[15].steps[63].note = static_cast<uint8_t>(i);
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
        EXPECT_EQ(restored->patterns[i].pattern.tracks[15].steps[63].note, i);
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
    m.bytes[7] = 2;
    EXPECT_EQ(Decode(m, *restored), Result::Invalid);
}
TEST(ProjectFile, WriteErrorsAndUnterminatedPathsAreNotSuccessfulSaves) {
    auto p = Example();
    Memory m;
    m.fail_at = 600;
    ProjectFile::Encoder encoder(m.Io(), *p);
    EXPECT_EQ(AdvanceAll(encoder, m), Result::IoError);
    std::memset(p->tracks[15].instrument_path, 'x', sizeof(p->tracks[15].instrument_path));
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
    duplicate.bytes.insert(
        duplicate.bytes.end(), good.bytes.end() - ProjectFile::kSampleBytes - 8, good.bytes.end());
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
    malformed.bytes[malformed.bytes.size() - 4] = 2;  // boolean loop_enabled
    EXPECT_EQ(Decode(malformed, *restored), Result::Invalid);
}
TEST(ProjectFile, LegacyProjectHasNoEditsAndNewVersionRequiresSampleCount) {
    auto p = Example();
    auto m = Encode(*p);
    m.bytes.resize(m.bytes.size() - 10);  // remove the empty sample count chunk
    auto restored = std::make_unique<Sequencer::Project>();
    EXPECT_EQ(Decode(m, *restored), Result::Invalid);
    m.bytes[6] = 0;  // version 1.0
    restored->sample_count = 10;
    EXPECT_EQ(Decode(m, *restored), Result::Done);
    EXPECT_EQ(restored->sample_count, 0);
}
}  // namespace

TEST(ProjectFile, MelodicLanesRoundTripAndOldProjectPatternsClearThem) {
    auto p = Example();
    auto& row = p->patterns[127].pattern.tracks[15];
    row.melodic = true;
    row.steps[63].notes[3] = {0, 127, 32767};
    auto m = Encode(*p);
    auto restored = std::make_unique<Sequencer::Project>();
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    EXPECT_TRUE(restored->patterns[127].pattern.tracks[15].melodic);
    EXPECT_EQ(restored->patterns[127].pattern.tracks[15].steps[63].notes[3].gate_ticks, 32767);
    Memory old;
    old.bytes.insert(old.bytes.end(), m.bytes.begin(), m.bytes.begin() + 12);
    for (size_t offset = 12; offset < m.bytes.size();) {
        const auto id = Wxcf::detail::ReadU16LE(m.bytes.data() + offset);
        const auto len = Wxcf::detail::ReadU32LE(m.bytes.data() + offset + 4);
        if (id >= 0x200 && id < 0x280) {
            const auto base = old.bytes.size();
            old.bytes.insert(old.bytes.end(),
                             m.bytes.begin() + offset,
                             m.bytes.begin() + offset + 8 + ProjectFile::kPatternPrefixBytes);
            Wxcf::detail::WriteU16LE(old.bytes.data() + base + 2, 0x0102);
            Wxcf::detail::WriteU32LE(old.bytes.data() + base + 4,
                                     ProjectFile::kPatternPrefixBytes + 16 * 64 * 20);
            for (unsigned t = 0; t < 16; ++t)
                old.bytes[base + 8 + 28 + t] &= 1;
            for (unsigned step = 0; step < 16 * 64; ++step) {
                const auto begin = m.bytes.begin() + offset + 8 + ProjectFile::kPatternPrefixBytes +
                                   step * PatternFile::kStepBytes;
                old.bytes.insert(old.bytes.end(), begin, begin + 20);
            }
        } else
            old.bytes.insert(
                old.bytes.end(), m.bytes.begin() + offset, m.bytes.begin() + offset + 8 + len);
        offset += 8 + len;
    }
    Wxcf::detail::WriteU32LE(old.bytes.data() + 8, static_cast<uint32_t>(old.bytes.size()));
    ASSERT_EQ(Decode(old, *restored), Result::Done);
    EXPECT_FALSE(restored->patterns[127].pattern.tracks[15].melodic);
    EXPECT_EQ(restored->patterns[127].pattern.tracks[15].steps[63].notes[3].velocity, 0);
}

TEST(ProjectFile, LegacySampleChunkDefaultsCrossfadeOffAndRejectsReservedBits) {
    auto p = Example();
    AddSample(*p);
    p->samples[0].loop_crossfade_ms = 0;
    auto file = Encode(*p);
    WaveX::Wxcf::detail::WriteU16LE(file.bytes.data() + 6, 0x0103);
    const auto sample_chunk = file.bytes.size() - WaveX::ProjectFile::kSampleBytes - 8;
    WaveX::Wxcf::detail::WriteU16LE(file.bytes.data() + sample_chunk + 2, 0x0103);
    auto out = std::make_unique<WaveX::Sequencer::Project>();
    ASSERT_EQ(Decode(file, *out), Result::Done);
    EXPECT_EQ(out->samples[0].loop_crossfade_ms, 0);
    file.bytes[file.bytes.size() - 2] = 1;
    EXPECT_EQ(Decode(file, *out), Result::Invalid);
}

TEST(ProjectFile, EiiPreparationRoundTripAndLegacyOrUnknownFlagsAreRejected) {
    auto p = Example();
    AddSample(*p);
    p->samples[0].preparation_flags = Protocol::SAMPLE_META_EII_PREPARED;
    auto file = Encode(*p);
    auto out = std::make_unique<Sequencer::Project>();
    ASSERT_EQ(Decode(file, *out), Result::Done);
    EXPECT_EQ(out->samples[0].preparation_flags, Protocol::SAMPLE_META_EII_PREPARED);
    const auto chunk = file.bytes.size() - ProjectFile::kSampleBytes - 8;
    Wxcf::detail::WriteU16LE(file.bytes.data() + chunk + 2, 0x0107);
    EXPECT_EQ(Decode(file, *out), Result::Invalid);
    file.bytes.back() = 0;
    ASSERT_EQ(Decode(file, *out), Result::Done);
    EXPECT_EQ(out->samples[0].preparation_flags, 0);
    Wxcf::detail::WriteU16LE(file.bytes.data() + chunk + 2, ProjectFile::kVersion);
    file.bytes.back() = Protocol::SAMPLE_META_PINNED;
    EXPECT_EQ(Decode(file, *out), Result::Invalid);
    p->samples[0].preparation_flags = 0x80;
    Memory invalid;
    ProjectFile::Encoder encoder(invalid.Io(), *p);
    EXPECT_EQ(AdvanceAll(encoder, invalid), Result::Invalid);
}

TEST(ProjectFile, MusicalSettingsRoundTripLegacyDefaultsAndValidation) {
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
    // Pre-1.7 files have no global LFO chunk. Reused scratch must not leak it.
    m.bytes.erase(m.bytes.begin() + offset, m.bytes.begin() + offset + 16);
    m.bytes[12 + 8 + 30] = 1;
    m.bytes[12 + 2] = 6;
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    EXPECT_FLOAT_EQ(restored->global_lfo.rate_hz, 1);
    EXPECT_EQ(restored->global_lfo.wave, 0);
    EXPECT_EQ(restored->global_lfo.sync_div, 0);
    EXPECT_EQ(restored->global_lfo.restart, 0);
    m.bytes[12 + 8 + 30] = 2;
    EXPECT_EQ(Decode(m, *restored), Result::Invalid);
    p->quantize = 3;
    Memory bad;
    ProjectFile::Encoder encoder(bad.Io(), *p);
    EXPECT_EQ(encoder.Advance(), Result::Invalid);
}

TEST(ProjectFile, TrackArpRoundTripLegacyDefaultsAndMalformedChunks) {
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
    ASSERT_EQ(Decode(file, *restored), Result::Done);
    for (const auto& track: restored->tracks)
        EXPECT_TRUE(Arp::Equal(track.arp, Arp::Config{}));
}
