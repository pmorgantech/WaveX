#pragma once
#include <cmath>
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

// Band-limited DAC steps. The DOC holds each output level for a whole scan,
// a staircase whose images run far past 24 kHz. Sampling it at 48 kHz, or
// averaging it over each host frame, folds the images above 28 kHz back
// below 20 kHz. Each DAC edge instead adds an integrated Kaiser-windowed sinc
// (beta 6, cutoff 0.46 of the host rate, 16 taps): flat to 15 kHz, -1.8 dB at
// 20 kHz, and at least 65 dB down from 28 kHz. Output lags StepTaps/2 frames.
constexpr uint32_t StepTaps = 16, StepPhases = 64;
constexpr uint32_t StepTableSize = (StepPhases + 1) * StepTaps;
static_assert((StepTaps & (StepTaps - 1)) == 0, "the step ring wraps by mask");

// Row p, tap j holds H(j + p / StepPhases - StepTaps / 2) - 1, where H is the
// unit band-limited step. The trapezoid integration grid is the table grid.
inline void BuildSteps(float* table) {
    constexpr double kPi = 3.14159265358979323846, kCutoff = .46, kBeta = 6;
    constexpr uint32_t points = StepTaps * StepPhases;
    auto bessel = [](double x) {
        double sum = 1, term = 1;
        for (int k = 1; k < 32; ++k) {
            term *= x * x / (4.0 * k * k);
            sum += term;
        }
        return sum;
    };
    auto impulse = [&](uint32_t i) {
        const double t = double(i) / StepPhases - StepTaps / 2.0;
        const double r = t / (StepTaps / 2.0);
        const double window = bessel(kBeta * std::sqrt(std::fmax(0., 1 - r * r))) / bessel(kBeta);
        const double x = 2 * kCutoff * t;
        return (x == 0 ? 1 : std::sin(kPi * x) / (kPi * x)) * window;
    };
    double total = 0;
    for (uint32_t i = 1; i <= points; ++i)
        total += (impulse(i - 1) + impulse(i)) / 2;
    double running = 0;
    for (uint32_t i = 0; i <= points; ++i) {
        if (i)
            running += (impulse(i - 1) + impulse(i)) / 2;
        const float value = static_cast<float>(running / total - 1);
        const uint32_t tap = i / StepPhases, row = i % StepPhases;
        if (tap < StepTaps)
            table[row * StepTaps + tap] = value;
        if (row == 0 && tap > 0)
            table[StepPhases * StepTaps + tap - 1] = value;
    }
}

constexpr uint32_t Gcd(uint32_t a, uint32_t b) {
    while (b) {
        const uint32_t r = a % b;
        a = b;
        b = r;
    }
    return a;
}

// A DAC clock of clock_hz / divisor, timed exactly against the host rate in
// units reduced by their common factor: each host frame adds `increment`, an
// edge falls every `period`. The DOC is a 1 MHz scan unit over 34 slots: at
// 48 kHz, 125/204 scans per frame. Other modes set their own clock and
// divisor; the divisor is clamped to at most two edges per host frame.
struct HoldClock {
    uint32_t phase = UINT32_MAX, period = 204, increment = 125, host_units = 6;
    float scale = 1.f / 125;  // 1 / increment
    int16_t left = 0, right = 0;
    // Pending step corrections for the next StepTaps host frames.
    float ring[2][StepTaps] = {};
    uint32_t tap = 0;
    void Init(uint32_t host_rate, uint32_t clock_hz = ScanUnits, uint32_t divisor = ScanSlots) {
        const uint32_t common = Gcd(clock_hz, host_rate);
        increment = common ? clock_hz / common : 1;
        host_units = common && host_rate ? host_rate / common : 1;
        scale = 1.f / static_cast<float>(increment);
        SetDivisor(divisor);
        phase = UINT32_MAX;
        left = right = 0;
        for (auto& channel: ring)
            for (auto& value: channel)
                value = 0;
        tap = 0;
    }
    void SetDivisor(uint32_t divisor) {
        const uint32_t least = (increment + 2 * host_units - 1) / (2 * host_units);
        period = (divisor > least ? divisor : least) * host_units;
    }
    bool First() const { return phase == UINT32_MAX; }
    // DAC edges in this host frame, earliest first: after[k] is the fraction
    // of the frame that follows edge k (1 = frame start, 0 = frame end).
    uint32_t Steps(float* after) {
        if (First())
            phase = 0;
        uint32_t next = phase + increment, edges = 0;
        while (next >= period && edges < 2) {
            next -= period;
            after[edges++] = static_cast<float>(next) * scale;
        }
        phase = next;
        return edges;
    }
    // Spread a level change across the ring. `after` is Step()'s fraction:
    // 0 places the edge at the end of this host frame, 1 at its start.
    void Edge(const float* table, float after, float left_step, float right_step, bool stereo) {
        const float position = after * StepPhases;
        uint32_t row = static_cast<uint32_t>(position);
        if (row >= StepPhases)
            row = StepPhases - 1;
        const float blend = position - static_cast<float>(row);
        const float* a = table + row * StepTaps;
        const float* b = a + StepTaps;
        if (!stereo) {
            for (uint32_t j = 0; j < StepTaps; ++j)
                ring[0][(tap + j) & (StepTaps - 1)] += left_step * (a[j] + (b[j] - a[j]) * blend);
            return;
        }
        for (uint32_t j = 0; j < StepTaps; ++j) {
            const float shape = a[j] + (b[j] - a[j]) * blend;
            const uint32_t at = (tap + j) & (StepTaps - 1);
            ring[0][at] += left_step * shape;
            ring[1][at] += right_step * shape;
        }
    }
    // This host frame's output: the held level plus its pending correction.
    void Take(float& out_left, float& out_right, bool stereo) {
        out_left = left * (1.f / 32768.f) + ring[0][tap];
        ring[0][tap] = 0;
        out_right = out_left;
        if (stereo) {
            out_right = right * (1.f / 32768.f) + ring[1][tap];
            ring[1][tap] = 0;
        }
        tap = (tap + 1) & (StepTaps - 1);
    }
};
}  // namespace WaveX::Audio::MirageDoc
