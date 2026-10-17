#pragma once

#include "audio/master_gain.hpp"
#include "audio/rom_waveforms.hpp"
#include "audio/voice_manager.hpp"
#include "bench/raw_dsp_config.hpp"

#if !WAVEX_RAW_DSP_BENCH
#error "The raw workload must never enter a production image"
#endif

namespace WaveX::RawDspBench {

enum class Scenario : uint8_t { A = 1, B, C, D, E };
constexpr uint8_t kNotes[8] = {36, 40, 43, 48, 52, 55, 60, 64};
constexpr uint32_t kSampleRate = 48000;
static_assert(WAVEX_NUM_VOICE_INSTANCES == 8, "This experiment holds exactly eight voices");

// Tables are CPU-only SDRAM, shared and immutable after startup. Use the
// production band-limited ROM sample cycles; no SD, Pool or table scanning.
struct Tables {
    int16_t pcm[2][3][Audio::RomWaveforms::kTableFrames];
    void Init() {
        namespace Rom = Audio::RomWaveforms;
        for (uint8_t wave = 0; wave < 2; ++wave)
            for (uint8_t octave = 0; octave < 3; ++octave) {
                const auto index = Rom::TableIndex(wave ? Rom::Wave::Square : Rom::Wave::Saw,
                                                   static_cast<uint8_t>(octave + 3));
                std::copy_n(Rom::Table(index), Rom::kTableFrames, pcm[wave][octave]);
            }
    }
};

template <uint32_t ControlHz>
class WorkloadAtRate {
    static_assert(ControlHz == 1000 || ControlHz == 750, "Unsupported benchmark control rate");
    static constexpr uint32_t kControlFrames = kSampleRate / ControlHz;

   public:
    // Explicit initialization also covers objects placed in NOLOAD DTCM.
    bool Init(const Tables& tables, Scenario scenario, AudioEngine::FilterTopology topology) {
        using namespace AudioEngine;
        namespace Rom = Audio::RomWaveforms;
        scenario_ = scenario;
        control_remaining_ = retrigger_frames_ = control_ticks_ = retriggers_ = 0;
        frames_ = 0;
        manager_.Init(kSampleRate);
        master_.Init(static_cast<float>(kSampleRate));
        slots_.fill(ModSlot{});
        const bool mod = scenario >= Scenario::C;
        const bool stress = scenario == Scenario::E;
        if (mod) {
            slots_[0] = {SRC_VELOCITY, DEST_GAIN, 4096};
            slots_[1] = {SRC_LFO_VOICE, DEST_PITCH, stress ? int16_t{8192} : int16_t{2048}};
            slots_[2] = {SRC_LFO_VOICE2, DEST_CUTOFF, stress ? int16_t{16384} : int16_t{8192}};
            slots_[3] = {SRC_ENV_FILTER, DEST_CUTOFF, 8192};
            // The production sampler has pitch modulation, no wavetable index
            // destination. Exercise that existing mapping on both cursors.
            slots_[4] = {SRC_ENV_AUX, DEST_OSC1_PITCH, 4096};
        }
        for (uint8_t i = 0; i < 8; ++i) {
            VoiceTriggerParams p;
            p.sample = tables.pcm[0][kNotes[i] / 12 - 3];
            p.sample_frames = Rom::kTableFrames;
            p.sample_rate_hz = Rom::kSampleRateHz;
            p.root_note = Rom::kRootNote;
            p.note = p.key_note = kNotes[i];
            p.track = i;
            p.velocity = static_cast<uint8_t>(96 + i * 4);
            p.loop = p.voice_source = true;
            p.source_level = scenario == Scenario::A ? 1.f : .5f;
            p.gain_mul = .04f;
            p.pan = .15f + static_cast<float>(i) * .1f;
            p.filter_topology = topology;
            p.filter_config = {SvfFilter::Slope::Db24, stress ? .8f : .25f};
            // Even E stays below Nyquist throughout the complete route range:
            // 1200 * 2^(4*(.5 + .25)) < 10 kHz, so no bypass hides filter cost.
            p.filter_cutoff_hz = 1200;
            p.filter_resonance = stress ? .95f : .35f;
            p.attack_s = mod ? .015f : 0.f;
            p.decay_s = .08f;
            p.sustain_level = mod ? .7f : 1.f;
            p.filter_env_attack_s = .03f;
            p.filter_env_decay_s = .12f;
            p.filter_env_sustain_level = .25f;
            p.aux_env_attack_s = .07f;
            p.aux_env_decay_s = .15f;
            p.aux_env_sustain_level = .3f;
            p.lfo[0].rate_hz = (stress ? 17.f : 3.f) + static_cast<float>(i) * .17f;
            p.lfo[1].rate_hz = (stress ? 31.f : 5.f) + static_cast<float>(i) * .23f;
            manager_.Trigger(p);
            VoiceSampleParams second = p;
            second.sample = tables.pcm[1][kNotes[i] / 12 - 3];
            second.pitch_ratio_mul = 1.001f;
            manager_.ConfigureRawDspBench(
                i, scenario == Scenario::A ? nullptr : &second, scenario >= Scenario::D);
        }
        return manager_.ActiveVoiceCount() == 8 && manager_.HeldVoiceCount() == 8;
    }

