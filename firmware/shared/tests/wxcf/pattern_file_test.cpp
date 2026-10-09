#include "wxcf/pattern_file.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace {
using namespace WaveX;
using PatternFile::Result;
struct Memory {
    std::vector<uint8_t> bytes;
    size_t pos = 0, transferred = 0, fail_at = SIZE_MAX;
    static bool read(void* context, void* dest, size_t count) {
        auto& m = *static_cast<Memory*>(context);
        if (m.pos + count > m.bytes.size() || m.pos + count > m.fail_at)
            return false;
        std::memcpy(dest, m.bytes.data() + m.pos, count);
        m.pos += count;
        m.transferred += count;
        return true;
    }
    static bool write(void* context, const void* source, size_t count) {
        auto& m = *static_cast<Memory*>(context);
        if (m.bytes.size() + count > m.fail_at)
            return false;
        const auto* b = static_cast<const uint8_t*>(source);
        m.bytes.insert(m.bytes.end(), b, b + count);
        m.transferred += count;
        return true;
    }
    static bool eof(void* context) {
        auto& m = *static_cast<Memory*>(context);
        return m.pos == m.bytes.size();
    }
    Wxcf::IoContext io() { return {this, read, write, eof}; }
};
Memory encoded(const Sequencer::Pattern& pattern) {
    Memory m;
    PatternFile::Encoder encoder(m.io(), pattern, "Night kit");
    Result result = Result::More;
    for (int i = 0; i < 1100 && result == Result::More; ++i)
        result = encoder.Advance();
    EXPECT_EQ(result, Result::Done);
    return m;
}
Result decode(Memory& m, Sequencer::Pattern& pattern, char* name) {
    PatternFile::Decoder decoder(m.io(), pattern, name);
    Result result = Result::More;
    for (int i = 0; i < 3000 && result == Result::More; ++i) {
        m.transferred = 0;
        result = decoder.Advance();
        EXPECT_LE(m.transferred, 128u);
    }
    return result;
}
TEST(PatternFileTest, RoundTripsEveryFieldAndHiddenSteps) {
    Sequencer::Pattern p;
    p.length = 3;
    p.scale = Sequencer::StepScale::EighthTriplet;
    p.swing = 75;
    for (uint8_t t = 0; t < 16; ++t) {
        p.tracks[t].enabled = t % 2;
        for (uint8_t i = 0; i < 64; ++i) {
            auto& s = p.tracks[t].steps[i];
            s.on = i % 2;
            for (uint8_t pad = 0; pad < 16; ++pad)
                if ((t + i + pad) % 3 == 0)
                    s.SetPad(pad, static_cast<uint8_t>(1 + (t * 7 + i * 3 + pad * 5) % 127));
            s.notes[i % 4] = {static_cast<uint8_t>((t + i) % 128),
                              static_cast<uint8_t>(1 + i % 127),
                              static_cast<uint16_t>(i * 7)};
            s.velocity = (t * 9 + i) % 128;
            s.probability = i;
            s.micro_offset = static_cast<int16_t>(i % 2 ? -32768 : 32767);
            s.retrig_count = i % 9;
            s.retrig_rate_ticks = static_cast<uint8_t>(i * 4);
            for (uint8_t k = 0; k < 4; ++k)
                s.param_locks[k] = {static_cast<uint8_t>(k + 1),
                                    static_cast<uint16_t>(t * 4000 + i + k)};
        }
    }
    p.tracks[15].steps[63].SetPad(15, 127);
    auto m = encoded(p);
    EXPECT_EQ(m.bytes.size(), PatternFile::kFileBytes);
    Sequencer::Pattern copy;
    char name[24]{};
    ASSERT_EQ(decode(m, copy, name), Result::Done);
    EXPECT_STREQ(name, "Night kit");
    EXPECT_EQ(copy.length, p.length);
    EXPECT_EQ(copy.scale, p.scale);
    EXPECT_EQ(copy.swing, p.swing);
    for (int t = 0; t < 16; ++t) {
        EXPECT_EQ(copy.tracks[t].enabled, p.tracks[t].enabled);
        for (int s = 0; s < 64; ++s) {
            EXPECT_EQ(copy.tracks[t].steps[s].pad_mask, p.tracks[t].steps[s].pad_mask);
            for (uint8_t pad = 0; pad < 16; ++pad)
                EXPECT_EQ(copy.tracks[t].steps[s].PadVelocity(pad),
                          p.tracks[t].steps[s].PadVelocity(pad));
            uint8_t a[PatternFile::kStepBytes], b[PatternFile::kStepBytes];
            PatternFile::EncodeStep(p.tracks[t].steps[s], a);
            PatternFile::EncodeStep(copy.tracks[t].steps[s], b);
            EXPECT_EQ(std::memcmp(a, b, sizeof(a)), 0);
        }
    }
}
TEST(PatternFileTest, RejectsEveryTruncatedPrefixAndIoFailure) {
    auto full = encoded(Sequencer::Pattern{});
    for (size_t n = 0; n < full.bytes.size(); ++n) {
        Memory m;
        m.bytes.assign(full.bytes.begin(), full.bytes.begin() + n);
        Sequencer::Pattern p;
        char name[24]{};
        EXPECT_NE(decode(m, p, name), Result::Done) << n;
    }
    full.fail_at = 100;
    Sequencer::Pattern p;
    char name[24]{};
    EXPECT_NE(decode(full, p, name), Result::Done);
    Memory bad;
    bad.fail_at = 100;
    PatternFile::Encoder w(bad.io(), p, "Name");
    Result result = Result::More;
    for (int i = 0; i < 1100 && result == Result::More; ++i)
        result = w.Advance();
    EXPECT_EQ(result, Result::IoError);
}
TEST(PatternFileTest, RejectsInvalidMetadataStepsAndDuplicateChunks) {
    auto full = encoded(Sequencer::Pattern{});
    const std::pair<size_t, uint8_t> bad[] = {{4, 1},
                                              {7, 1},  // older major version
                                              {44, 0},
                                              {45, 6},
                                              {46, 49},
                                              {47, 1},
                                              {56, 4},
                                              {57, 2},
                                              {58, 128},  // velocity
                                              {59, 101},  // probability
                                              {62, 9},    // retrig count
                                              {92, 1},    // pad bit with no velocity
                                              {94, 1}};   // pad velocity with no pad bit
    for (auto mutation: bad) {
        auto m = full;
        m.bytes[mutation.first] = mutation.second;
        Sequencer::Pattern p;
        char name[24]{};
        EXPECT_NE(decode(m, p, name), Result::Done) << mutation.first;
    }
    auto duplicate = full;
    duplicate.bytes.insert(duplicate.bytes.end(), full.bytes.begin() + 12, full.bytes.begin() + 48);
    Sequencer::Pattern p;
    char name[24]{};
    EXPECT_EQ(decode(duplicate, p, name), Result::Invalid);
    auto partial = full;
    partial.bytes.push_back(0);
    EXPECT_NE(decode(partial, p, name), Result::Done);
}
TEST(PatternFileTest, SkipsUnknownChunksWithBoundedReadsAndRejectsOversize) {
    auto m = encoded(Sequencer::Pattern{});
    Wxcf::Writer extra(m.io());
    std::vector<uint8_t> unknown(4096, 42);
    ASSERT_EQ(extra.WriteChunk(999, 0xff00, unknown.data(), static_cast<uint32_t>(unknown.size())),
              Wxcf::Result::Ok);
    Sequencer::Pattern p;
    char name[24]{};
    EXPECT_EQ(decode(m, p, name), Result::Done);
    auto bad = encoded(p);
    ASSERT_EQ(Wxcf::Writer(bad.io()).BeginChunk(999, 0x100, UINT32_MAX), Wxcf::Result::Ok);
    EXPECT_EQ(decode(bad, p, name), Result::Invalid);
}
TEST(PatternFileTest, NamesAndDuplicateLocksCannotEnterAFile) {
    const char* bad[] = {"", " bad", "bad ", "../bad", "a/b", "123456789012345678901234"};
    Sequencer::Pattern p;
    for (auto name: bad) {
        Memory m;
        PatternFile::Encoder w(m.io(), p, name);
        EXPECT_EQ(w.Advance(), Result::Invalid);
        EXPECT_TRUE(m.bytes.empty());
    }
    p.tracks[0].steps[0].param_locks[0] = {1, 20};
    p.tracks[0].steps[0].param_locks[1] = {1, 30};
    Memory m;
    PatternFile::Encoder w(m.io(), p, "Good");
    EXPECT_EQ(w.Advance(), Result::Invalid);
}
}  // namespace

