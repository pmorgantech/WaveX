#pragma once
#include "audio/sfz_loader.hpp"

namespace WaveX::Storage {
// Foreground owner of Instrument Pool slot commands (architecture.md §5.3).
// Every command names the sound it expects at a slot by identity and revision
// and completes synchronously: there is no card access, and only Tracks whose
// sound changes are stopped, through the same boundary Bank jobs use. The last
// outcome is retained, so a repeated request is answered rather than rerun.
class PoolSession {
   public:
    struct Boundary {
        bool (*stop_tracks)(uint16_t);
        void (*publish)();
    };
    PoolSession(SampleMemMgr&, AudioEngine::SamplePool&, Boundary);
    PoolSession(const PoolSession&) = delete;
    PoolSession& operator=(const PoolSession&) = delete;
    // True when the command changed the Pool. Every valid request, accepted
    // or refused, leaves one retained status to send; invalid ones are dropped.
    bool Request(const Protocol::PoolOpMessage&, bool external_busy = false);
    bool ReplyPending() const { return reply_; }
    void ReplySent() { reply_ = false; }
    const Protocol::PoolStatusMessage& Status() const { return status_; }
    // Fills one page of 16 slots from the live Pool. Read-only.
    static void Page(uint32_t request_id, uint8_t page, Protocol::PoolPageMessage& out);

   private:
    uint8_t Run(const Protocol::PoolOpMessage&);
    uint8_t Assign(const Protocol::PoolOpMessage&);
    uint8_t Unassign(const Protocol::PoolOpMessage&);
    uint8_t Duplicate(const Protocol::PoolOpMessage&);
    uint8_t Remove(const Protocol::PoolOpMessage&);
    bool Stop(uint16_t tracks);
    SampleMemMgr& memory_;
    AudioEngine::SamplePool& pool_;
    Boundary boundary_;
    Protocol::PoolStatusMessage status_{};
    bool reply_ = false;
};
}  // namespace WaveX::Storage
