#pragma once

// Foreground Bank container, version 4.0 (Voice/Preset roadmap Stage 7c,
// decision 16): up to 128 numbered Preset slots plus up to 128 numbered Voice
// slots. A whole-set Bank holds the whole Voice Pool, including Voices no Preset
// references; an exported subset holds the selected Presets and the Voices they
// name. Voices are stored at their Voice Pool slot numbers and a Preset's Voice
// references are those slot numbers. An importer places Voices into whatever
// Voice Pool slots are free (Add / Replace) and rewrites the references, or
// installs slot n at slot n (Replace complete set). Only the index stays
// resident. Preset records are fixed size; Voices are embedded WXV streams,
// read through the existing WXV reader. Samples remain path references.
// A caller publishes an index only after IndexDecoder::Advance returns Done.
#include "wxcf/pattern_file.hpp"
#include "wxcf/preset_record.hpp"
#include "wxv/wxv.hpp"
#include <cstring>

namespace WaveX {
namespace BankFile {
using PatternFile::Result;
// 3.0: a Bank stores Presets plus the Voices they reference, as a deduplicated
// Voice table (Stage 6c). 4.0 (Stage 7c): a Bank stores the whole Voice Pool at
// its slot numbers plus Presets that name those slots. Banks written before 4.0
// are refused, never converted, and the user recreates them (decision 5).
constexpr uint16_t kFileType = 7, kVersion = 0x0400;
constexpr uint16_t kPresetSlots = kPresetPoolCapacity;
constexpr uint16_t kVoiceEntries = kVoicePoolCapacity;
static_assert(kPresetSlots == 128 && kVoiceEntries == 128, "Bank 4.0 stores 128 + 128 entries");
constexpr uint16_t kPresetChunkBase = 0x100, kVoiceChunkBase = 0x200;
constexpr uint32_t kVoicePrefixBytes = 28;  // name[24], tags, three zero bytes
constexpr uint32_t kMaxDocumentBytes = 64 * 1024;
// A whole Voice Pool of maximum-size Voices must fit (128 x 64 KiB) plus the Presets.
constexpr uint32_t kMaxFileBytes = 8 * 1024 * 1024 + 64 * 1024;
constexpr uint32_t kPresetChunkBytes = PresetCodec::kBytes;

struct PresetSlot {
    char name[24]{};
    uint8_t tags = 0;
    uint8_t type = 0;  // PresetType
    uint8_t refs = 0;  // Voice references in the stack
    uint8_t reserved = 0;
    uint32_t offset = 0;  // Preset record start (payload); 0 means the slot is empty
    bool used() const { return offset != 0; }
};
struct Index {
    char name[24]{};
    PresetSlot presets[kPresetSlots]{};
    // Start of each Voice chunk (its 8-byte header); entry n is Voice slot n. 0 means
    // the Bank holds no Voice at that slot.
    uint32_t voice_offsets[kVoiceEntries]{};
    uint16_t PresetCount() const {
        uint16_t n = 0;
        for (const auto& p: presets)
            n = static_cast<uint16_t>(n + p.used());
        return n;
    }
    uint16_t VoiceCount() const {
        uint16_t n = 0;
        for (const auto offset: voice_offsets)
            n = static_cast<uint16_t>(n + (offset != 0));
        return n;
    }
    bool VoiceUsed(uint8_t entry) const { return entry < kVoiceEntries && voice_offsets[entry]; }
};
static_assert(sizeof(Index) < 6 * 1024, "Bank residency is an index, not 128 Presets and Voices");

inline bool ValidName(const char* name) {
    return PatternFile::ValidName(name);
}

// Embedded Voice names are labels, not Bank filenames. Imported SFZ
// labels can contain punctuation (including the extension); preserve them.
inline bool ValidVoiceName(const char* name) {
    if (!name || !name[0])
        return false;
    for (size_t i = 0; i < 24; ++i) {
        const auto c = static_cast<unsigned char>(name[i]);
        if (!c)
            return true;
        if (c < 32 || c == 127 || c == '/' || c == '\\')
            return false;
    }
    return false;
}

// A Voice slot's prefix: the metadata that precedes its WXV stream.
struct VoiceMeta {
    char name[24]{};
    uint8_t tags = 0;
    uint32_t bytes = 0;  // exact WXV length
};

namespace detail {
struct Bits128 {
    uint32_t w[4]{};
    bool Test(unsigned i) const { return i < 128 && ((w[i / 32] >> (i % 32)) & 1u); }
    void Set(unsigned i) {
        if (i < 128)
            w[i / 32] |= uint32_t{1} << (i % 32);
    }
    bool Subset(const Bits128& o) const {
        for (unsigned k = 0; k < 4; ++k)
            if (w[k] & ~o.w[k])
                return false;
        return true;
    }
};
}  // namespace detail

// Sequential new-file writer. One whole Preset or Voice per Append: caller must
// schedule this foreground work and own its WXV scratch. Never callback-safe.
// Copies of unchanged serialized Voices belong to the SD transaction adapter.
// Finish() refuses a Bank whose Presets name a Voice slot never written.
class Encoder {
   public:
    Encoder(Wxcf::IoContext io) : io_(io), writer_(io) {}
    Result Begin(const char* name) {
        if (result_ != Result::More)
            return result_;
        if (started_ || !ValidName(name))
            return Fail(Result::Invalid);
        char saved[24]{};
        std::strncpy(saved, name, sizeof(saved) - 1);
        if (writer_.WriteHeader(kFileType, kVersion, 0) != Wxcf::Result::Ok ||
            writer_.WriteChunk(1, kVersion, saved, sizeof(saved)) != Wxcf::Result::Ok)
            return Fail(Result::IoError);
        started_ = true;
        return result_;
    }
    // `preset.refs[i].voice` are Voice slot numbers. The Bridge flag is never
    // stored: a Preset in a Bank was made by the user.
    Result AppendPreset(uint8_t slot, const Preset& preset) {
        if (result_ != Result::More)
            return result_;
        if (!started_ || copying_ || slot >= kPresetSlots || preset_seen_.Test(slot) ||
            !PresetCodec::Name(preset.name) || !PresetCheck::Valid(preset) ||
            written_ > kMaxFileBytes - 8 - kPresetChunkBytes)
            return Fail(Result::Invalid);
        Preset stored = preset;
        stored.flags = 0;
        uint8_t record[kPresetChunkBytes];
        PresetCodec::Encode(record, stored);
        if (writer_.WriteChunk(
                static_cast<uint16_t>(kPresetChunkBase + slot), kVersion, record, sizeof(record)) !=
            Wxcf::Result::Ok)
            return Fail(Result::IoError);
        preset_seen_.Set(slot);
        for (uint8_t i = 0; i < preset.count; ++i)
            referenced_.Set(preset.refs[i].voice);
        written_ += 8 + kPresetChunkBytes;
        return result_;
    }
    Result AppendVoice(uint8_t entry, const Wxv::VoiceFile& doc) {
        if (result_ != Result::More)
            return result_;
        if (!started_ || copying_ || entry >= kVoiceEntries || voice_seen_.Test(entry) ||
            !ValidVoiceName(doc.name))
            return Fail(Result::Invalid);
        const uint32_t bytes = Wxv::detail::TotalFileSize(doc);
        if (bytes > kMaxDocumentBytes || written_ > kMaxFileBytes - 8 - kVoicePrefixBytes - bytes)
            return Fail(Result::Invalid);
        uint8_t prefix[kVoicePrefixBytes]{};
        std::memcpy(prefix, doc.name, sizeof(doc.name));
        prefix[24] = doc.tags;
        if (writer_.BeginChunk(static_cast<uint16_t>(kVoiceChunkBase + entry),
                               kVersion,
                               kVoicePrefixBytes + bytes) != Wxcf::Result::Ok ||
            writer_.WriteData(prefix, sizeof(prefix)) != Wxcf::Result::Ok ||
            Wxv::Write(io_, doc) != Wxv::Result::Ok)
            return Fail(Result::IoError);
        voice_seen_.Set(entry);
        written_ += 8 + kVoicePrefixBytes + bytes;
        return result_;
    }
    // Copy an already indexed WXV without decoding/re-encoding its extensions.
    // Caller positions a stable read-only source at the WXV stream (after the
    // prefix). Each CopyNext transfers at most 128 bytes; `meta` comes from
    // ReadVoiceMeta.
    Result BeginCopyVoice(uint8_t entry, const VoiceMeta& meta) {
        if (result_ != Result::More)
            return result_;
        if (!started_ || copying_ || entry >= kVoiceEntries || voice_seen_.Test(entry) ||
            !ValidVoiceName(meta.name) || meta.bytes < 12 || meta.bytes > kMaxDocumentBytes ||
            written_ > kMaxFileBytes - 8 - kVoicePrefixBytes - meta.bytes)
            return Fail(Result::Invalid);
        uint8_t prefix[kVoicePrefixBytes]{};
        std::memcpy(prefix, meta.name, sizeof(meta.name));
        prefix[24] = meta.tags;
        if (writer_.BeginChunk(static_cast<uint16_t>(kVoiceChunkBase + entry),
                               kVersion,
                               kVoicePrefixBytes + meta.bytes) != Wxcf::Result::Ok ||
            writer_.WriteData(prefix, sizeof(prefix)) != Wxcf::Result::Ok)
            return Fail(Result::IoError);
        voice_seen_.Set(entry);
        copying_ = meta.bytes;
        written_ += 8 + kVoicePrefixBytes + meta.bytes;
        return result_;
    }
    Result CopyNext(Wxcf::IoContext source) {
        if (result_ != Result::More)
            return result_;
        if (!copying_ || !source.read)
            return Fail(Result::Invalid);
        uint8_t bytes[128];
        const uint32_t n = copying_ < sizeof(bytes) ? copying_ : 128u;
        if (!source.read(source.user_data, bytes, n) ||
            writer_.WriteData(bytes, n) != Wxcf::Result::Ok)
            return Fail(Result::IoError);
        copying_ -= static_cast<uint32_t>(n);
        return result_;
    }
    bool Copying() const { return copying_ != 0; }
    Result Finish() {
        if (result_ == Result::More)
            result_ = started_ && !copying_ && referenced_.Subset(voice_seen_) ? Result::Done
                                                                               : Result::Invalid;
        return result_;
    }

