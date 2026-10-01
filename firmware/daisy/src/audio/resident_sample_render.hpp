#pragma once
#include "arm_math.h"
#include "spi_protocol/protocol.h"

#include "audio/mu_law.hpp"
#include "audio/sample_gain.hpp"
#include "fade.hpp"
#include "sampler_capture.hpp"
#include <algorithm>
#include <cstring>

namespace WaveX::AudioEngine {
// Foreground-only processor. Caller owns immutable input and private output.
// Position/peak state persists across Pump calls; no callback work or allocation.
class ResidentSampleRender {
   public:
    struct Plan {
        Protocol::SampleMetadata source;
        uint32_t frames = 0, bytes = 0, workspace_bytes = 0;
        uint8_t op = 0;
    };
    static bool ResolvePlan(uint8_t op, Protocol::SampleMetadata metadata, Plan& out) {
        using namespace Protocol;
        if (metadata.bits_per_sample != 16 || (metadata.channels != 1 && metadata.channels != 2) ||
            !metadata.total_frames || !metadata.sample_rate || !IsSampleProcessRender(op) ||
            (op == SAMPLE_PROCESS_FADES && metadata.loop_crossfade_ms))
            return false;
        metadata.Resolve();
        const uint32_t frames =
            IsSampleProcessCapture(op)
                ? SampleCapture::OutputFrames(metadata.total_frames, metadata.sample_rate, op)
                : (op == SAMPLE_PROCESS_TRIM ? metadata.end_frame - metadata.start_frame
                                             : metadata.total_frames);
        const uint64_t bytes = uint64_t(frames) * metadata.channels * sizeof(int16_t);
        if (!frames || bytes > UINT32_MAX)
            return false;
        out = {metadata,
               frames,
               static_cast<uint32_t>(bytes),
               IsSampleProcessCapture(op) ? SampleCapture::kWorkspaceBytes : 0,
               op};
        return true;
    }
    bool Begin(uint8_t op,
               const int16_t* source,
               int16_t* output,
               const Protocol::SampleMetadata& metadata,
               float* workspace = nullptr) {
        Plan plan;
        return ResolvePlan(op, metadata, plan) && Begin(plan, source, output, workspace);
    }
    bool Begin(const Plan& plan,
               const int16_t* source,
               int16_t* output,
               float* workspace = nullptr) {
        using namespace Protocol;
        if (!source || !output || source == output || !plan.frames)
            return false;
        const auto op = plan.op;
        const auto& metadata = plan.source;
        op_ = op;
        if (IsSampleProcessCapture(op))
            return capture_.Begin(source, output, metadata, workspace, op);
        source_ = source;
        output_ = output;
        meta_ = metadata;
        offset_ = op == SAMPLE_PROCESS_TRIM ? meta_.start_frame : 0;
        frames_ = plan.frames;
        if (!frames_)
            return false;
        position_ = 0;
        peak_ = 0;
        shift_ = 0;
        scale_ = 32767;
        phase_ = Phase::Copy;
        fade_ = RegionFade::Prepare(meta_.start_frame,
                                    meta_.end_frame,
                                    uint64_t(meta_.fade_in_ms) * meta_.sample_rate / 1000,
                                    uint64_t(meta_.fade_out_ms) * meta_.sample_rate / 1000);
        if (op == SAMPLE_PROCESS_TRIM) {
            meta_.total_frames = meta_.end_frame = frames_;
            meta_.start_frame = 0;
            meta_.loop_start -= offset_;
            meta_.loop_end -= offset_;
        }
        if (op == SAMPLE_PROCESS_REVERSE) {
            const auto start = meta_.start_frame;
            meta_.start_frame = frames_ - meta_.end_frame;
            meta_.end_frame = frames_ - start;
            const auto loop = meta_.loop_start;
            meta_.loop_start = frames_ - meta_.loop_end;
            meta_.loop_end = frames_ - loop;
            const auto fade_in = meta_.fade_in_ms;
            meta_.fade_in_ms = meta_.fade_out_ms;
            meta_.fade_out_ms = fade_in;
        }
        return true;
    }
    void Pump(uint32_t budget = 256) {
        using namespace Protocol;
        if (IsSampleProcessCapture(op_)) {
            capture_.Pump(budget);
            return;
        }
        if (!Busy() || !budget)
            return;
        const uint32_t n = std::min(std::min<uint32_t>(budget, 256), frames_ - position_);
        const uint32_t channels = meta_.channels;
        auto* out = output_ + position_ * channels;
        if (phase_ == Phase::Copy) {
            if (op_ == SAMPLE_PROCESS_REVERSE) {
                for (uint32_t i = 0; i < n; ++i)
                    for (uint32_t c = 0; c < channels; ++c)
                        out[i * channels + c] =
                            source_[(frames_ - 1 - position_ - i) * channels + c];
            } else
                std::memcpy(out,
                            source_ + (offset_ + position_) * channels,
                            n * channels * sizeof(int16_t));
            if (op_ == SAMPLE_PROCESS_NORMALIZE) {
                q15_t peak;
                arm_absmax_no_idx_q15(out, n * channels, &peak);
                peak_ = std::max(peak_, peak);
            } else if (op_ == SAMPLE_PROCESS_GAIN) {
                arm_scale_q15(out, SampleGainQ13(meta_.gain_db_x10), 2, out, n * channels);
            } else if (op_ == SAMPLE_PROCESS_FADES) {
                for (uint32_t i = 0; i < n; ++i) {
                    const auto weight = static_cast<q15_t>(fade_.Gain(position_ + i) * 32767.f);
                    for (uint32_t c = 0; c < channels; ++c)
                        weights_[i * channels + c] = weight;
                }
                arm_mult_q15(out, weights_, out, n * channels);
            }
        } else {
            if (peak_)
                arm_scale_q15(out, scale_, shift_, out, n * channels);
        }
        position_ += n;
        if (position_ != frames_)
            return;
        if (phase_ == Phase::Copy && (op_ == SAMPLE_PROCESS_NORMALIZE)) {
            if (peak_) {
                while ((uint32_t(peak_) << shift_) < 32767 && shift_ < 15)
                    ++shift_;
                const uint32_t denominator = uint32_t(peak_) << shift_;
                scale_ = static_cast<int16_t>(std::min<uint64_t>(
                    32767, (uint64_t(32767) * 32768 + denominator / 2) / denominator));
            }
            position_ = 0;
            phase_ = Phase::Scale;
        } else {
            if (op_ == SAMPLE_PROCESS_NORMALIZE || op_ == SAMPLE_PROCESS_GAIN)
                meta_.gain_db_x10 = 0;
            if (op_ == SAMPLE_PROCESS_FADES)
                meta_.fade_in_ms = meta_.fade_out_ms = 0;
            phase_ = Phase::Done;
        }
    }
    bool Busy() const {
        return Protocol::IsSampleProcessCapture(op_) ? capture_.Busy() : phase_ != Phase::Done;
    }
    const Protocol::SampleMetadata& Metadata() const {
        return Protocol::IsSampleProcessCapture(op_) ? capture_.Metadata() : meta_;
    }
    uint8_t Progress() const {
        if (Protocol::IsSampleProcessCapture(op_))
            return capture_.Progress();
        return Busy() ? static_cast<uint8_t>(position_ * 90ull / frames_) : 100;
    }

   private:
    SampleCapture capture_;
    enum class Phase { Copy, Scale, Done };
    Phase phase_ = Phase::Done;
    const int16_t* source_ = nullptr;
    int16_t* output_ = nullptr;
    Protocol::SampleMetadata meta_;
    uint32_t offset_ = 0, frames_ = 0, position_ = 0;
    int16_t peak_ = 0, scale_ = 32767;
    int8_t shift_ = 0;
    uint8_t op_ = 0;
    RegionFade fade_;
    q15_t weights_[512]{};
};
}  // namespace WaveX::AudioEngine
