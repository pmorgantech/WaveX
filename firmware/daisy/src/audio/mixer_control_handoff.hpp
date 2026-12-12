#pragma once

#include "spi_protocol/protocol.h"

#include "audio/track_mix.hpp"
#include "sequencer/pattern_data.hpp"
#include "snapshot_mailbox.hpp"
#include <array>
#include <atomic>

namespace WaveX {
namespace AudioEngine {

// Main owns pending controls; callback owns TrackMixer, including ramp state.
// Publishing the complete table makes a solo/mute-mask transition indivisible
// and lets repeated edits coalesce without losing changes to other Tracks.
class MixerControlHandoff {
   public:
    struct Controls {
        std::array<Mix::TrackMix, Mix::kNumTracks> tracks;
        float master_gain = 1.0f;
        uint16_t solo_mask = 0;
    };
    // Main-loop snapshots contain accepted targets, never callback ramp state.
    const Controls& Pending() const { return pending_; }
    uint32_t Revision() const { return revision_; }
    void Restore(const Controls& controls) {
        if (RecallBusy())
            return;
        ++revision_;
        pending_ = controls;
        pending_.solo_mask = 0;  // Solo is transient and never recalled from a file.
        mailbox_.Publish(pending_);
    }
    void Init() {
        pending_ = Controls{};
        deferred_marks_ = {};
        mailbox_.Init(pending_);
        recall_state_.store(RecallState::Idle, std::memory_order_relaxed);
        revision_ = 0;
    }

    // An edit that arrives during a recall is held and applied once the
    // Project owner retires the recall (ApplyDeferredEdits), so it wins over
    // the recalled scene instead of being lost.
    void Update(const Protocol::MixOpMessage& message) {
        if (RecallBusy()) {
            ApplyOp(deferred_, message, &deferred_marks_);
            return;
        }
        const auto previous = pending_;
        if (ApplyOp(pending_, message, nullptr))
            Commit(previous);
    }
    // Foreground, after FinishRecall: merge the edits held during the recall.
    void ApplyDeferredEdits() {
        if (RecallBusy() || !deferred_marks_.Any())
            return;
        const auto previous = pending_;
        const auto& m = deferred_marks_;
        for (uint8_t t = 0; t < Mix::kNumTracks; ++t) {
            const uint16_t bit = static_cast<uint16_t>(1u << t);
            if (m.gain & bit)
                pending_.tracks[t].gain = deferred_.tracks[t].gain;
            if (m.pan & bit)
                pending_.tracks[t].pan_offset = deferred_.tracks[t].pan_offset;
            if (m.mute & bit)
                pending_.tracks[t].mute = deferred_.tracks[t].mute;
        }
        if (m.master)
            pending_.master_gain = deferred_.master_gain;
        if (m.solo)
            pending_.solo_mask = deferred_.solo_mask;
        deferred_marks_ = {};
        Commit(previous);
    }

    // Foreground only: read accepted targets without touching callback-owned ramps.
    Protocol::MixStateMessage Read(const Protocol::MixStateRequest& request) const {
        Protocol::MixStateMessage state{};
        state.request_id = request.request_id;
        state.track = request.track;
        if (!request.request_id || RecallBusy())
            return state;
        if (request.track == Protocol::MIX_MASTER_TRACK) {
            state.valid = 1;
            state.gain = Mix::GainDbToWire(Mix::LinearToDb(pending_.master_gain));
            return state;
        }
        if (request.track >= Mix::kNumTracks)
            return state;
        const auto& strip = pending_.tracks[request.track];
        state.valid = 1;
        state.gain = Mix::GainDbToWire(Mix::LinearToDb(strip.gain));
        state.pan = static_cast<uint16_t>(std::lround((strip.pan_offset + 1.0f) * 32767.5f));
        state.mute = strip.mute;  // user mute, independent of temporary Solo
        return state;
    }

    void ApplyTo(Mix::TrackMixer& mixer) {
        Controls latest;
        if (!mailbox_.ConsumeLatest(latest)) {
            return;
        }
        const uint16_t solo_exclusions = Mix::ExpandSoloToMutes(latest.solo_mask, 0);
        for (uint8_t track = 0; track < Mix::kNumTracks; ++track) {
            mixer.SetGain(track, latest.tracks[track].gain);
            mixer.SetPanOffset(track, latest.tracks[track].pan_offset);
            const bool excluded_by_solo = (solo_exclusions & (1u << track)) != 0;
            mixer.SetMute(track, latest.tracks[track].mute || excluded_by_solo);
        }
        mixer.SetMasterGain(latest.master_gain);
    }

