#pragma once

// Fixed-size Preset record shared by the Project file (Preset Pool chunks) and
// the Bank file (Preset chunks). Explicit little-endian layout; the codecs own
// what the Voice references inside it mean (Voice Pool slots in a Project,
// Voice-table indices in a Bank).
#include "audio/preset.hpp"
#include "wxcf/wxcf.hpp"
#include <cstring>

namespace WaveX {
namespace PresetCodec {
constexpr uint32_t kRefBytes = 16;
constexpr uint32_t kHeadBytes = 40;
constexpr uint32_t kBytes = kHeadBytes + kMaxPresetRefs * kRefBytes;

inline void Float(uint8_t* b, float v) {
    uint32_t bits;
    static_assert(sizeof(bits) == sizeof(v), "32-bit file floats");
    std::memcpy(&bits, &v, sizeof(bits));
    Wxcf::detail::WriteU32LE(b, bits);
}
inline float Float(const uint8_t* b) {
    const uint32_t bits = Wxcf::detail::ReadU32LE(b);
    float v;
    std::memcpy(&v, &bits, sizeof(v));
    return v;
}
// A Preset's name is a label: non-empty, terminated, no control characters.
inline bool Name(const char (&name)[kPresetNameBytes]) {
    if (!name[0])
        return false;
    for (const char c: name) {
        if (!c)
            return true;
        if (static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) == 127)
            return false;
    }
    return false;
}
inline void Encode(uint8_t* b, const Preset& p) {
    std::memset(b, 0, kBytes);
    std::memcpy(b, p.name, kPresetNameBytes);
    b[24] = p.tags;
    b[25] = static_cast<uint8_t>(p.type);
    b[26] = static_cast<uint8_t>(p.transpose);
    b[27] = p.count;
    Float(b + 28, p.master_volume);
    Float(b + 32, p.effect_send);
    b[36] = p.flags;
    for (uint8_t i = 0; i < p.count; ++i) {
        const auto& r = p.refs[i];
        uint8_t* o = b + kHeadBytes + i * kRefBytes;
        o[0] = r.voice;
        o[1] = r.key_lo;
        o[2] = r.key_hi;
        o[3] = r.vel_lo;
        o[4] = r.vel_hi;
        o[5] = static_cast<uint8_t>(r.coarse_tune);
        o[6] = static_cast<uint8_t>(r.fine_tune);
        Float(o + 8, r.volume);
        Float(o + 12, r.pan);
    }
}
// False for any record the encoder could not have written, including unused
// ref rows that are not all zero.
inline bool Decode(const uint8_t* b, Preset& p) {
    p = Preset{};
    std::memcpy(p.name, b, kPresetNameBytes);
    p.tags = b[24];
    p.type = static_cast<PresetType>(b[25]);
    p.transpose = static_cast<int8_t>(b[26]);
    p.count = b[27];
    p.master_volume = Float(b + 28);
    p.effect_send = Float(b + 32);
    p.flags = b[36];
    if (b[25] > 1 || p.count > kMaxPresetRefs || b[37] || b[38] || b[39])
        return false;
    for (uint8_t i = 0; i < kMaxPresetRefs; ++i) {
        const uint8_t* o = b + kHeadBytes + i * kRefBytes;
        if (i >= p.count) {
            for (uint8_t k = 0; k < kRefBytes; ++k)
                if (o[k])
                    return false;
            continue;
        }
        auto& r = p.refs[i];
        r.voice = o[0];
        r.key_lo = o[1];
        r.key_hi = o[2];
        r.vel_lo = o[3];
        r.vel_hi = o[4];
        r.coarse_tune = static_cast<int8_t>(o[5]);
        r.fine_tune = static_cast<int8_t>(o[6]);
        if (o[7])
            return false;
        r.volume = Float(o + 8);
        r.pan = Float(o + 12);
    }
    return Name(p.name) && PresetCheck::Valid(p);
}
}  // namespace PresetCodec
}  // namespace WaveX
