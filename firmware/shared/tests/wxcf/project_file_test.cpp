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
    track.instrument = 15;
    std::strcpy(p->instruments[15].path, "/wavex/instruments/Keys.wxi");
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
TEST(ProjectFile, BankMapFullRangeCapacityAndMalformedRecords) {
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
    const auto map_chunk = ChunkOffset(m, 0x47f);
    const std::vector<uint8_t> last(m.bytes.begin() + map_chunk, m.bytes.begin() + map_chunk + 34);
    m.bytes.insert(m.bytes.end(), last.begin(), last.end());
    EXPECT_EQ(Decode(m, *restored), Result::Invalid);
    // Optional map chunks absent in Projects with no mappings; clear reused scratch.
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
    EXPECT_STREQ(restored->bank_path, p->bank_path);
    EXPECT_EQ(restored->tracks[15].instrument, p->tracks[15].instrument);
    EXPECT_STREQ(restored->instruments[15].path, p->instruments[15].path);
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
    m.bytes[7] = 3;
    EXPECT_EQ(Decode(m, *restored), Result::Invalid);
}
TEST(ProjectFile, WriteErrorsAndUnterminatedPathsAreNotSuccessfulSaves) {
    auto p = Example();
    Memory m;
    m.fail_at = 600;
    ProjectFile::Encoder encoder(m.Io(), *p);
    EXPECT_EQ(AdvanceAll(encoder, m), Result::IoError);
    std::memset(p->instruments[15].path, 'x', sizeof(p->instruments[15].path));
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
    for (const auto version:
         {uint16_t{0x0100}, uint16_t{0x0109}, uint16_t{0x0202}, uint16_t{0x0300}}) {
        auto m = valid;
        Wxcf::detail::WriteU16LE(m.bytes.data() + 6, version);
        EXPECT_EQ(Decode(m, *restored), Result::Invalid);
    }
    for (const auto chunk: {uint16_t{3}, uint16_t{4}, uint16_t{5}, uint16_t{6}}) {
        auto m = valid;
        const auto offset = ChunkOffset(m, chunk);
        const auto bytes = 8 + Wxcf::detail::ReadU32LE(m.bytes.data() + offset + 4);
        m.bytes.erase(m.bytes.begin() + offset, m.bytes.begin() + offset + bytes);
        EXPECT_EQ(Decode(m, *restored), Result::Invalid);
    }
}
}  // namespace