    // Foreground admits one immutable recall. Ordinary mix edits wait (held in
    // deferred_) and readback is refused until the Project owner retires the
    // callback acknowledgement.
    bool RecallBusy() const {
        return recall_state_.load(std::memory_order_acquire) != RecallState::Idle;
    }
    bool BeginRecall(const Mix::TrackMix (&tracks)[Mix::kNumTracks]) {
        if (RecallBusy())
            return false;
        recall_ = pending_;  // master and transient solo remain session-owned
        for (uint8_t t = 0; t < Mix::kNumTracks; ++t)
            recall_.tracks[t] = tracks[t];
        recall_state_.store(RecallState::Requested, std::memory_order_release);
        return true;
    }
    bool FinishRecall(bool& applied) {
        const auto state = recall_state_.load(std::memory_order_acquire);
        if (state != RecallState::Applied && state != RecallState::Cancelled)
            return false;
        applied = state == RecallState::Applied;
        if (applied) {
            pending_ = recall_;
            ++revision_;
        }
        recall_state_.store(RecallState::Idle, std::memory_order_release);
        return true;
    }
    // Sequencer context, once per prepared block, after transport commands and
    // before the scheduler tick. Clock is the context-owned scheduler; frame
    // comparison preserves its tempo/phase mapping and never fires before the
    // musical bar boundary. True means the block being prepared carries the
    // recall: the callback applies it with ApplyDueRecall at that block's
    // start, before the mix Tick (roadmap 2.S S3).
    template <typename Clock>
    bool DecideRecall(const Clock& clock) {
        auto state = recall_state_.load(std::memory_order_acquire);
        if (state == RecallState::Requested) {
            if (clock.IsPlaying()) {
                constexpr double bar = 4 * Sequencer::kInternalPpqn;
                recall_tick_ = (std::floor(clock.PositionTicks() / bar) + 1) * bar;
                recall_epoch_ = clock.RunEpoch();
                recall_state_.store(RecallState::Waiting, std::memory_order_release);
                return false;
            }
        } else if (state == RecallState::Waiting) {
            if (!clock.IsPlaying() || clock.RunEpoch() != recall_epoch_) {
                recall_state_.store(RecallState::Cancelled, std::memory_order_release);
                return false;
            }
            if (clock.CurrentFrame() < clock.FrameAtTick(recall_tick_))
                return false;
        } else
            return false;
        recall_state_.store(RecallState::Due, std::memory_order_release);
        return true;
    }
    // Callback, at the start of the block that carries the recall.
    void ApplyDueRecall(Mix::TrackMixer& mixer) {
        if (recall_state_.load(std::memory_order_acquire) != RecallState::Due)
            return;
        mixer.RecallTracks(recall_.tracks, recall_.solo_mask);
        recall_state_.store(RecallState::Applied, std::memory_order_release);
    }
    // Both halves at once, for a single owner (tests).
    template <typename Clock>
    void ApplyRecall(Mix::TrackMixer& mixer, const Clock& clock) {
        if (DecideRecall(clock))
            ApplyDueRecall(mixer);
    }

   private:
    struct Marks {
        uint16_t gain = 0, pan = 0, mute = 0;
        bool master = false, solo = false;
        bool Any() const { return gain || pan || mute || master || solo; }
    };
    static bool ApplyOp(Controls& c, const Protocol::MixOpMessage& message, Marks* marks) {
        using namespace Protocol;
        const uint16_t bit = static_cast<uint16_t>(1u << (message.track & 15));
        switch (message.op) {
            case MIX_OP_SET_GAIN:
            case MIX_OP_SET_PAN:
            case MIX_OP_SET_MUTE:
                if (message.track >= Mix::kNumTracks)
                    return false;
                if (message.op == MIX_OP_SET_GAIN) {
                    c.tracks[message.track].gain =
                        Mix::DbToLinear(Mix::WireToGainDb(message.value));
                    if (marks)
                        marks->gain |= bit;
                } else if (message.op == MIX_OP_SET_PAN) {
                    c.tracks[message.track].pan_offset = Mix::WireToPan(message.value);
                    if (marks)
                        marks->pan |= bit;
                } else {
                    c.tracks[message.track].mute = message.value != 0;
                    if (marks)
                        marks->mute |= bit;
                }
                return true;
            case MIX_OP_SET_MUTE_MASK:
                for (uint8_t track = 0; track < Mix::kNumTracks; ++track)
                    c.tracks[track].mute = ((message.value >> track) & 1u) != 0;
                if (marks)
                    marks->mute = 0xffff;
                return true;
            case MIX_OP_SET_SOLO_MASK:
                c.solo_mask = message.value;
                if (marks)
                    marks->solo = true;
                return true;
            case MIX_OP_SET_MASTER:
                c.master_gain = Mix::DbToLinear(Mix::WireToGainDb(message.value));
                if (marks)
                    marks->master = true;
                return true;
            default:
                return false;
        }
    }
    // Track edits move the revision (scene "modified"); master and solo do not.
    void Commit(const Controls& previous) {
        for (uint8_t t = 0; t < Mix::kNumTracks; ++t) {
            if (previous.tracks[t].gain != pending_.tracks[t].gain ||
                previous.tracks[t].pan_offset != pending_.tracks[t].pan_offset ||
                previous.tracks[t].mute != pending_.tracks[t].mute) {
                ++revision_;
                break;
            }
        }
        mailbox_.Publish(pending_);
    }
    Controls deferred_;  // foreground only; meaningful where deferred_marks_ is set
    Marks deferred_marks_;
    // Due: the context has put the recall in a prepared block; the callback
    // applies it and moves to Applied.
    enum class RecallState : uint32_t { Idle, Requested, Waiting, Due, Applied, Cancelled };
    static_assert(std::atomic<RecallState>::is_always_lock_free, "callback recall state");
    std::atomic<RecallState> recall_state_{RecallState::Idle};
    Controls recall_;  // foreground writes only while Idle; callback borrows until acknowledgement
    double recall_tick_ = 0;  // sequencer context only
    uint32_t recall_epoch_ = 0, revision_ = 0;
    Controls pending_;
    SnapshotMailbox<Controls> mailbox_;
};

}  // namespace AudioEngine
}  // namespace WaveX