   private:
    Result Fail(Result result) { return result_ = result; }
    Wxcf::IoContext io_;
    Wxcf::Writer writer_;
    bool started_ = false;
    detail::Bits128 preset_seen_, voice_seen_, referenced_;
    uint32_t written_ = 12 + 8 + 24, copying_ = 0;
    Result result_ = Result::More;
};

// Scans framing, Preset headers and Voice slot framing without retaining or
// decoding every record. Preset bodies and Voice documents are validated by
// ReadPreset / ReadVoice when imported. This permits a bounded index scan
// regardless of the number of zones in a Voice. Each Advance transfers at most
// 128 bytes.
class IndexDecoder {
   public:
    IndexDecoder(Wxcf::IoContext io, Index& index) : reader_(io), out_(index) {
        // Reset in small records; never materialize a full index on the MCU stack.
        std::memset(out_.name, 0, sizeof(out_.name));
        for (auto& slot: out_.presets)
            slot = PresetSlot{};
        for (auto& offset: out_.voice_offsets)
            offset = 0;
    }
    Result Advance() {
        if (result_ != Result::More)
            return result_;
        if (!started_) {
            uint16_t type = 0, version = 0;
            if (reader_.ReadHeader(type, version, declared_) != Wxcf::Result::Ok)
                return Fail(Result::IoError);
            if (type != kFileType || version < kVersion ||
                Wxcf::VersionMajor(version) != Wxcf::VersionMajor(kVersion) ||
                declared_ > kMaxFileBytes || (declared_ && declared_ < 12))
                return Fail(Result::Invalid);
            started_ = true;
            return result_;
        }
        if (skip_) {
            const uint32_t n = skip_ < 128 ? skip_ : 128;
            if (reader_.SkipPayload(n) != Wxcf::Result::Ok)
                return Fail(Result::IoError);
            skip_ -= n;
            return result_;
        }
        Wxcf::ChunkHeader chunk;
        const auto read = reader_.NextChunkHeader(chunk);
        if (read == Wxcf::Result::EndOfFile)
            return result_ = head_ && (!declared_ || declared_ == consumed_) ? Result::Done
                                                                             : Result::Invalid;
        if (read != Wxcf::Result::Ok)
            return Fail(Result::IoError);
        if (chunk.payload_len > kMaxFileBytes - 8 ||
            consumed_ > kMaxFileBytes - 8 - chunk.payload_len)
            return Fail(Result::Invalid);
        const uint32_t payload_start = consumed_ + 8;
        consumed_ += 8 + chunk.payload_len;
        if (declared_ && consumed_ > declared_)
            return Fail(Result::Invalid);
        const bool major_ok =
            Wxcf::VersionMajor(chunk.chunk_version) == Wxcf::VersionMajor(kVersion);
        if (chunk.chunk_id == 1) {
            if (head_ || chunk.payload_len != sizeof(out_.name) || !major_ok)
                return Fail(Result::Invalid);
            if (reader_.ReadPayload(out_.name, sizeof(out_.name)) != Wxcf::Result::Ok)
                return Fail(Result::IoError);
            if (!ValidName(out_.name))
                return Fail(Result::Invalid);
            head_ = true;
        } else if (chunk.chunk_id >= kPresetChunkBase &&
                   chunk.chunk_id < kPresetChunkBase + kPresetSlots) {
            auto& slot = out_.presets[chunk.chunk_id - kPresetChunkBase];
            if (slot.used() || !major_ok || chunk.payload_len != kPresetChunkBytes)
                return Fail(Result::Invalid);
            uint8_t head[PresetCodec::kHeadBytes];
            if (reader_.ReadPayload(head, sizeof(head)) != Wxcf::Result::Ok)
                return Fail(Result::IoError);
            std::memcpy(slot.name, head, sizeof(slot.name));
            slot.tags = head[24];
            slot.type = head[25];
            slot.refs = head[27];
            slot.offset = payload_start;
            if (!PresetCodec::Name(slot.name) || head[25] > 1 || head[27] > kMaxPresetRefs ||
                head[37] || head[38] || head[39]) {
                slot.offset = 0;
                return Fail(Result::Invalid);
            }
            skip_ = kPresetChunkBytes - sizeof(head);
        } else if (chunk.chunk_id >= kVoiceChunkBase &&
                   chunk.chunk_id < kVoiceChunkBase + kVoiceEntries) {
            auto& offset = out_.voice_offsets[chunk.chunk_id - kVoiceChunkBase];
            if (offset || !major_ok || chunk.payload_len < kVoicePrefixBytes + 12 ||
                chunk.payload_len > kVoicePrefixBytes + kMaxDocumentBytes)
                return Fail(Result::Invalid);
            uint8_t prefix[kVoicePrefixBytes], header[12];
            if (reader_.ReadPayload(prefix, sizeof(prefix)) != Wxcf::Result::Ok ||
                reader_.ReadPayload(header, sizeof(header)) != Wxcf::Result::Ok)
                return Fail(Result::IoError);
            const uint32_t bytes = chunk.payload_len - kVoicePrefixBytes;
            const uint32_t length = Wxcf::detail::ReadU32LE(header + 8);
            if (!ValidVoiceName(reinterpret_cast<const char*>(prefix)) || prefix[25] ||
                prefix[26] || prefix[27] || std::memcmp(header, Wxcf::kMagic, 4) ||
                Wxcf::detail::ReadU16LE(header + 4) != Wxv::kFileType ||
                Wxcf::detail::ReadU16LE(header + 6) < Wxv::kFileVersion ||
                Wxcf::VersionMajor(Wxcf::detail::ReadU16LE(header + 6)) !=
                    Wxcf::VersionMajor(Wxv::kFileVersion) ||
                (length && length != bytes))
                return Fail(Result::Invalid);
            offset = payload_start - 8;
            skip_ = bytes - 12;
        } else
            skip_ = chunk.payload_len;
        return result_;
    }

