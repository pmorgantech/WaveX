#pragma once

// Simple linear ADSR envelope generator (roadmap Phase 1 item 4, "ADSR per
// voice"). Deliberately not DaisySP's daisysp::Adsr - that class isn't
// portable to host tests (it isn't linked into the host test libraries),
// and a linear envelope is adequate for Phase 1; an exponential/curved
// shape is future polish, not a functional requirement here.
//
// HAL-free: plain arithmetic (the level is double; see RatePerSample),
// host-testable.

#include <cstdint>

namespace WaveX {
namespace AudioEngine {

class Envelope {
   public:
    void Init(uint32_t sample_rate) {
        sample_rate_ = sample_rate > 0 ? sample_rate : 48000;
        rate_scale_ = 48000.0 / sample_rate_;
        params_valid_ = false;
    }

    // Attack/decay/release are in seconds; sustain_level is 0..1. Times
    // <= 0 are treated as instantaneous (one-sample) transitions.
    void SetParams(float attack_s, float decay_s, float sustain_level, float release_s) {
        sustain_level = sustain_level < 0.0f ? 0.0f : (sustain_level > 1.0f ? 1.0f : sustain_level);
        // Live edits publish the complete voice settings, including unchanged
        // ADSR times. Reuse rates only for identical effective settings.
        if (params_valid_ && attack_s == attack_s_ && decay_s == decay_s_ &&
            sustain_level == static_cast<float>(sustain_level_) && release_s == release_s_)
            return;
        sustain_level_ = sustain_level;
        attack_rate_ = RatePerSample(attack_s, 1.0);
        decay_rate_ = RatePerSample(decay_s, 1.0 - sustain_level_);
        release_rate_ = RatePerSample(release_s, 1.0);
        attack_s_ = attack_s;
        decay_s_ = decay_s;
        release_s_ = release_s;
        params_valid_ = true;
    }

    // Starts (or restarts) the attack phase. Deliberately does not reset
    // `level_` to 0 - retriggering a voice that's mid-release (stolen and
    // reused) ramps up from wherever the envelope currently is, instead of
    // discontinuously jumping to 0 first.
    void Retrigger() { stage_ = Stage::Attack; }

    // Silences the envelope outright. For a voice that was hard-stopped:
    // its next note is a fresh attack from 0, not a fade-in from whatever
    // level the cut-off note had reached (an instant full-level click).
    void Reset() {
        stage_ = Stage::Idle;
        level_ = 0.0;
    }

    // Starts the release phase. No-op if already idle.
    void Release() {
        if (stage_ != Stage::Idle)
            stage_ = Stage::Release;
    }

    // Reconfigures just the release time (seconds), leaving A/D/S untouched.
    // Used for choke groups (voice-model.md §3): a choked voice gets a
    // very short release forced onto it before Release(), so open/closed-hat
    // cutoffs are near-instant but still click-free.
    void SetReleaseTime(float release_s) {
        release_rate_ = RatePerSample(release_s, 1.0);
        // A reused choked voice must restore its original release even when
        // its next SetParams receives the same settings as the previous note.
        params_valid_ = false;
    }

    // Advances one sample, returns the new envelope level (0..1).
    float Process() {
        switch (stage_) {
            case Stage::Idle:
                return 0.0f;
            case Stage::Attack:
                level_ += attack_rate_;
                if (level_ >= 1.0) {
                    level_ = 1.0;
                    stage_ = Stage::Decay;
                }
                break;
            case Stage::Decay: {
                const double before = level_;
                level_ -= decay_rate_;
                if (level_ <= sustain_level_) {
                    // A sustain raised above the falling level is reached
                    // by the sustain slew, not by snapping up to it.
                    if (before >= sustain_level_)
                        level_ = sustain_level_;
                    stage_ = Stage::Sustain;
                }
                break;
            }
            case Stage::Sustain:
                if (level_ != sustain_level_)
                    level_ = Toward(level_, sustain_level_, kSustainSlewPerSample * rate_scale_);
                break;
            case Stage::Release:
                level_ -= release_rate_;
                if (level_ <= 0.0) {
                    level_ = 0.0;
                    stage_ = Stage::Idle;
                }
                break;
        }
        return static_cast<float>(level_);
    }

