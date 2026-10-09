#pragma once
#include "instrument.hpp"
#include <algorithm>
namespace WaveX::AudioEngine {
// Foreground-owned undo of sound settings. Sample/key maps have their own
// assignment lifecycle: this snapshot holds no PCM pointers or Pool references.
class InstrumentSoundUndo {
   public:
    bool Active() const { return active_; }
    void Apply() { active_ = false; }
    void Capture(const Instrument& ins) {
        if (active_)
            return;
        allocation_ = ins.allocation;
        filter_ = ins.filter;
        std::copy_n(ins.env, 3, env_);
        std::copy_n(ins.lfo, 2, lfo_);
        std::copy_n(ins.mod_slots, kMaxModSlots, slots_);
        gain_ = ins.trim_gain;
        pan_ = ins.trim_pan;
        transpose_ = ins.transpose;
        fine_ = ins.fine_tune;
        const auto& o = ins.osc;
        osc_ = {o.level, o.pan, o.coarse_tune, o.fine_tune, o.keytrack, o.mono, o.playback};
        active_ = true;
    }
    bool Revert(Instrument& ins) {
        if (!active_)
            return false;
        ins.allocation = allocation_;
        ins.filter = filter_;
        std::copy_n(env_, 3, ins.env);
        std::copy_n(lfo_, 2, ins.lfo);
        std::copy_n(slots_, kMaxModSlots, ins.mod_slots);
        ins.trim_gain = gain_;
        ins.trim_pan = pan_;
        ins.transpose = transpose_;
        ins.fine_tune = fine_;
        auto& o = ins.osc;
        o.level = osc_.level;
        o.pan = osc_.pan;
        o.coarse_tune = osc_.coarse;
        o.fine_tune = osc_.fine;
        o.keytrack = osc_.keytrack;
        o.mono = osc_.mono;
        o.playback = osc_.playback;
        active_ = false;
        return true;
    }

   private:
    struct OscSettings {
        float level = 1, pan = .5f;
        int8_t coarse = 0, fine = 0;
        uint8_t keytrack = 1;
        bool mono = false;
        uint8_t playback = 0;
    };
    Allocation::Policy allocation_;
    InstrumentFilter filter_;
    InstrumentEnv env_[3];
    InstrumentLfo lfo_[2];
    ModSlot slots_[kMaxModSlots];
    OscSettings osc_;
    float gain_ = 1, pan_ = .5f;
    int8_t transpose_ = 0, fine_ = 0;
    bool active_ = false;
};
}  // namespace WaveX::AudioEngine