   private:
    Result Fail(Result result) { return result_ = result; }
    Wxcf::Reader reader_;
    Index& out_;
    uint32_t consumed_ = 12, declared_ = 0, skip_ = 0;
    bool started_ = false, head_ = false;
    Result result_ = Result::More;
};

// Caller positions its read-only stream at index.presets[slot].offset. Decodes
// and validates the whole record; every Voice reference must name an entry of
// the Bank. References are still Voice slot numbers. The Bridge flag is
// cleared: an imported Preset is the user's.
inline Result ReadPreset(Wxcf::IoContext input, const Index& index, uint8_t slot, Preset& out) {
    if (slot >= kPresetSlots || !index.presets[slot].used() || !input.read)
        return Result::Invalid;
    uint8_t record[kPresetChunkBytes];
    if (!input.read(input.user_data, record, sizeof(record)))
        return Result::IoError;
    const auto& meta = index.presets[slot];
    Preset preset;
    if (!PresetCodec::Decode(record, preset) || std::memcmp(preset.name, meta.name, 24) ||
        preset.tags != meta.tags || static_cast<uint8_t>(preset.type) != meta.type ||
        preset.count != meta.refs)
        return Result::Invalid;
    for (uint8_t i = 0; i < preset.count; ++i)
        if (!index.VoiceUsed(preset.refs[i].voice))
            return Result::Invalid;
    preset.flags = 0;
    out = preset;
    return Result::Done;
}

// Caller positions its read-only stream at index.voice_offsets[entry] (the
// chunk header). Reads the chunk framing and prefix; leaves the stream at the
// start of the WXV document.
inline Result ReadVoiceMeta(Wxcf::IoContext input, uint8_t entry, VoiceMeta& out) {
    if (entry >= kVoiceEntries || !input.read)
        return Result::Invalid;
    uint8_t frame[8 + kVoicePrefixBytes];
    if (!input.read(input.user_data, frame, sizeof(frame)))
        return Result::IoError;
    const uint32_t payload = Wxcf::detail::ReadU32LE(frame + 4);
    if (Wxcf::detail::ReadU16LE(frame) != kVoiceChunkBase + entry ||
        Wxcf::VersionMajor(Wxcf::detail::ReadU16LE(frame + 2)) != Wxcf::VersionMajor(kVersion) ||
        payload < kVoicePrefixBytes + 12 || payload > kVoicePrefixBytes + kMaxDocumentBytes)
        return Result::Invalid;
    const uint8_t* prefix = frame + 8;
    if (!ValidVoiceName(reinterpret_cast<const char*>(prefix)) || prefix[25] || prefix[26] ||
        prefix[27])
        return Result::Invalid;
    VoiceMeta meta;
    std::memcpy(meta.name, prefix, sizeof(meta.name));
    meta.tags = prefix[24];
    meta.bytes = payload - kVoicePrefixBytes;
    out = meta;
    return Result::Done;
}

// A private bounded view makes WXV EOF local to the Voice, never the whole
// Bank. Failed reads cannot consume the next chunk. Destination must be
// private until Done.
inline Result ReadVoice(Wxcf::IoContext input, uint8_t entry, Wxv::VoiceFile& out) {
    VoiceMeta meta;
    const auto framed = ReadVoiceMeta(input, entry, meta);
    if (framed != Result::Done)
        return framed;
    struct View {
        Wxcf::IoContext source;
        uint32_t remaining;
        static bool Read(void* ctx, void* dest, size_t bytes) {
            auto& v = *static_cast<View*>(ctx);
            if (bytes > v.remaining || !v.source.read(v.source.user_data, dest, bytes))
                return false;
            v.remaining -= static_cast<uint32_t>(bytes);
            return true;
        }
        static bool Eof(void* ctx) { return static_cast<View*>(ctx)->remaining == 0; }
    } view{input, meta.bytes};
    const auto result = Wxv::Read({&view, View::Read, nullptr, View::Eof}, out);
    if (result != Wxv::Result::Ok)
        return result == Wxv::Result::IoError ? Result::IoError : Result::Invalid;
    if (view.remaining || std::memcmp(out.name, meta.name, sizeof(meta.name)) ||
        out.tags != meta.tags)
        return Result::Invalid;
    return Result::Done;
}
}  // namespace BankFile
}  // namespace WaveX