TEST(ProjectFile, MelodicLanesRoundTrip) {
    auto p = Example();
    auto& row = p->patterns[127].pattern.tracks[15];
    row.melodic = true;
    row.steps[63].notes[3] = {0, 127, 32767};
    auto m = Encode(*p);
    auto restored = std::make_unique<Sequencer::Project>();
    ASSERT_EQ(Decode(m, *restored), Result::Done);
    EXPECT_TRUE(restored->patterns[127].pattern.tracks[15].melodic);
    EXPECT_EQ(restored->patterns[127].pattern.tracks[15].steps[63].notes[3].gate_ticks, 32767);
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

namespace {
TEST(ProjectFile, NativePoolPreservesUnassignedSoundsSharingAndSparseIndices) {
    auto p = Example();
    p->instruments[15] = {};
    std::strcpy(p->instruments[0].path, "/shared.wxi");
    std::strcpy(p->instruments[31].path, "/unassigned.wxi");
    p->tracks[0].instrument = p->tracks[15].instrument = 0;
    auto file = Encode(*p);
    EXPECT_EQ(Wxcf::detail::ReadU16LE(file.bytes.data() + 6), ProjectFile::kVersion);
    auto restored = Example();
    ASSERT_EQ(Decode(file, *restored), Result::Done);
    EXPECT_EQ(restored->tracks[0].instrument, 0);
    EXPECT_EQ(restored->tracks[15].instrument, 0);
    EXPECT_EQ(restored->tracks[1].instrument, kNoInstrument);
    EXPECT_STREQ(restored->instruments[31].path, "/unassigned.wxi");
    InstrumentSlotMask expected;
    expected.Set(0);
    expected.Set(31);
    EXPECT_EQ(ProjectFile::detail::InstrumentMask(*restored), expected);
    // A stale scratch object cannot retain a removed Instrument or binding.
    p->instruments[31] = {};
    p->tracks[15].instrument = kNoInstrument;
    file = Encode(*p);
    ASSERT_EQ(Decode(file, *restored), Result::Done);
    EXPECT_EQ(restored->instruments[31].path[0], 0);
    EXPECT_EQ(restored->tracks[15].instrument, kNoInstrument);
}
TEST(ProjectFile, NativePoolRejectsMissingDuplicateAndDanglingRecords) {
    auto p = Example();
    std::strcpy(p->instruments[0].path, "/one.wxi");
    p->tracks[15].instrument = 0;
    const auto valid = Encode(*p);
    auto restored = Example();
    Memory bad = valid;
    // Last record is the Instrument dependency. A truncated table cannot publish.
    bad.bytes.resize(bad.bytes.size() - 264);
    EXPECT_EQ(Decode(bad, *restored), Result::Invalid);
    bad = valid;
    bad.bytes.insert(bad.bytes.end(), valid.bytes.end() - 264, valid.bytes.end());
    EXPECT_EQ(Decode(bad, *restored), Result::Invalid);
    bad = valid;
    for (size_t offset = Wxcf::kHeaderSize; offset < bad.bytes.size();) {
        const auto id = Wxcf::detail::ReadU16LE(bad.bytes.data() + offset);
        const auto len = Wxcf::detail::ReadU32LE(bad.bytes.data() + offset + 4);
        if (id == 0x10f) {
            bad.bytes[offset + 8] = 31;
            break;
        }
        offset += 8 + len;
    }
    EXPECT_EQ(Decode(bad, *restored), Result::Invalid);
    for (const uint8_t dangling: {uint8_t{32}, kInstrumentPoolCapacity}) {
        p->tracks[15].instrument = dangling;
        Memory output;
        ProjectFile::Encoder encoder(output.Io(), *p);
        EXPECT_EQ(encoder.Advance(), Result::Invalid);
    }
}
TEST(ProjectFile, FullPoolTableRoundTripsEveryCapacitySlot) {
    auto p = Example();
    const uint8_t last = kInstrumentPoolCapacity - 1;
    std::strcpy(p->instruments[last].path, "/last.wxi");
    std::strcpy(p->instruments[32].path, "/beyond-2-0.wxi");
    p->tracks[3].instrument = last;
    auto file = Encode(*p);
    const auto offset = ChunkOffset(file, 6);
    ASSERT_LT(offset, file.bytes.size());
    EXPECT_EQ(Wxcf::detail::ReadU32LE(file.bytes.data() + offset + 4),
              ProjectFile::kInstrumentMaskBytes);
    auto restored = std::make_unique<Sequencer::Project>();
    ASSERT_EQ(Decode(file, *restored), Result::Done);
    EXPECT_EQ(restored->tracks[3].instrument, last);
    EXPECT_STREQ(restored->instruments[last].path, "/last.wxi");
    EXPECT_STREQ(restored->instruments[32].path, "/beyond-2-0.wxi");
    EXPECT_EQ(ProjectFile::detail::InstrumentMask(*restored),
              ProjectFile::detail::InstrumentMask(*p));
}
// Rewrites a 2.1 encoding into the 2.0 layout: every version field 0x0200 and
// a 4-byte Instrument occupancy mask. Only valid while slots stay below 32.
Memory AsVersion20(const Memory& source) {
    Memory m = source;
    Wxcf::detail::WriteU16LE(m.bytes.data() + 6, ProjectFile::kVersion20);
    for (size_t offset = Wxcf::kHeaderSize; offset + 8 <= m.bytes.size();) {
        const auto id = Wxcf::detail::ReadU16LE(m.bytes.data() + offset);
        auto len = Wxcf::detail::ReadU32LE(m.bytes.data() + offset + 4);
        Wxcf::detail::WriteU16LE(m.bytes.data() + offset + 2, ProjectFile::kVersion20);
        if (id == 6) {
            m.bytes.erase(m.bytes.begin() + offset + 8 + 4, m.bytes.begin() + offset + 8 + len);
            len = 4;
            Wxcf::detail::WriteU32LE(m.bytes.data() + offset + 4, len);
        }
        offset += 8 + len;
    }
    return m;
}
TEST(ProjectFile, Version20FilesStillLoadIntoTheLargerTable) {
    auto p = Example();
    std::strcpy(p->instruments[31].path, "/unassigned.wxi");
    auto legacy = AsVersion20(Encode(*p));
    auto restored = std::make_unique<Sequencer::Project>();
    ASSERT_EQ(Decode(legacy, *restored), Result::Done);
    EXPECT_STREQ(restored->instruments[15].path, p->instruments[15].path);
    EXPECT_STREQ(restored->instruments[31].path, "/unassigned.wxi");
    EXPECT_EQ(restored->tracks[15].instrument, p->tracks[15].instrument);
    // A 2.0 mask cannot describe slot 32 or above, so such a table is rejected.
    std::strcpy(p->instruments[32].path, "/beyond-2-0.wxi");
    auto beyond = AsVersion20(Encode(*p));
    EXPECT_EQ(Decode(beyond, *restored), Result::Invalid);
    // Mixed 2.0/2.1 chunk versions never decode.
    auto mixed = Encode(*p);
    Wxcf::detail::WriteU16LE(mixed.bytes.data() + 6, ProjectFile::kVersion20);
    EXPECT_EQ(Decode(mixed, *restored), Result::Invalid);
}
TEST(ProjectFile, EqualSnapshotPathsNeverImplySharedIdentity) {
    auto p = Example();
    std::strcpy(p->instruments[0].path, p->instruments[15].path);
    p->tracks[0].instrument = 0;
    const auto file = Encode(*p);
    auto restored = Example();
    auto input = file;
    ASSERT_EQ(Decode(input, *restored), Result::Done);
    EXPECT_EQ(restored->tracks[0].instrument, 0);
    EXPECT_EQ(restored->tracks[15].instrument, 15);
    EXPECT_STREQ(restored->instruments[0].path, restored->instruments[15].path);
}
}  // namespace
