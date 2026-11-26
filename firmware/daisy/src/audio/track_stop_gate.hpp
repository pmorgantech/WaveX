#pragma once
#include "callback_stop_fence.hpp"
#include "stop_state.hpp"
#include <cstdint>

namespace WaveX::AudioEngine {
// Main loop only. Turns the callback stop fence into request-then-poll so no
// caller blocks the main loop while it waits for the callback. A caller revokes
// its Tracks' voice maps, asks for their stop, and on Pending asks again on a
// later pass. A completed stop is a credit for its Tracks until their maps are
// republished (Reopened): with the maps revoked nothing can start a voice on
// them, so the caller may free what they played. A stop the callback has not
// answered within kTimeoutMs is withdrawn and refused, so its Tracks are never
// cut later; a stopped or missing callback never grants the credit.
class TrackStopGate {
   public:
    static constexpr uint32_t kTimeoutMs = 10;
    void Init(CallbackStopFence& fence) {
        fence_ = &fence;
        stopped_ = pending_ = 0;
        generation_ = started_ = 0;
    }
    StopState Request(uint16_t tracks, uint32_t now) {
        Settle();
        if ((stopped_ & tracks) == tracks)
            return StopState::Stopped;
        const auto wanted = static_cast<uint16_t>(tracks & ~stopped_);
        if ((pending_ & wanted) != wanted) {
            if (!pending_)
                started_ = now;
            else if (fence_->Withdraw(generation_))
                stopped_ |= pending_;  // it completed in the meantime
            pending_ = static_cast<uint16_t>((pending_ | wanted) & ~stopped_);
            if (!pending_)
                return StopState::Stopped;
            generation_ = fence_->RequestStop(pending_);
            return StopState::Pending;
        }
        if (now - started_ < kTimeoutMs)
            return StopState::Pending;
        const bool completed = fence_->Withdraw(generation_);
        if (completed)
            stopped_ |= pending_;
        pending_ = 0;
        return completed ? StopState::Stopped : StopState::Refused;
    }
    // A voice-map publish for `tracks`: their credit is void, and a stop still
    // outstanding for them is withdrawn so it cannot cut what now plays.
    void Reopened(uint16_t tracks) {
        stopped_ &= static_cast<uint16_t>(~tracks);
        if (!(pending_ & tracks))
            return;
        if (fence_->Withdraw(generation_)) {
            stopped_ |= static_cast<uint16_t>(pending_ & ~tracks);
            pending_ = 0;
            return;
        }
        pending_ &= static_cast<uint16_t>(~tracks);
        if (pending_)
            generation_ = fence_->RequestStop(pending_);
    }

   private:
    void Settle() {
        if (pending_ && fence_->Complete(generation_)) {
            stopped_ |= pending_;
            pending_ = 0;
        }
    }
    CallbackStopFence* fence_ = nullptr;
    uint16_t stopped_ = 0, pending_ = 0;
    uint32_t generation_ = 0, started_ = 0;
};
}  // namespace WaveX::AudioEngine
