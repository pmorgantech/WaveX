#pragma once
#include "arm_math.h"
#include "spi_protocol/protocol.h"

#include "audio/mu_law.hpp"
#include "audio/sampler_capture_recipe.hpp"
#include "audio/sampler_input_filter.hpp"
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>

namespace WaveX::AudioEngine {
// Foreground band-limited capture conversion. DPCM recipes (EII, Emax) scan
// float output, then repeat the FIR at a stereo-linked gain. Linear recipes
// preserve input level.
// Caller lends scratch from the sample arena; no full-size float copy is needed.
//
// Each output sample is the source's band-limited reconstruction, passed
// through the recipe's input filter and sampled at the output instant. Ideal
// recipes use a windowed sinc at the output Nyquist. Modelled analog filters
// use the sinc at the source band convolved with the filter's impulse
// response, obtained by sampling its continuous-time frequency response; for
// a band-limited source that equals running the analog filter with unlimited
// oversampling, so no intermediate rate is needed.
class SampleCapture {
   public:
    static constexpr uint32_t kRate = 27778, kTaps = 64, kPhases = 128;
    static constexpr uint32_t kMaxResponse = 256, kMaxTaps = kTaps + kMaxResponse - 1;
    static constexpr uint32_t kPreroll = 16;        // response taps kept before t = 0
    static constexpr uint32_t kSpectrumBins = 512;  // half of a 1024-point inverse DFT
    // kPhases + 1 rows: output instants interpolate between adjacent phases.
    static constexpr uint32_t kTableFloats = kMaxTaps * (kPhases + 1);
    static constexpr uint32_t kWorkspaceFloats =
        kTableFloats + kMaxTaps + 64 + kMaxResponse + kMaxTaps + kMaxResponse;
    static_assert(kTableFloats >= 2 * kSpectrumBins, "spectrum borrows the table");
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
        coding_ = recipe.coding;
        linear_bits_ = recipe.linear_bits;
        symmetric_ = recipe.symmetric;
        dac_bits_ = recipe.dac_bits;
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
        if (normalize_)
            meta_.gain_db_x10 = 0;
        filter_ = recipe.filter;
        filter_hz_ = recipe.filter_hz;
        response_len_ = 1;
        preroll_ = 0;
        if (filter_ != Audio::CaptureFilter::Ideal && filter_hz_) {
            const double span = Audio::InputFilter::ResponseSeconds(filter_, filter_hz_);
            preroll_ = kPreroll;
            response_len_ = std::clamp<uint32_t>(
                static_cast<uint32_t>(std::ceil(span * source_rate_)) + kPreroll,
                kPreroll + 1,
                kMaxResponse);
            cutoff_ = .45f;  // the modelled filter, not a brick wall, sets aliasing
        } else {
            filter_ = Audio::CaptureFilter::Ideal;
            cutoff_ = .45f * std::min(1.f, float(recipe.rate) / source_rate_);
        }
        taps_ = kTaps + response_len_ - 1;
        // The window starts preroll_ frames later than the response's index 0
        // reaches back; the row (sinc) keeps the unshifted alignment, so the
        // output timing, including the filter's group delay, is unchanged.
        offset_ = 31 + response_len_ - 1 - preroll_;
        position_ = phase_index_ = 0;
        peak_ = step_ = 0;
        gain_ = 1;
        dpcm_gain_ = 1;
        previous_[0] = previous_[1] = integrator_[0] = integrator_[1] = 0;
        Response()[0] = 1.f;
        phase_ = filter_ == Audio::CaptureFilter::Ideal ? Phase::Coefficients : Phase::Spectrum;
        return true;
    }
    void Pump(uint32_t budget = 32) {
        if (phase_ == Phase::Done || !budget)
            return;
        if (phase_ == Phase::Spectrum) {
            // Analog response at the bins of a 1024-point inverse DFT, faded
            // to zero between 0.45 and 0.5 of the source rate so the sampled
            // impulse response stays compact. Borrows the coefficient table.
            constexpr double pi = 3.14159265358979323846;
            float* spectrum = work_;
            for (uint32_t k = 0; k < kSpectrumBins; ++k) {
                const double fraction = double(k) / (2 * kSpectrumBins);
                double taper = 1;
                if (fraction > .45)
                    taper = .5 + .5 * std::cos(pi * (fraction - .45) / .05);
                const auto h =
                    Audio::InputFilter::Response(filter_, fraction * source_rate_, filter_hz_) *
                    taper;
                spectrum[2 * k] = float(h.real());
                spectrum[2 * k + 1] = float(h.imag());
            }
            phase_index_ = 0;
            phase_ = Phase::Response;
            return;
        }
        if (phase_ == Phase::Response) {
            // Real inverse DFT of the conjugate-symmetric spectrum, 16 taps a
            // yield. Band-limiting the analog response to the source band gives
            // it pre-ringing before t = 0, strongest where the filter is still
            // open at the source's Nyquist; index i holds t = i - preroll_.
            constexpr double pi = 3.14159265358979323846;
            const float* spectrum = work_;
            float* response = Response();
            const uint32_t end = std::min(response_len_, phase_index_ + 16);
            for (; phase_index_ < end; ++phase_index_) {
                const double angle =
                    2 * pi * (double(phase_index_) - preroll_) / (2 * kSpectrumBins);
                const std::complex<double> step{std::cos(angle), std::sin(angle)};
                std::complex<double> rotation = step;
                double sum = spectrum[0];
                for (uint32_t k = 1; k < kSpectrumBins; ++k, rotation *= step)
                    sum += 2 * (spectrum[2 * k] * rotation.real() -
                                spectrum[2 * k + 1] * rotation.imag());
                double value = sum / (2 * kSpectrumBins);
                // Fade the final quarter of the causal part so truncation adds
                // no ripple.
                const uint32_t causal = response_len_ - preroll_;
                const uint32_t fade = response_len_ - causal / 4;
                if (phase_index_ >= fade && causal >= 8)
                    value *= .5 + .5 * std::cos(pi * (phase_index_ - fade + 1) /
                                                (response_len_ - fade + 1));
                if (phase_index_ < preroll_)  // fade the pre-ringing in
                    value *= .5 - .5 * std::cos(pi * (phase_index_ + 1) / (preroll_ + 1));
                response[phase_index_] = float(value);
            }
            if (phase_index_ == response_len_) {
                phase_index_ = 0;
                phase_ = Phase::Coefficients;
            }
            return;
        }
        if (phase_ == Phase::Coefficients) {
            // One phase per foreground yield; trigonometry never enters playback.
            // Row: the windowed sinc at this fractional phase over every source
            // offset the filtered kernel can reach; then correlate with the
            // input filter's response (a single unit tap for ideal recipes).
            constexpr float pi = 3.14159265358979323846f;
            float* row = Row();
            const uint32_t row_len = taps_ + response_len_ - 1;
            for (uint32_t j = 0; j < row_len; ++j) {
                const float x =
                    float(j) - float(offset_ + preroll_) - float(phase_index_) / kPhases;
                if (!(std::fabs(x) < 32.f)) {
                    row[j] = 0;
                    continue;
                }
                const float window =
                    .42f + .5f * std::cos(pi * x / 32.f) + .08f * std::cos(2 * pi * x / 32.f);
                const float sinc =
                    std::fabs(x) < 1e-6f ? 2 * cutoff_ : std::sin(2 * pi * cutoff_ * x) / (pi * x);
                row[j] = sinc * window;
            }
            float* coefficients = work_ + phase_index_ * taps_;
            float sum = 0;
            for (uint32_t tap = 0; tap < taps_; ++tap) {
                arm_dot_prod_f32(Response(), row + tap, response_len_, &coefficients[tap]);
                sum += coefficients[tap];
            }
            arm_scale_f32(coefficients, 1.f / sum, coefficients, taps_);
            if (++phase_index_ > kPhases)
                phase_ = normalize_ ? Phase::Scan : Phase::Output;
            return;
        }
        float* window = work_ + kTableFloats;
        float* block = window + kMaxTaps;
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
                for (uint32_t tap = 0; tap < taps_; ++tap) {
                    const int64_t at = int64_t(frame) + tap - offset_;
                    const auto index =
                        static_cast<uint32_t>(std::clamp<int64_t>(at, 0, source_frames_ - 1));
                    window[tap] = source_[index * meta_.channels + channel] * (1.f / 32768.f);
                }
                float lower, upper;
                arm_dot_prod_f32(window, work_ + phase * taps_, taps_, &lower);
                arm_dot_prod_f32(window, work_ + (phase + 1) * taps_, taps_, &upper);
                block[i * meta_.channels + channel] = lower + (upper - lower) * blend;
            }
        }
        const uint32_t samples = count * meta_.channels;
        if (phase_ == Phase::Scan) {
            float peak;
            arm_absmax_no_idx_f32(block, samples, &peak);
            peak_ = std::max(peak_, peak);
            if (coding_ != Audio::CaptureCoding::Linear) {
                // The integrator limits slope, not level: find the largest
                // per-sample code the coder must send, stereo-linked.
                for (uint32_t i = 0; i < samples; ++i) {
                    const uint32_t c = i % meta_.channels;
                    const float x = block[i];
                    const float code =
                        coding_ == Audio::CaptureCoding::EiiDpcm
                            ? x / Audio::kEiiIntegrator - previous_[c]
                            : (x - Audio::kEmaxLeak * previous_[c]) / Audio::kEmaxCodeGain;
                    step_ = std::max(step_, std::fabs(code));
                    previous_[c] = x;
                }
            }
        } else {
            if (coding_ == Audio::CaptureCoding::EiiDpcm)
                CodeEii(block, samples);
            else if (coding_ == Audio::CaptureCoding::EmaxDpcm)
                CodeEmax(block, samples);
            arm_scale_f32(block, gain_, block, samples);
            auto* output = output_ + position_ * meta_.channels;
            arm_float_to_q15(block, output, samples);
            if (coding_ == Audio::CaptureCoding::Linear || dac_bits_) {
                for (uint32_t i = 0; i < samples; ++i) {
                    if (coding_ == Audio::CaptureCoding::Linear)
                        output[i] = Audio::QuantizeLinear(output[i], linear_bits_, symmetric_);
                    if (dac_bits_)
                        output[i] = Audio::TruncateLinear(output[i], dac_bits_);
                }
            }
        }
        position_ += count;
        if (position_ == meta_.total_frames) {
            if (phase_ == Phase::Scan) {
                gain_ = peak_ > 0 ? (32767.f / 32768.f) / peak_ : 1.f;
                // Like the hardware's input gain set just below slope overload.
                dpcm_gain_ = step_ > 0 ? Audio::kEiiDacFullScale / step_ : 1.f;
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
        if (phase_ == Phase::Spectrum || phase_ == Phase::Response)
            return 0;
        if (phase_ == Phase::Coefficients)
            return phase_index_ * 10 / kPhases;
        const uint8_t base = phase_ == Phase::Scan || !normalize_ ? 10 : 55;
        const uint8_t span = normalize_ ? 45 : 90;
        return static_cast<uint8_t>(base + position_ * uint64_t(span) / meta_.total_frames);
    }

   private:
    // Closed-loop EII coding of one block in place: each sample's prediction
    // error is companded to a DAC level and integrated; the integrator is the
    // decoded sound. Quiet passages keep fine levels, bright loud ones overload.
    void CodeEii(float* block, uint32_t samples) {
        for (uint32_t i = 0; i < samples; ++i) {
            const uint32_t c = i % meta_.channels;
            const float error = block[i] * dpcm_gain_ / Audio::kEiiIntegrator - integrator_[c];
            const float bounded = std::clamp(error, -32768.f, 32767.f);
            const auto code = Audio::MuLaw::Encode(static_cast<int16_t>(std::lround(bounded)));
            integrator_[c] = Audio::kEiiIntegrator * (integrator_[c] + Audio::MuLaw::Decode(code));
            block[i] = integrator_[c] / dpcm_gain_;
        }
    }
    // Closed-loop Emax coding: the byte sent is the AM6072-law level nearest
    // the difference the leaky accumulator still needs; the accumulator is
    // the decoded sound, as ConvertWithMoss's decoder reconstructs it.
    void CodeEmax(float* block, uint32_t samples) {
        for (uint32_t i = 0; i < samples; ++i) {
            const uint32_t c = i % meta_.channels;
            const float predicted = Audio::kEmaxLeak * integrator_[c];
            const float error = (block[i] * dpcm_gain_ - predicted) / Audio::kEmaxCodeGain;
            const float bounded = std::clamp(error, -32768.f, 32767.f);
            const auto code = Audio::MuLaw::Encode(static_cast<int16_t>(std::lround(bounded)));
            integrator_[c] = predicted + Audio::kEmaxCodeGain * Audio::MuLaw::Decode(code);
            block[i] = integrator_[c] / dpcm_gain_;
        }
    }
    enum class Phase { Spectrum, Response, Coefficients, Scan, Output, Done };
    float* Response() { return work_ + kTableFloats + kMaxTaps + 64; }
    float* Row() { return Response() + kMaxResponse; }
    Phase phase_ = Phase::Done;
    const int16_t* source_ = nullptr;
    int16_t* output_ = nullptr;
    float* work_ = nullptr;
    Protocol::SampleMetadata meta_;
    uint32_t source_frames_ = 0, source_rate_ = 0, position_ = 0, phase_index_ = 0;
    float cutoff_ = 0, peak_ = 0, gain_ = 1, step_ = 0, dpcm_gain_ = 1;
    float previous_[2] = {}, integrator_[2] = {};
    uint32_t taps_ = kTaps, offset_ = 31, response_len_ = 1, preroll_ = 0;
    Audio::CaptureFilter filter_ = Audio::CaptureFilter::Ideal;
    uint16_t filter_hz_ = 0;
    Audio::CaptureCoding coding_ = Audio::CaptureCoding::Linear;
    uint8_t linear_bits_ = 0, dac_bits_ = 0;
    bool symmetric_ = false;
    bool normalize_ = true;
};
}  // namespace WaveX::AudioEngine
