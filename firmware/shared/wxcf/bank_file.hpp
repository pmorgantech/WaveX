#pragma once

// Foreground Bank container. Only the index stays resident. Slot documents use
// the existing WXV reader/writer; samples remain path references.
// A caller publishes an index only after IndexDecoder::Advance returns Done.
#include "wxcf/pattern_file.hpp"
#include "wxv/wxv.hpp"
#include <cstring>

namespace WaveX {
namespace BankFile {
using PatternFile::Result;
// 2.0: the stored-format reset (Voice/Preset roadmap Stage 3). Banks written
// before it hold 1.x chunks and 1.x embedded Voices; they are refused, never
// converted, and the user recreates them.
constexpr uint16_t kFileType = 7, kVersion = 0x0200;
constexpr uint16_t kSlots = 128;
constexpr uint32_t kSlotPrefixBytes = 28;
constexpr uint32_t kMaxDocumentBytes = 64 * 1024;
constexpr uint32_t kMaxFileBytes = 4 * 1024 * 1024;
struct Slot {
    char name[24]{};
    uint8_t tags = 0;
    uint32_t offset = 0, bytes = 0;  // Embedded WXV start and exact length.
    bool used() const { return bytes != 0; }
};
struct Index {
    char name[24]{};
    Slot slots[kSlots]{};
};
static_assert(sizeof(Index) < 6 * 1024, "Bank residency is an index, not 128 Voices");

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

// Sequential new-file writer. One whole Voice per Append: caller must
// schedule this foreground work and own its WXV scratch. Never callback-safe.
// Copies of unchanged serialized slots belong to the SD transaction adapter.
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
    Result Append(uint8_t slot, const Wxv::VoiceFile& doc) {
        if (result_ != Result::More)
            return result_;
        if (!started_ || copying_ || slot >= kSlots || seen_[slot] || !ValidVoiceName(doc.name))
            return Fail(Result::Invalid);
        const uint32_t bytes = Wxv::detail::TotalFileSize(doc);
        if (bytes > kMaxDocumentBytes || written_ > kMaxFileBytes - 8 - kSlotPrefixBytes - bytes)
            return Fail(Result::Invalid);
        uint8_t prefix[kSlotPrefixBytes]{};
        std::memcpy(prefix, doc.name, sizeof(doc.name));
        prefix[24] = doc.tags;
        if (writer_.BeginChunk(static_cast<uint16_t>(0x100 + slot),
                               kVersion,
                               kSlotPrefixBytes + bytes) != Wxcf::Result::Ok ||
            writer_.WriteData(prefix, sizeof(prefix)) != Wxcf::Result::Ok ||
            Wxv::Write(io_, doc) != Wxv::Result::Ok)
            return Fail(Result::IoError);
        seen_[slot] = true;
        written_ += 8 + kSlotPrefixBytes + bytes;
        return result_;
    }
    // Copy an already indexed WXV without decoding/re-encoding its extensions.
    // Caller positions a stable read-only source at metadata.offset. Each
    // CopyNext transfers at most 128 bytes; the metadata comes from IndexDecoder.
    Result BeginCopy(uint8_t slot, const Slot& metadata) {
        if (result_ != Result::More)
            return result_;
        if (!started_ || copying_ || slot >= kSlots || seen_[slot] ||
            !ValidVoiceName(metadata.name) || metadata.bytes < 12 ||
            metadata.bytes > kMaxDocumentBytes ||
            written_ > kMaxFileBytes - 8 - kSlotPrefixBytes - metadata.bytes)
            return Fail(Result::Invalid);
        uint8_t prefix[kSlotPrefixBytes]{};
        std::memcpy(prefix, metadata.name, sizeof(metadata.name));
        prefix[24] = metadata.tags;
        if (writer_.BeginChunk(0x100 + slot, kVersion, kSlotPrefixBytes + metadata.bytes) !=
                Wxcf::Result::Ok ||
            writer_.WriteData(prefix, sizeof(prefix)) != Wxcf::Result::Ok)
            return Fail(Result::IoError);
        seen_[slot] = true;
        copying_ = metadata.bytes;
        written_ += 8 + kSlotPrefixBytes + metadata.bytes;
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
            result_ = started_ && !copying_ ? Result::Done : Result::Invalid;
        return result_;
    }

