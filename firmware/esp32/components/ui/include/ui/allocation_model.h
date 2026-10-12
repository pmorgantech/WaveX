#pragma once
#include "spi_protocol/protocol.h"
namespace wavex_ui {
class AllocationModel {
   public:
    // Sound scope addresses a Voice (`voice` slot + `voice_id`; `track` ignored),
    // Track scope addresses a Track (`voice`/`voice_id` ignored).
    void Reset(uint8_t scope, uint8_t track, uint8_t voice, uint32_t voice_id) {
        const bool sound = scope == WaveX::Protocol::ALLOC_SOUND;
        state_ = {};
        state_.scope = scope;
        state_.track = sound ? 0 : track;
        state_.voice = sound ? voice : 0;
        state_.voice_id = sound ? voice_id : 0;
        expected_ = pending_ = 0;
        valid_ = false;
    }
    void Expect(uint32_t id) { expected_ = id; }
    bool Accept(const WaveX::Protocol::AllocationSyncMessage& s) {
        if (s.track != state_.track || s.scope != state_.scope || s.voice != state_.voice ||
            s.voice_id != state_.voice_id || !WaveX::Protocol::IsValidAllocationSync(s) ||
            (!expected_ && !pending_) || (s.request_id != expected_ && s.request_id != pending_))
            return false;
        // A read can overtake an edit acknowledgement. Keep the edit pending
        // until its retained completion is observed; never retry a mutation.
        if (valid_ && static_cast<int32_t>(s.revision - state_.revision) < 0)
            return false;
        state_ = s;
        valid_ = true;
        if (s.request_id == expected_)
            expected_ = 0;
        if (pending_ && s.completed_request_id == pending_)
            pending_ = 0;
        return true;
    }
    bool Begin(uint32_t id,
               uint8_t op,
               WaveX::Allocation::Policy value,
               bool inherit,
               WaveX::Protocol::AllocationOpMessage& out) {
        if (!Ready())
            return false;
        out = {};
        out.request_id = id;
        out.revision = state_.revision;
        out.track = state_.track;
        out.voice = state_.voice;
        out.voice_id = state_.voice_id;
        out.scope = state_.scope;
        out.op = op;
        out.policy = value;
        out.inherit = inherit;
        if (!WaveX::Protocol::IsValidAllocationOp(out))
            return false;
        pending_ = id;
        return true;
    }
    void SendFailed() { pending_ = 0; }
    bool Pending() const { return pending_ != 0; }
    bool Valid() const { return valid_; }
    bool Ready() const {
        return valid_ && state_.valid && state_.revision && !state_.busy && !pending_;
    }
    const WaveX::Protocol::AllocationSyncMessage& State() const { return state_; }
    WaveX::Allocation::Policy Effective() const {
        return state_.scope == WaveX::Protocol::ALLOC_SOUND || state_.inherited
                   ? state_.sound
                   : state_.track_policy;
    }

   private:
    WaveX::Protocol::AllocationSyncMessage state_;
    uint32_t expected_ = 0, pending_ = 0;
    bool valid_ = false;
};
}  // namespace wavex_ui
