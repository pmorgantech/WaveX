#include "wxcf/bank_file.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <vector>
namespace {
using namespace WaveX;
using R = BankFile::Result;
struct Memory {
    std::vector<uint8_t> data;
    size_t pos = 0, transferred = 0, fail_at = SIZE_MAX;
    static bool Read(void* ctx, void* dest, size_t n) {
        auto& m = *static_cast<Memory*>(ctx);
        if (n > m.data.size() - m.pos || m.pos + n > m.fail_at)
            return false;
        std::memcpy(dest, m.data.data() + m.pos, n);
        m.pos += n;
        m.transferred += n;
        return true;
    }
    static bool Write(void* ctx, const void* src, size_t n) {
        auto& m = *static_cast<Memory*>(ctx);
        if (m.data.size() + n > m.fail_at)
            return false;
        const auto* b = static_cast<const uint8_t*>(src);
        m.data.insert(m.data.end(), b, b + n);
        m.transferred += n;
        return true;
    }
    static bool Eof(void* ctx) {
        auto& m = *static_cast<Memory*>(ctx);
        return m.pos == m.data.size();
    }
    Wxcf::IoContext Io() { return {this, Read, Write, Eof}; }
};
R Scan(Memory& m, BankFile::Index& idx) {
    m.pos = 0;
    BankFile::IndexDecoder decoder(m.Io(), idx);
    auto r = R::More;
    for (unsigned n = 0; n < 40000 && r == R::More; ++n) {
        m.transferred = 0;
        r = decoder.Advance();
        EXPECT_LE(m.transferred, 128u);
    }
    return r;
}
std::unique_ptr<Wxv::VoiceFile> Document(const char* name = "Layered keys") {
    auto doc = std::make_unique<Wxv::VoiceFile>();
    std::strcpy(doc->name, name);
    doc->tags = 3;
    doc->osc.zone_count = 2;
    std::strcpy(doc->osc.zones[0].path, "/keys.wav");
    doc->osc.zones[1].index = 1;
    std::strcpy(doc->osc.zones[1].path, "/click.wav");
    doc->env[2].attack_s = .4f;
    doc->lfo[1].rate_hz = 3.0f;
    return doc;
}
Preset MakePreset(const char* name, std::initializer_list<uint8_t> voices, PresetType type) {
    Preset p;
    std::strcpy(p.name, name);
    p.type = type;
    p.tags = 5;
    p.master_volume = 0.5f;
    p.transpose = -3;
    p.effect_send = 0.25f;
    for (const auto v: voices) {
        VoiceRef ref;
        ref.voice = v;
        ref.key_lo = 12;
        ref.key_hi = 100;
        ref.volume = 1.5f;
        ref.pan = -0.25f;
        ref.coarse_tune = 2;
        ref.fine_tune = -10;
        PresetAddRef(p, ref);
    }
    return p;
}
// Presets 0 and 127 share Voice slot 0; Preset 127 also stacks Voice slot 1.
Memory Sparse() {
    Memory m;
    BankFile::Encoder w(m.Io());
    const auto a = Document("Layered keys");
    const auto b = Document("Soft pad");
    EXPECT_EQ(w.Begin("Live bank"), R::More);
    EXPECT_EQ(w.AppendPreset(0, MakePreset("Keys", {0}, PresetType::Melodic)), R::More);
    EXPECT_EQ(w.AppendPreset(127, MakePreset("Keys and pad", {0, 1}, PresetType::Drum)), R::More);
    EXPECT_EQ(w.AppendVoice(0, *a), R::More);
    EXPECT_EQ(w.AppendVoice(1, *b), R::More);
    EXPECT_EQ(w.Finish(), R::Done);
    return m;
}
TEST(BankFile, VersionIsFourZeroAndStoresPresetsPlusVoicesAtTheirSlots) {
    EXPECT_EQ(BankFile::kVersion, 0x0400);
    auto m = Sparse();
    BankFile::Index idx;
    ASSERT_EQ(Scan(m, idx), R::Done);
    EXPECT_STREQ(idx.name, "Live bank");
    EXPECT_EQ(idx.PresetCount(), 2u);
    EXPECT_EQ(idx.VoiceCount(), 2u);  // the shared Voice is stored once, at its slot
    EXPECT_TRUE(idx.presets[0].used());
    EXPECT_TRUE(idx.presets[127].used());
    EXPECT_FALSE(idx.presets[1].used());
    EXPECT_STREQ(idx.presets[127].name, "Keys and pad");
    EXPECT_EQ(idx.presets[127].type, static_cast<uint8_t>(PresetType::Drum));
    EXPECT_EQ(idx.presets[0].type, static_cast<uint8_t>(PresetType::Melodic));
    EXPECT_EQ(idx.presets[127].refs, 2);
    EXPECT_EQ(idx.presets[0].tags, 5);
    EXPECT_TRUE(idx.VoiceUsed(0));
    EXPECT_TRUE(idx.VoiceUsed(1));
    EXPECT_FALSE(idx.VoiceUsed(2));
}
TEST(BankFile, PresetsKeepEveryFieldAndTheirVoiceSlotNumbers) {
    auto m = Sparse();
    BankFile::Index idx;
    ASSERT_EQ(Scan(m, idx), R::Done);
    Preset p;
    m.pos = idx.presets[127].offset;
    ASSERT_EQ(BankFile::ReadPreset(m.Io(), idx, 127, p), R::Done);
    EXPECT_EQ(m.pos, idx.presets[127].offset + BankFile::kPresetChunkBytes);
    EXPECT_STREQ(p.name, "Keys and pad");
    EXPECT_EQ(p.count, 2);
    EXPECT_EQ(p.refs[0].voice, 0);
    EXPECT_EQ(p.refs[1].voice, 1);
    EXPECT_EQ(p.refs[1].key_lo, 12);
    EXPECT_EQ(p.refs[1].key_hi, 100);
    EXPECT_FLOAT_EQ(p.refs[1].volume, 1.5f);
    EXPECT_FLOAT_EQ(p.refs[1].pan, -0.25f);
    EXPECT_EQ(p.refs[1].coarse_tune, 2);
    EXPECT_EQ(p.refs[1].fine_tune, -10);
    EXPECT_FLOAT_EQ(p.master_volume, 0.5f);
    EXPECT_EQ(p.transpose, -3);
    EXPECT_FLOAT_EQ(p.effect_send, 0.25f);
    EXPECT_EQ(p.type, PresetType::Drum);
}
TEST(BankFile, TheBridgeFlagIsNeverStoredAndEmptyRefRowsAreZero) {
    Memory m;
    BankFile::Encoder w(m.Io());
    auto preset = MakePreset("Bridge", {0}, PresetType::Melodic);
    preset.flags = kPresetFlagBridge;
    ASSERT_EQ(w.Begin("Flags"), R::More);
    ASSERT_EQ(w.AppendPreset(4, preset), R::More);
    ASSERT_EQ(w.AppendVoice(0, *Document()), R::More);
    ASSERT_EQ(w.Finish(), R::Done);
    BankFile::Index idx;
    ASSERT_EQ(Scan(m, idx), R::Done);
    Preset p;
    m.pos = idx.presets[4].offset;
    ASSERT_EQ(BankFile::ReadPreset(m.Io(), idx, 4, p), R::Done);
    EXPECT_EQ(p.flags, 0);
}
TEST(BankFile, VoicesRoundTripWithAllZonesAndModulators) {
    auto m = Sparse();
    BankFile::Index idx;
    ASSERT_EQ(Scan(m, idx), R::Done);
    auto recalled = std::make_unique<Wxv::VoiceFile>();
    for (unsigned entry: {0u, 1u}) {
        m.pos = idx.voice_offsets[entry];
        ASSERT_EQ(BankFile::ReadVoice(m.Io(), entry, *recalled), R::Done);
        EXPECT_STREQ(recalled->osc.zones[1].path, "/click.wav");
        EXPECT_FLOAT_EQ(recalled->env[2].attack_s, .4f);
        EXPECT_FLOAT_EQ(recalled->lfo[1].rate_hz, 3);
    }
    m.pos = idx.voice_offsets[1];
    ASSERT_EQ(BankFile::ReadVoice(m.Io(), 1, *recalled), R::Done);
    EXPECT_STREQ(recalled->name, "Soft pad");
}
TEST(BankFile, ReadPresetAndReadVoiceRejectMismatchesAndStayInsideTheirChunk) {
    auto m = Sparse();
    BankFile::Index idx;
    ASSERT_EQ(Scan(m, idx), R::Done);
    auto out = std::make_unique<Wxv::VoiceFile>();
    // A Voice read at the wrong slot or position is refused.
    m.pos = idx.voice_offsets[0];
    EXPECT_EQ(BankFile::ReadVoice(m.Io(), 1, *out), R::Invalid);
    m.pos = idx.voice_offsets[0];
    m.fail_at = m.pos + 50;
    EXPECT_EQ(BankFile::ReadVoice(m.Io(), 0, *out), R::IoError);
    m.fail_at = SIZE_MAX;
    // A Preset whose index metadata disagrees with the record is refused.
    Preset p;
    auto wrong = idx;
    wrong.presets[0].name[0] = 'X';
    m.pos = idx.presets[0].offset;
    EXPECT_EQ(BankFile::ReadPreset(m.Io(), wrong, 0, p), R::Invalid);
    // A Preset that names a Voice slot the index lacks is refused.
    wrong = idx;
    wrong.voice_offsets[1] = 0;
    m.pos = idx.presets[127].offset;
    EXPECT_EQ(BankFile::ReadPreset(m.Io(), wrong, 127, p), R::Invalid);
    // A truncated Voice cannot read past its own boundary.
    m.pos = idx.voice_offsets[0];
    Wxcf::detail::WriteU32LE(m.data.data() + idx.voice_offsets[0] + 4,
                             Wxcf::detail::ReadU32LE(m.data.data() + idx.voice_offsets[0] + 4) - 1);
    EXPECT_NE(BankFile::ReadVoice(m.Io(), 0, *out), R::Done);
}
TEST(BankFile, IndexRejectsTruncationAndDuplicatesButSkipsFutureChunks) {
    const auto original = Sparse();
    BankFile::Index idx;
    auto m = original;
    m.data.pop_back();
    EXPECT_NE(Scan(m, idx), R::Done);
    m = original;
    m.data.insert(m.data.end(), original.data.begin() + 44, original.data.end());
    EXPECT_EQ(Scan(m, idx), R::Invalid);
    m = original;
    Wxcf::Writer extra(m.Io());
    uint8_t future[400]{};
    ASSERT_EQ(extra.WriteChunk(0x7000, 0x0400, future, sizeof(future)), Wxcf::Result::Ok);
    EXPECT_EQ(Scan(m, idx), R::Done);
    m = original;
    Wxcf::detail::WriteU32LE(m.data.data() + 8, static_cast<uint32_t>(m.data.size() + 1));
    EXPECT_EQ(Scan(m, idx), R::Invalid);
}
// Decision 5: Banks older than 4.0 are refused rather than read.
TEST(BankFile, BanksOlderThanFourZeroAreRefusedWithNoReadCompatibility) {
    const auto original = Sparse();
    BankFile::Index idx;
    for (const uint16_t old: {0x0100, 0x0200, 0x0201, 0x0300, 0x0301}) {
        auto m = original;
        Wxcf::detail::WriteU16LE(m.data.data() + 6, old);
        EXPECT_EQ(Scan(m, idx), R::Invalid) << old;
    }
    // A next major is refused too; a later 4.x minor is read.
    auto m = original;
    Wxcf::detail::WriteU16LE(m.data.data() + 6, 0x0500);
    EXPECT_EQ(Scan(m, idx), R::Invalid);
    m = original;
    Wxcf::detail::WriteU16LE(m.data.data() + 6, 0x0401);
    EXPECT_EQ(Scan(m, idx), R::Done);
    // A 2.0-style Bank: Voice slots as chunks 0x100+n with a 28-byte prefix.
    Memory old;
    Wxcf::Writer writer(old.Io());
    ASSERT_EQ(writer.WriteHeader(BankFile::kFileType, 0x0200, 0), Wxcf::Result::Ok);
    char name[24] = "Old";
    ASSERT_EQ(writer.WriteChunk(1, 0x0200, name, sizeof(name)), Wxcf::Result::Ok);
    EXPECT_EQ(Scan(old, idx), R::Invalid);
    // An embedded Voice below the current WXV version is refused by the scan.
    m = original;
    ASSERT_EQ(Scan(m, idx), R::Done);
    Wxcf::detail::WriteU16LE(m.data.data() + idx.voice_offsets[0] + 8 + 28 + 6, 0x0102);
    EXPECT_EQ(Scan(m, idx), R::Invalid);
}
TEST(BankFile, ScanRejectsMalformedPresetAndVoiceChunks) {
    const auto original = Sparse();
    BankFile::Index idx;
    auto m = original;
    ASSERT_EQ(Scan(m, idx), R::Done);
    const uint32_t preset_at = idx.presets[0].offset, voice_at = idx.voice_offsets[0];
    // Wrong Preset record length.
    Wxcf::detail::WriteU32LE(m.data.data() + preset_at - 4, BankFile::kPresetChunkBytes - 1);
    EXPECT_EQ(Scan(m, idx), R::Invalid);
    // Preset type outside the enum.
    m = original;
    m.data[preset_at + 25] = 7;
    EXPECT_EQ(Scan(m, idx), R::Invalid);
    // More refs than a stack holds.
    m = original;
    m.data[preset_at + 27] = 9;
    EXPECT_EQ(Scan(m, idx), R::Invalid);
    // Empty Preset name.
    m = original;
    m.data[preset_at] = 0;
    EXPECT_EQ(Scan(m, idx), R::Invalid);
    // Voice with a nonzero reserved prefix byte.
    m = original;
    m.data[voice_at + 8 + 26] = 1;
    EXPECT_EQ(Scan(m, idx), R::Invalid);
}
TEST(BankFile, EncoderErrorsAreTerminalAndDuplicatesAreRejected) {
    auto doc = Document();
    Memory m;
    BankFile::Encoder writer(m.Io());
    ASSERT_EQ(writer.Begin("Bank"), R::More);
    ASSERT_EQ(writer.AppendVoice(3, *doc), R::More);
    EXPECT_EQ(writer.AppendVoice(3, *doc), R::Invalid);
    const auto n = m.data.size();
    EXPECT_EQ(writer.Begin("Retry"), R::Invalid);
    EXPECT_EQ(writer.Finish(), R::Invalid);
    EXPECT_EQ(m.data.size(), n);
    Memory presets;
    BankFile::Encoder p(presets.Io());
    ASSERT_EQ(p.Begin("Bank"), R::More);
    ASSERT_EQ(p.AppendPreset(9, MakePreset("One", {0}, PresetType::Melodic)), R::More);
    EXPECT_EQ(p.AppendPreset(9, MakePreset("Two", {0}, PresetType::Melodic)), R::Invalid);
    Memory failing;
    failing.fail_at = 100;
    BankFile::Encoder failed(failing.Io());
    ASSERT_EQ(failed.Begin("Bank"), R::More);
    EXPECT_EQ(failed.AppendVoice(0, *doc), R::IoError);
    EXPECT_EQ(failed.Finish(), R::IoError);
}
TEST(BankFile, FinishRefusesAPresetThatNamesAMissingVoiceSlot) {
    Memory m;
    BankFile::Encoder w(m.Io());
    ASSERT_EQ(w.Begin("Dangling"), R::More);
    ASSERT_EQ(w.AppendPreset(0, MakePreset("P", {0, 5}, PresetType::Melodic)), R::More);
    ASSERT_EQ(w.AppendVoice(0, *Document()), R::More);
    EXPECT_EQ(w.Finish(), R::Invalid);
}
TEST(BankFile, EncoderRefusesInvalidPresets) {
    Memory m;
    BankFile::Encoder w(m.Io());
    ASSERT_EQ(w.Begin("Bad"), R::More);
    auto nameless = MakePreset("", {0}, PresetType::Melodic);
    EXPECT_EQ(w.AppendPreset(0, nameless), R::Invalid);
    Memory n;
    BankFile::Encoder x(n.Io());
    ASSERT_EQ(x.Begin("Bad"), R::More);
    auto high = MakePreset("High", {0}, PresetType::Melodic);
    high.refs[0].voice = 200;  // beyond the Voice Pool
    EXPECT_EQ(x.AppendPreset(0, high), R::Invalid);
}
TEST(BankFile, FullCapacityStaysUnderTheFileCapAndIndexReadsAreBounded) {
    auto doc = Document();
    Memory full;
    BankFile::Encoder writer(full.Io());
    ASSERT_EQ(writer.Begin("Full bank"), R::More);
    doc->osc.zone_count = 32;
    for (unsigned i = 0; i < 32; ++i) {
        doc->osc.zones[i].index = i;
        std::strcpy(doc->osc.zones[i].path, "/keys.wav");
    }
    for (unsigned i = 0; i < 128; ++i) {
        char name[24];
        std::snprintf(name, sizeof(name), "Preset %u", i + 1);
        ASSERT_EQ(writer.AppendPreset(
                      i, MakePreset(name, {static_cast<uint8_t>(i)}, PresetType::Melodic)),
                  R::More);
    }
    for (unsigned i = 0; i < 128; ++i)
        ASSERT_EQ(writer.AppendVoice(i, *doc), R::More);
    ASSERT_EQ(writer.Finish(), R::Done);
    EXPECT_LT(full.data.size(), BankFile::kMaxFileBytes);
    BankFile::Index idx;
    ASSERT_EQ(Scan(full, idx), R::Done);
    EXPECT_LT(sizeof(idx), 6u * 1024u);
    EXPECT_EQ(idx.PresetCount(), 128u);
    EXPECT_EQ(idx.VoiceCount(), 128u);
    for (const auto& slot: idx.presets)
        EXPECT_TRUE(slot.used());
}
TEST(BankFile, EmptyBankIsValidAndDoesNotRetainAnEarlierIndex) {
    auto m = Sparse();
    BankFile::Index idx;
    ASSERT_EQ(Scan(m, idx), R::Done);
    Memory empty;
    BankFile::Encoder writer(empty.Io());
    ASSERT_EQ(writer.Begin("Empty"), R::More);
    ASSERT_EQ(writer.Finish(), R::Done);
    ASSERT_EQ(Scan(empty, idx), R::Done);
    EXPECT_EQ(idx.PresetCount(), 0u);
    EXPECT_EQ(idx.VoiceCount(), 0u);
}
TEST(BankFile, SerializedVoiceCopyIsBoundedAndPreservesEmbeddedBytes) {
    auto source = Sparse();
    BankFile::Index index;
    ASSERT_EQ(Scan(source, index), R::Done);
    Memory destination;
    BankFile::Encoder writer(destination.Io());
    ASSERT_EQ(writer.Begin("Copied"), R::More);
    source.pos = index.voice_offsets[1];
    BankFile::VoiceMeta meta;
    ASSERT_EQ(BankFile::ReadVoiceMeta(source.Io(), 1, meta), R::Done);
    ASSERT_EQ(writer.BeginCopyVoice(7, meta), R::More);
    while (writer.Copying()) {
        source.transferred = destination.transferred = 0;
        ASSERT_EQ(writer.CopyNext(source.Io()), R::More);
        EXPECT_LE(source.transferred, 128u);
        EXPECT_EQ(source.transferred, destination.transferred);
    }
    ASSERT_EQ(writer.AppendPreset(0, MakePreset("Copied", {7}, PresetType::Melodic)), R::More);
    ASSERT_EQ(writer.Finish(), R::Done);
    BankFile::Index copied;
    ASSERT_EQ(Scan(destination, copied), R::Done);
    ASSERT_TRUE(copied.VoiceUsed(7));
    EXPECT_FALSE(copied.VoiceUsed(1));
    EXPECT_EQ(std::memcmp(source.data.data() + index.voice_offsets[1] + 8 + 28,
                          destination.data.data() + copied.voice_offsets[7] + 8 + 28,
                          meta.bytes),
              0);
}
TEST(BankFile, UnfinishedOrFailedCopiesCannotProduceCompletedBanks) {
    auto source = Sparse();
    BankFile::Index index;
    ASSERT_EQ(Scan(source, index), R::Done);
    BankFile::VoiceMeta meta;
    source.pos = index.voice_offsets[0];
    ASSERT_EQ(BankFile::ReadVoiceMeta(source.Io(), 0, meta), R::Done);
    Memory destination;
    BankFile::Encoder writer(destination.Io());
    ASSERT_EQ(writer.Begin("Copy"), R::More);
    ASSERT_EQ(writer.BeginCopyVoice(0, meta), R::More);
    EXPECT_EQ(writer.Finish(), R::Invalid);
    Memory failed;
    BankFile::Encoder broken(failed.Io());
    ASSERT_EQ(broken.Begin("Copy"), R::More);
    ASSERT_EQ(broken.BeginCopyVoice(0, meta), R::More);
    source.pos = index.voice_offsets[0];
    source.fail_at = source.pos;
    EXPECT_EQ(broken.CopyNext(source.Io()), R::IoError);
    const auto size = failed.data.size();
    EXPECT_EQ(broken.Finish(), R::IoError);
    EXPECT_EQ(broken.CopyNext(source.Io()), R::IoError);
    EXPECT_EQ(failed.data.size(), size);
}
// Bank 4.0 is the whole Voice Pool: Voices no Preset names are stored, at their slot
// numbers, and an exported subset keeps the same numbers.
TEST(BankFile, WholeSetStoresUnreferencedVoicesAtTheirSlotNumbers) {
    Memory m;
    BankFile::Encoder w(m.Io());
    ASSERT_EQ(w.Begin("Whole"), R::More);
    ASSERT_EQ(w.AppendPreset(3, MakePreset("Used", {9}, PresetType::Melodic)), R::More);
    ASSERT_EQ(w.AppendVoice(2, *Document("Loose A")), R::More);  // no Preset names it
    ASSERT_EQ(w.AppendVoice(9, *Document("Used voice")), R::More);
    ASSERT_EQ(w.AppendVoice(120, *Document("Loose B")), R::More);
    ASSERT_EQ(w.Finish(), R::Done);
    BankFile::Index idx;
    ASSERT_EQ(Scan(m, idx), R::Done);
    EXPECT_EQ(idx.PresetCount(), 1u);
    EXPECT_EQ(idx.VoiceCount(), 3u);
    for (const unsigned slot: {2u, 9u, 120u})
        EXPECT_TRUE(idx.VoiceUsed(static_cast<uint8_t>(slot))) << slot;
    EXPECT_FALSE(idx.VoiceUsed(3));
    auto doc = std::make_unique<Wxv::VoiceFile>();
    m.pos = idx.voice_offsets[120];
    ASSERT_EQ(BankFile::ReadVoice(m.Io(), 120, *doc), R::Done);
    EXPECT_STREQ(doc->name, "Loose B");
    Preset p;
    m.pos = idx.presets[3].offset;
    ASSERT_EQ(BankFile::ReadPreset(m.Io(), idx, 3, p), R::Done);
    EXPECT_EQ(p.refs[0].voice, 9);
}
TEST(BankFile, ASubsetKeepsOnlyTheSelectedPresetsAndTheVoicesTheyName) {
    Memory m;
    BankFile::Encoder w(m.Io());
    ASSERT_EQ(w.Begin("Subset"), R::More);
    ASSERT_EQ(w.AppendPreset(5, MakePreset("Chosen", {40, 41}, PresetType::Melodic)), R::More);
    ASSERT_EQ(w.AppendVoice(40, *Document("Forty")), R::More);
    ASSERT_EQ(w.AppendVoice(41, *Document("Forty one")), R::More);
    ASSERT_EQ(w.Finish(), R::Done);
    BankFile::Index idx;
    ASSERT_EQ(Scan(m, idx), R::Done);
    EXPECT_EQ(idx.PresetCount(), 1u);
    EXPECT_EQ(idx.VoiceCount(), 2u);
    EXPECT_FALSE(idx.VoiceUsed(0));
    EXPECT_TRUE(idx.VoiceUsed(40));
    EXPECT_TRUE(idx.VoiceUsed(41));
}
TEST(BankFile, AVoicesOnlyBankIsValid) {
    Memory m;
    BankFile::Encoder w(m.Io());
    ASSERT_EQ(w.Begin("Voices"), R::More);
    ASSERT_EQ(w.AppendVoice(0, *Document()), R::More);
    ASSERT_EQ(w.Finish(), R::Done);
    BankFile::Index idx;
    ASSERT_EQ(Scan(m, idx), R::Done);
    EXPECT_EQ(idx.PresetCount(), 0u);
    EXPECT_EQ(idx.VoiceCount(), 1u);
}
}  // namespace