TEST(PatternFileTest, FourLanesAndBothRepresentationsPersistIndependently) {
    Sequencer::Pattern p;
    auto& step = p.tracks[15].steps[63];
    for (uint8_t i = 0; i < 4; ++i)
        step.notes[i] = {static_cast<uint8_t>(i * 40), 127, static_cast<uint16_t>(i * 100)};
    step.SetPad(0, 1);
    step.SetPad(9, 100);
    step.SetPad(15, 127);
    auto m = encoded(p);
    char name[24]{};
    Sequencer::Pattern copy;
    ASSERT_EQ(decode(m, copy, name), Result::Done);
    const auto& got = copy.tracks[15].steps[63];
    EXPECT_EQ(got.notes[3].gate_ticks, 300);
    EXPECT_EQ(got.pad_mask, 1u | (1u << 9) | (1u << 15));
    EXPECT_EQ(got.PadVelocity(0), 1);
    EXPECT_EQ(got.PadVelocity(9), 100);
    EXPECT_EQ(got.PadVelocity(15), 127);
    EXPECT_EQ(got.PadVelocity(8), 0);
}
TEST(PatternFileTest, PackedPadVelocitiesAreLosslessAndIndependent) {
    Sequencer::Step s;
    for (uint8_t pad = 0; pad < 16; ++pad)
        s.SetPad(pad, static_cast<uint8_t>(127 - pad * 8));
    for (uint8_t pad = 0; pad < 16; ++pad)
        EXPECT_EQ(s.PadVelocity(pad), 127 - pad * 8) << int(pad);
    s.SetPad(7, 0);
    EXPECT_FALSE(s.PadOn(7));
    EXPECT_EQ(s.PadVelocity(7), 0);
    EXPECT_EQ(s.PadVelocity(6), 127 - 6 * 8);
    EXPECT_EQ(s.PadVelocity(8), 127 - 8 * 8);
    EXPECT_TRUE(s.PadsCanonical());
    s.SetPad(3, 128);  // out of range: ignored
    EXPECT_EQ(s.PadVelocity(3), 127 - 3 * 8);
    EXPECT_EQ(sizeof(Sequencer::Step::pad_velocity_packed), 14u);
}
TEST(PatternFileTest, OlderVersionsAreRefused) {
    for (const uint16_t old_version: {uint16_t{0x0100}, uint16_t{0x0101}}) {
        auto m = encoded(Sequencer::Pattern{});
        Wxcf::detail::WriteU16LE(m.bytes.data() + 6, old_version);  // file header
        Sequencer::Pattern p;
        char name[24]{};
        EXPECT_EQ(decode(m, p, name), Result::Invalid) << old_version;
        // A current file header with an old Track chunk is refused too.
        auto chunk = encoded(Sequencer::Pattern{});
        Wxcf::detail::WriteU16LE(chunk.bytes.data() + 48 + 2, old_version);
        EXPECT_EQ(decode(chunk, p, name), Result::Invalid) << old_version;
    }
}
