#pragma once
#include <cstdint>

namespace WaveX::Audio::MirageDoc {
// Selected reference configuration, not a claim about every Mirage OS/program.
constexpr uint32_t ClockHz = 8000000, Slots = 32;
constexpr uint32_t ScanSlots = Slots + 2, ScanUnits = ClockHz / 8;
constexpr uint32_t ScanDivisor = 8 * ScanSlots;
constexpr double ScanHz = double(ClockHz) / ScanDivisor;
constexpr uint32_t FractionBits = 9, FractionOne = 1u << FractionBits;
constexpr uint32_t AccumulatorMask = 0xFFFFFF;

// DOC address math: 24-bit accumulator; size/resolution registers are 3 bits.
// This is the digital addressing primitive, not an emulation of all chip modes.
struct Accumulator {
    uint32_t value = 0;
    void Advance(uint16_t frequency) { value = (value + frequency) & AccumulatorMask; }
    uint32_t Address(uint8_t size, uint8_t resolution) const {
        if (size > 7 || resolution > 7)
            return 0;
        return (value >> (9 + resolution - size)) & ((256u << size) - 1);
    }
};

// WaveX's long-region adapter uses resolution 0, size 0's Q9 step but extends
// the integer address beyond the chip's 256-byte table. Round once on pitch
// updates; saturate the chip's 16-bit frequency word rather than wrapping it.
inline uint16_t FrequencyWord(float frames_per_scan) {
    const float word = frames_per_scan * FractionOne;
    if (!(word > 0))
        return 0;
    if (word >= 65535.f)
        return 65535;
    return static_cast<uint16_t>(word + .5f);
}

// Signed PCM8 amplitude mapped into PCM16: -127..+127 levels, because the
// chip's offset-binary code 0 (-128) is its end marker. WaveX regions have
// explicit ends; that terminator is deliberately not interpreted here.
constexpr int16_t Quantize(int16_t value) {
    const int32_t magnitude = value < 0 ? -int32_t(value) : int32_t(value);
    const int32_t rounded = (magnitude + 128) & ~255;
    constexpr int32_t limit = 32512;
    const int32_t bounded = rounded < limit ? rounded : limit;
    return static_cast<int16_t>(value < 0 ? -bounded : bounded);
}

// Exact rational scan timing: one host frame adds 1,000,000 phase units.
// At 48 kHz: period=1,632,000, step=1,000,000 => 125/204 scans per frame.
// A host rate >= ScanHz guarantees at most one edge per output interval.
struct HoldClock {
    uint32_t phase = UINT32_MAX, period = 48000 * ScanSlots;
    int16_t left = 0, right = 0;
    void Init(uint32_t host_rate) {
        phase = UINT32_MAX;
        period = host_rate * ScanSlots;
        left = right = 0;
    }
    bool First() const { return phase == UINT32_MAX; }
    // Return the fraction of the host interval after a DOC edge, or zero.
    float Step() {
        if (First())
            phase = 0;
        const uint32_t next = phase + ScanUnits;
        if (next < period) {
            phase = next;
            return 0;
        }
        phase = next - period;
        return static_cast<float>(phase) * (1.f / ScanUnits);
    }
};
}  // namespace WaveX::Audio::MirageDoc
