#pragma once

#include "audio/live_note_queue.hpp"
#include "audio/mono_held_keys.hpp"
#include "audio/sequencer_voice_map.hpp"
#include <atomic>

namespace WaveX::AudioEngine {
// One foreground publisher and one callback consumer. Payload lives in SDRAM.
// Foreground may write it only after Detach() has been acknowledged; PCM leases
// have exactly that same lifetime. Candidate changes hard-stop only owner 16.
class VoicePreview {
   public:
    static constexpr uint8_t kOwner = Allocation::kAuditionOwner;
    struct Payload {
        SequencerVoiceMap::PreparedOscillator keys;
        ModSlot mods[kMaxModSlots]{};
        Allocation::Policy policy;
        uint8_t audition_note = 60, audition_velocity = 100, input_track = 0;
        uint32_t audition_base = 0;
    };
    void Init(Payload* payload) {
        payload_ = payload;
        held_.Init();
    }
    bool Detached() const {
        const auto command = published_.load(std::memory_order_acquire);
        return !(command & 1u) && acknowledged_.load(std::memory_order_acquire) == command;
    }
    bool Publish(uint32_t token) {
        if (!payload_ || !token || !Detached())
            return false;
        Renew();
        payload_->audition_base = audition_.load(std::memory_order_relaxed);
        published_.store((token << 1) | 1u, std::memory_order_release);
        return true;
    }
    void Detach() {
        const auto command = published_.load(std::memory_order_relaxed);
        if (command & 1u)
            published_.store(command + 1u, std::memory_order_release);
    }
    uint32_t Token() const {
        const auto command = published_.load(std::memory_order_acquire);
        return command & 1u ? command : 0;
    }
    void Renew() { lease_.fetch_add(1, std::memory_order_release); }
    void Audition() { audition_.fetch_add(1, std::memory_order_release); }
    // Callback only. The lease also expires if the foreground is stalled.
    // Nothing published and nothing active is the usual case: test it inline
    // so the callback does not call into the QSPI-resident body every block.
    [[gnu::always_inline]] void BeginBlock(VoiceManager& voices, uint32_t frames) {
        if (published_.load(std::memory_order_acquire) == observed_ && !active_)
            return;
        BeginBlockSlow(voices, frames);
    }

   private:
    [[gnu::noinline]] void BeginBlockSlow(VoiceManager& voices, uint32_t frames) {
        const auto token = published_.load(std::memory_order_acquire);
        if (token != observed_) {
            voices.StopTrack(kOwner);
            held_.Clear(1);
            observed_ = token;
            active_ = token & 1u ? token : 0;
            gate_ = 0;
            group_ = 0;
            audition_seen_ =
                active_ ? payload_->audition_base : audition_.load(std::memory_order_acquire);
            lease_seen_ = lease_.load(std::memory_order_acquire);
            remaining_ = 72000;  // 1500 ms at the engine's 48 kHz
            acknowledged_.store(token, std::memory_order_release);
        }
        if (!active_)
            return;
        const auto lease = lease_.load(std::memory_order_acquire);
        if (lease != lease_seen_) {
            lease_seen_ = lease;
            remaining_ = 72000;
        }
        if (frames >= remaining_) {
            voices.StopTrack(kOwner);
            active_ = 0;
            return;  // retain acknowledgement until foreground detaches the payload
        }
        remaining_ -= frames;
        if (gate_) {
            if (frames >= gate_) {
                voices.ReleaseGroup(group_);
                gate_ = 0;
            } else {
                gate_ -= frames;
            }
        }
        const auto audition = audition_.load(std::memory_order_acquire);
        if (audition != audition_seen_) {
            audition_seen_ = audition;
            voices.StopGroup(group_);
            group_ = Trigger(voices, payload_->audition_note, payload_->audition_velocity, {});
            gate_ = group_ ? 14400 : 0;  // bounded 300 ms gate, independent of physical presses
        }
    }

   public:
    bool Note(const LiveNoteEvent& event, VoiceManager& voices) {
        if (!active_)
            return false;
        if (!event.velocity) {
            held_.Remove([&](LiveNoteId id) { return id.Matches(event.id); });
            return false;
        }
        return event.preview && event.preview == active_ &&
               Trigger(voices, event.id.note, event.velocity, event.id, true) != 0;
    }
    template <class Released>
    bool FinishBlock(VoiceManager& voices, Released released) {
        if (!active_ || payload_->policy.mode != Allocation::PlayMode::Mono)
            return false;
        held_.Remove(released);
        bool triggered = false;
        if (const auto* key = held_.Fallback(0))
            triggered = Trigger(voices, key->id.note, key->velocity, key->id) != 0;
        held_.FinishFallbacks();
        return triggered;
    }
    uint8_t InputTrack() const { return active_ ? payload_->input_track : 0xff; }
    const ModSlot* Mods() const { return active_ ? payload_->mods : nullptr; }

   private:
    uint64_t Trigger(VoiceManager& voices,
                     uint8_t note,
                     uint8_t velocity,
                     LiveNoteId id,
                     bool remember = false) {
        const bool mono = payload_->policy.mode == Allocation::PlayMode::Mono;
        if (remember && mono && !held_.Available())
            return 0;
        const auto selected = SequencerVoiceMap::SelectFrom(payload_->keys, kOwner, note, velocity);
        VoiceTriggerParams layers[kMaxLayerTriggers];
        bool gated = false;
        for (uint8_t i = 0; i < selected.count; ++i) {
            SequencerVoiceMap::MaterializeFrom(payload_->keys, selected, i, layers[i]);
            layers[i].preview = true;
            layers[i].live_note = id;
            gated = gated || !layers[i].one_shot;
            if (!id.Valid())
                layers[i].one_shot = false;  // Audition always has a bounded musical gate
        }
        // Audition may replace its own notes, never steal a user's Track.
        auto policy = payload_->policy;
        policy.steal = Allocation::StealFrom::OwnOnly;
        const auto group = voices.TriggerGroup(layers, selected.count, policy);
        if (group && remember && mono) {
            if (gated)
                held_.Add(0, id, velocity);
            else
                held_.Clear(1);
        }
        return group;
    }
    Payload* payload_ = nullptr;
    MonoHeldKeys held_;
    std::atomic<uint32_t> published_{0}, acknowledged_{0}, lease_{0}, audition_{0};
    // Callback-owned state only.
    uint32_t observed_ = 0, active_ = 0, lease_seen_ = 0, remaining_ = 0;
    uint32_t audition_seen_ = 0, gate_ = 0;
    uint64_t group_ = 0;
};
}  // namespace WaveX::AudioEngine