    void Process(float* left, float* right, size_t frames) {
        size_t offset = 0;
        // Control cadence is audio-clocked, independent of DMA partitioning.
        // Preserve the 250-ms retrigger period when it spans fractional ticks.
        while (offset < frames) {
            if (!control_remaining_) {
                ++control_ticks_;
                if (scenario_ >= Scenario::C) {
                    RAW_DSP_BEGIN(mod_cycles);
                    if (retrigger_frames_ >= kSampleRate / 4) {
                        manager_.RetriggerRawDspEnvelopes();
                        retrigger_frames_ -= kSampleRate / 4;
                        ++retriggers_;
                    }
                    retrigger_frames_ += kControlFrames;
                    const AudioEngine::ModSlotResolver resolver{this, Resolve};
                    manager_.TickModulation(resolver, {}, kControlFrames);
                    RAW_DSP_END(Modulation, mod_cycles);
                }
                control_remaining_ = kControlFrames;
            }
            const size_t count = std::min<size_t>(frames - offset, control_remaining_);
            manager_.Render(left + offset, right + offset, count);
            control_remaining_ -= static_cast<uint32_t>(count);
            offset += count;
        }
        RAW_DSP_BEGIN(output_cycles);
        for (size_t i = 0; i < frames; ++i) {
            const float gain = master_.Next();
            left[i] *= gain;
            right[i] *= gain;
        }
        RAW_DSP_END(Output, output_cycles);
        frames_ += frames;
    }

    const AudioEngine::VoiceManager& Voices() const { return manager_; }
    uint64_t Frames() const { return frames_; }
    uint32_t ControlTicks() const { return control_ticks_; }
    uint32_t EnvelopeRetriggers() const { return retriggers_; }

   private:
    static const AudioEngine::ModSlot* Resolve(const void* ctx, uint8_t) {
        return static_cast<const WorkloadAtRate*>(ctx)->slots_.data();
    }
    AudioEngine::VoiceManager manager_;
    AudioEngine::MasterGain master_;
    std::array<AudioEngine::ModSlot, AudioEngine::kMaxModSlots> slots_;
    Scenario scenario_ = Scenario::A;
    uint32_t control_remaining_ = 0, retrigger_frames_ = 0;
    uint32_t control_ticks_ = 0, retriggers_ = 0;
    uint64_t frames_ = 0;
};
using Workload = WorkloadAtRate<WAVEX_RAW_DSP_CONTROL_HZ>;
}  // namespace WaveX::RawDspBench
