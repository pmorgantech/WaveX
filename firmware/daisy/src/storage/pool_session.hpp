#pragma once
#include "audio/sfz_loader.hpp"
#include "audio/stop_state.hpp"

namespace WaveX::Storage {
// Foreground owner of Voice Pool slot commands (architecture.md §5.3).
// Every command names the sound it expects at a slot by identity and revision
// and completes without card access, once its Track stop does; only Tracks whose
// sound changes are stopped, through the same boundary Bank jobs use. The last
// outcome is retained, so a repeated request is answered rather than rerun.
class PoolSession {
   public:
    struct Boundary {
        AudioEngine::StopState (*stop_tracks)(uint16_t);
        void (*publish)();
    };
    PoolSession(SampleMemMgr&, AudioEngine::SamplePool&, Boundary);
    PoolSession(const PoolSession&) = delete;
    PoolSession& operator=(const PoolSession&) = delete;
    // True when the command changed the Pool. Every valid request, accepted
    // or refused, leaves one retained status to send; invalid ones are dropped.
    bool Request(const Protocol::PoolOpMessage&, bool external_busy = false);
    // Main loop. A command whose Track stop was still pending waits, its Tracks
    // silent, and runs again here; it is answered once it completes. Requests
    // other than its retransmit are dropped meanwhile (the frontend retries).
    bool Resume(bool external_busy = false);
    bool Deferred() const { return deferred_; }
    bool ReplyPending() const { return reply_; }
    void ReplySent() { reply_ = false; }
    const Protocol::PoolStatusMessage& Status() const { return status_; }
    // Fills one page of 16 slots from the live Pool. Read-only.
    static void Page(uint32_t request_id, uint8_t page, Protocol::PoolPageMessage& out);

   private:
    uint8_t Run(const Protocol::PoolOpMessage&);
    uint8_t Duplicate(const Protocol::PoolOpMessage&);
    uint8_t Remove(const Protocol::PoolOpMessage&);
    bool Execute(const Protocol::PoolOpMessage&, bool external_busy, bool resumed);
    bool Stop(uint16_t tracks);
    SampleMemMgr& memory_;
    AudioEngine::SamplePool& pool_;
    Boundary boundary_;
    Protocol::PoolStatusMessage status_{};
    bool reply_ = false;
    Protocol::PoolOpMessage deferred_request_{};
    bool deferred_ = false, stop_pending_ = false;
};
}  // namespace WaveX::Storage
