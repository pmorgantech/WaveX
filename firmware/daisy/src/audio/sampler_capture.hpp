#pragma once
#include "arm_math.h"
#include "spi_protocol/protocol.h"

#include "audio/mu_law.hpp"
#include "audio/sampler_capture_recipe.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace WaveX::AudioEngine {
// Foreground band-limited capture conversion. EII scans float output then
// repeats the FIR at a stereo-linked gain. Linear recipes preserve input level.
// Caller lends scratch from the sample arena; no full-size float copy is needed.
class SampleCapture {
   public:
    static constexpr uint32_t kRate = 27700, kTaps = 64, kPhases = 128;
    // kPhases + 1 rows: output instants interpolate between adjacent phases.
    static constexpr uint32_t kWorkspaceFloats = kTaps * (kPhases + 1) + kTaps + 64;
    static constexpr uint32_t kWorkspaceBytes = kWorkspaceFloats * sizeof(float);
    static uint32_t OutputFrames(uint32_t frames,
                                 uint32_t rate,
                                 uint8_t op = Protocol::SAMPLE_PROCESS_EII) {
        const auto recipe = Audio::CaptureRecipe(op);
        if (rate < 8000 || rate > 192000 || !recipe.rate)
            return 0;
        const uint64_t result = (uint64_t(frames) * recipe.rate + rate / 2) / rate;
        return result >= 2 && result <= UINT32_MAX ? static_cast<uint32_t>(result) : 0;
    }
    bool Begin(const int16_t* source,
               int16_t* output,
               const Protocol::SampleMetadata& metadata,
               float* scratch,
               uint8_t op = Protocol::SAMPLE_PROCESS_EII) {
        const auto recipe = Audio::CaptureRecipe(op);
        const auto frames = OutputFrames(metadata.total_frames, metadata.sample_rate, op);
        if (!source || !output || source == output || !scratch || !frames ||
            metadata.bits_per_sample != 16 || (metadata.channels != 1 && metadata.channels != 2))
            return false;
        source_ = source;
        output_ = output;
        work_ = scratch;
        source_frames_ = metadata.total_frames;
        source_rate_ = metadata.sample_rate;
        linear_bits_ = recipe.linear_bits;
        symmetric_ = recipe.symmetric;
        normalize_ = recipe.normalize;
        meta_ = metadata;
        meta_.Resolve();
        const auto map = [&](uint32_t frame) {
            return std::min<uint32_t>(
                frames, (uint64_t(frame) * recipe.rate + source_rate_ / 2) / source_rate_);
        };
        meta_.start_frame = map(meta_.start_frame);
        meta_.end_frame = map(meta_.end_frame);
        meta_.loop_start = map(meta_.loop_start);
        meta_.loop_end = map(meta_.loop_end);
        if (meta_.end_frame <= meta_.start_frame ||
            (meta_.loop_enabled && meta_.loop_end <= meta_.loop_start))
            return false;
        meta_.total_frames = frames;
        meta_.sample_rate = recipe.rate;
        if (normalize_) {
            meta_.gain_db_x10 = 0;
            meta_.flags |= Protocol::SAMPLE_META_EII_PREPARED;
        }
        cutoff_ = .45f * std::min(1.f, float(recipe.rate) / source_rate_);
        position_ = phase_index_ = 0;
        peak_ = 0;
        gain_ = 1;
        phase_ = Phase::Coefficients;
        return true;
    }
    void Pump(uint32_t budget = 32) {
        if (phase_ == Phase::Done || !budget)
            return;
        if (phase_ == Phase::Coefficients) {
            // One phase per foreground yield; trigonometry never enters playback.
            constexpr float pi = 3.14159265358979323846f;
            float* coefficients = work_ + phase_index_ * kTaps;
            float sum = 0;
            for (uint32_t tap = 0; tap < kTaps; ++tap) {
                const float x = float(tap) - 31.f - float(phase_index_) / kPhases;
                const float window =
                    .42f + .5f * std::cos(pi * x / 32.f) + .08f * std::cos(2 * pi * x / 32.f);
                const float sinc =
                    std::fabs(x) < 1e-6f ? 2 * cutoff_ : std::sin(2 * pi * cutoff_ * x) / (pi * x);
                coefficients[tap] = sinc * window;
                sum += coefficients[tap];
            }
            arm_scale_f32(coefficients, 1.f / sum, coefficients, kTaps);
            if (++phase_index_ > kPhases)
                phase_ = normalize_ ? Phase::Scan : Phase::Output;
            return;
        }
        float* window = work_ + kTaps * (kPhases + 1);
        float* block = window + kTaps;
        const auto count =
            std::min<uint32_t>(std::min<uint32_t>(budget, 32), meta_.total_frames - position_);
        for (uint32_t i = 0; i < count; ++i) {
            const uint64_t numerator = uint64_t(position_ + i) * source_rate_;
            const uint32_t frame = numerator / meta_.sample_rate;
            // Nearest-phase selection alone limits SINAD to ~70 dB at 1 kHz and
            // ~50 dB at 10 kHz; blending the two neighbours removes that timing error.
            const uint64_t scaled = (numerator % meta_.sample_rate) * kPhases;
            const uint32_t phase = static_cast<uint32_t>(scaled / meta_.sample_rate);
            const float blend = float(scaled % meta_.sample_rate) / float(meta_.sample_rate);
            for (uint8_t channel = 0; channel < meta_.channels; ++channel) {
                for (uint32_t tap = 0; tap < kTaps; ++tap) {
                    const int64_t at = int64_t(frame) + tap - 31;
                    const auto index =
                        static_cast<uint32_t>(std::clamp<int64_t>(at, 0, source_frames_ - 1));
                    window[tap] = source_[index * meta_.channels + channel] * (1.f / 32768.f);
                }
                float lower, upper;
                arm_dot_prod_f32(window, work_ + phase * kTaps, kTaps, &lower);
                arm_dot_prod_f32(window, work_ + (phase + 1) * kTaps, kTaps, &upper);
                block[i * meta_.channels + channel] = lower + (upper - lower) * blend;
            }
        }
        const uint32_t samples = count * meta_.channels;
        if (phase_ == Phase::Scan) {
            float peak;
            arm_absmax_no_idx_f32(block, samples, &peak);
            peak_ = std::max(peak_, peak);
        } else {
            arm_scale_f32(block, gain_, block, samples);
            auto* output = output_ + position_ * meta_.channels;
            arm_float_to_q15(block, output, samples);
            if (linear_bits_) {
                for (uint32_t i = 0; i < samples; ++i)
                    output[i] = Audio::QuantizeLinear(output[i], linear_bits_, symmetric_);
            } else
                Audio::MuLaw::Prepare(output, samples);
        }
        position_ += count;
        if (position_ == meta_.total_frames) {
            if (phase_ == Phase::Scan) {
                gain_ = peak_ > 0 ? (32767.f / 32768.f) / peak_ : 1.f;
                position_ = 0;
                phase_ = Phase::Output;
            } else
                phase_ = Phase::Done;
        }
    }
    bool Busy() const { return phase_ != Phase::Done; }
    const Protocol::SampleMetadata& Metadata() const { return meta_; }
    uint8_t Progress() const {
        if (phase_ == Phase::Done)
            return 100;
        if (phase_ == Phase::Coefficients)
            return phase_index_ * 10 / kPhases;
        const uint8_t base = phase_ == Phase::Scan || !normalize_ ? 10 : 55;
        const uint8_t span = normalize_ ? 45 : 90;
        return static_cast<uint8_t>(base + position_ * uint64_t(span) / meta_.total_frames);
    }

   private:
    enum class Phase { Coefficients, Scan, Output, Done };
    Phase phase_ = Phase::Done;
    const int16_t* source_ = nullptr;
    int16_t* output_ = nullptr;
    float* work_ = nullptr;
    Protocol::SampleMetadata meta_;
    uint32_t source_frames_ = 0, source_rate_ = 0, position_ = 0, phase_index_ = 0;
    float cutoff_ = 0, peak_ = 0, gain_ = 1;
    uint8_t linear_bits_ = 0;
    bool symmetric_ = false;
    bool normalize_ = true;
};
}  // namespace WaveX::AudioEngine