    // Advances by `n` samples at once and returns the resulting level - the
    // same result Process() called n times in a row would give, but in a
    // handful of stage-transition steps rather than a per-sample loop.
    //
    // For a MODULATION SOURCE (a second envelope feeding a control-rate
    // destination, param-locks-and-modulation.md §4/§3) that only needs to
    // change once per block: nothing reads its value between samples, so a
    // per-sample loop would cost exactly as much as the audio-rate amp
    // envelope for no observable benefit. Process() itself is unchanged and
    // still the right choice for anything that's actually heard.
    float AdvanceBlock(uint32_t n) {
        double remaining = static_cast<double>(n);
        while (remaining > 0.0) {
            switch (stage_) {
                case Stage::Idle:
                    return 0.0f;
                case Stage::Sustain:
                    level_ = Toward(
                        level_, sustain_level_, kSustainSlewPerSample * rate_scale_ * remaining);
                    return static_cast<float>(level_);
                case Stage::Attack: {
                    const double rate = attack_rate_ > 0.0 ? attack_rate_ : 1.0;
                    const double to_go = (1.0 - level_) / rate;
                    if (remaining < to_go) {
                        level_ += rate * remaining;
                        return static_cast<float>(level_);
                    }
                    level_ = 1.0;
                    stage_ = Stage::Decay;
                    remaining -= to_go;
                    break;
                }
                case Stage::Decay: {
                    if (decay_rate_ <= 0.0 || level_ <= sustain_level_) {
                        // Zero span (sustain 1.0), or a sustain raised above
                        // the level: the sustain stage takes over at once.
                        stage_ = Stage::Sustain;
                        break;
                    }
                    const double to_go = (level_ - sustain_level_) / decay_rate_;
                    if (remaining < to_go) {
                        level_ -= decay_rate_ * remaining;
                        return static_cast<float>(level_);
                    }
                    level_ = sustain_level_;
                    stage_ = Stage::Sustain;
                    remaining -= to_go;
                    break;
                }
                case Stage::Release: {
                    const double rate = release_rate_ > 0.0 ? release_rate_ : 1.0;
                    const double to_go = level_ / rate;
                    if (remaining < to_go) {
                        level_ -= rate * remaining;
                        return static_cast<float>(level_);
                    }
                    level_ = 0.0;
                    stage_ = Stage::Idle;
                    return 0.0f;
                }
            }
        }
        return static_cast<float>(level_);
    }

    bool IsIdle() const { return stage_ == Stage::Idle; }
    bool IsReleasing() const { return stage_ == Stage::Release; }
    float Level() const { return static_cast<float>(level_); }

   private:
    enum class Stage : uint8_t { Idle, Attack, Decay, Sustain, Release };

    // Double precision: a float level cannot take a step below half an ulp
    // (~3e-8 near 1.0), so a long decay or attack (minutes, which the wire
    // allows) stalled - a 600 s decay to any sustain above 0.14 never left
    // 1.0. The H750 FPU does double adds in hardware.
    double RatePerSample(float time_s, double span) const {
        if (time_s <= 0.0f)
            return span;  // instantaneous: reach the target in one Process() call
        return span / (static_cast<double>(time_s) * sample_rate_);
    }

    static double Toward(double level, double target, double step) {
        if (level < target)
            return level + step < target ? level + step : target;
        return level - step > target ? level - step : target;
    }

    // A live sustain edit on a held note glides over 5 ms of full scale
    // instead of stepping the level (zipper noise on a sustain sweep).
    static constexpr double kSustainSlewPerSample = 1.0 / (0.005 * 48000.0);

    Stage stage_ = Stage::Idle;
    double level_ = 0.0;
    uint32_t sample_rate_ = 48000;
    double rate_scale_ = 1.0;  // 48 kHz / sample_rate_, for the sustain slew
    double attack_rate_ = 1.0;
    double decay_rate_ = 1.0;
    double sustain_level_ = 1.0;
    double release_rate_ = 1.0;
    float attack_s_ = 0.0f, decay_s_ = 0.0f, release_s_ = 0.0f;
    bool params_valid_ = false;
};

}  // namespace AudioEngine
}  // namespace WaveX