   private:
    Result Fail(Result result) { return result_ = result; }
    Wxcf::IoContext io_;
    Wxcf::Writer writer_;
    bool started_ = false, seen_[kSlots]{};
    uint32_t written_ = 12 + 8 + 24, copying_ = 0;
    Result result_ = Result::More;
};

// Scans framing and names without retaining or decoding every Voice.
// Slot contents are validated by ReadSlot when recalled. This permits a
// bounded index scan regardless of the number of zones in a Voice.
class IndexDecoder {
   public:
    IndexDecoder(Wxcf::IoContext io, Index& index) : reader_(io), out_(index) {
        // Reset in small records; never materialize a full index on the MCU stack.
        std::memset(out_.name, 0, sizeof(out_.name));
        for (auto& slot: out_.slots)
            slot = Slot{};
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
        if (chunk.chunk_id == 1) {
            if (head_ || chunk.payload_len != sizeof(out_.name) ||
                Wxcf::VersionMajor(chunk.chunk_version) != Wxcf::VersionMajor(kVersion))
                return Fail(Result::Invalid);
            if (reader_.ReadPayload(out_.name, sizeof(out_.name)) != Wxcf::Result::Ok)
                return Fail(Result::IoError);
            if (!ValidName(out_.name))
                return Fail(Result::Invalid);
            head_ = true;
        } else if (chunk.chunk_id >= 0x100 && chunk.chunk_id < 0x100 + kSlots) {
            auto& slot = out_.slots[chunk.chunk_id - 0x100];
            if (slot.used() ||
                Wxcf::VersionMajor(chunk.chunk_version) != Wxcf::VersionMajor(kVersion) ||
                chunk.payload_len < kSlotPrefixBytes + 12 ||
                chunk.payload_len > kSlotPrefixBytes + kMaxDocumentBytes)
                return Fail(Result::Invalid);
            uint8_t prefix[kSlotPrefixBytes], header[12];
            if (reader_.ReadPayload(prefix, sizeof(prefix)) != Wxcf::Result::Ok ||
                reader_.ReadPayload(header, sizeof(header)) != Wxcf::Result::Ok)
                return Fail(Result::IoError);
            std::memcpy(slot.name, prefix, sizeof(slot.name));
            slot.tags = prefix[24];
            slot.offset = payload_start + kSlotPrefixBytes;
            slot.bytes = chunk.payload_len - kSlotPrefixBytes;
            const uint32_t length = Wxcf::detail::ReadU32LE(header + 8);
            if (!ValidVoiceName(slot.name) || prefix[25] || prefix[26] || prefix[27] ||
                std::memcmp(header, Wxcf::kMagic, 4) ||
                Wxcf::detail::ReadU16LE(header + 4) != Wxv::kFileType ||
                Wxcf::detail::ReadU16LE(header + 6) < Wxv::kFileVersion ||
                Wxcf::VersionMajor(Wxcf::detail::ReadU16LE(header + 6)) !=
                    Wxcf::VersionMajor(Wxv::kFileVersion) ||
                (length && length != slot.bytes))
                return Fail(Result::Invalid);
            skip_ = slot.bytes - 12;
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

// Caller positions its read-only stream at slot.offset. A private bounded
// view makes WXV EOF local to the slot, never the whole Bank. Failed reads
// cannot consume the next slot. Destination must be private until Done.
inline Result ReadSlot(Wxcf::IoContext input, const Slot& slot, Wxv::VoiceFile& out) {
    if (!slot.used() || slot.bytes > kMaxDocumentBytes || !input.read)
        return Result::Invalid;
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
    } view{input, slot.bytes};
    const auto result = Wxv::Read({&view, View::Read, nullptr, View::Eof}, out);
    if (result != Wxv::Result::Ok)
        return result == Wxv::Result::IoError ? Result::IoError : Result::Invalid;
    if (view.remaining || std::memcmp(out.name, slot.name, sizeof(slot.name)) ||
        out.tags != slot.tags)
        return Result::Invalid;
    return Result::Done;
}
}  // namespace BankFile
}  // namespace WaveX
