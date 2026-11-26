#pragma once
#include "audio/sfz_loader.hpp"
#include "audio/stop_state.hpp"

namespace WaveX::Storage {
// Foreground owner of Preset Pool slot commands and Preset edits (Voice/Preset
// roadmap Stage 6a), modelled on PoolSession. Every command names the Preset it
// expects at a slot by identity and revision and completes without card access, and only Tracks
// whose Preset changes binding are stopped, through the same boundary Bank jobs use. The last
// outcome is retained, so a repeated request is answered rather than rerun.
class PresetSession {
   public:
    struct Boundary {
        AudioEngine::StopState (*stop_tracks)(uint16_t);
        void (*publish)();
    };
    PresetSession(SampleMemMgr&, AudioEngine::SamplePool&, Boundary);
    PresetSession(const PresetSession&) = delete;
    PresetSession& operator=(const PresetSession&) = delete;
    // True when the command changed the pool. Every valid request, accepted or
    // refused, leaves one retained status to send; invalid ones are dropped.
    bool Request(const Protocol::PresetOpMessage&, bool external_busy = false);
    // Main loop. A command whose Track stop was still pending waits, its Tracks
    // silent, and runs again here; it is answered once it completes. Requests
    // other than its retransmit are dropped meanwhile (the frontend retries).
    bool Resume(bool external_busy = false);
    bool Deferred() const { return deferred_; }
    bool ReplyPending() const { return reply_; }
    void ReplySent() { reply_ = false; }
    const Protocol::PresetStatusMessage& Status() const { return status_; }
    // Reads or edits one Preset's refs and globals. The reply is the whole
    // Preset after the edit (or unchanged on an error).
    bool Edit(const Protocol::PresetEditOpMessage&, bool external_busy = false);
    bool EditReplyPending() const { return edit_reply_; }
    void EditReplySent() { edit_reply_ = false; }
    const Protocol::PresetEditSyncMessage& EditSync() const { return edit_; }
    // Fills one page of 16 slots from the live pool. Read-only.
    static void Page(uint32_t request_id, uint8_t page, Protocol::PresetPageMessage& out);

   private:
    uint8_t Run(const Protocol::PresetOpMessage&);
    uint8_t Assign(const Protocol::PresetOpMessage&);
    uint8_t Unassign(const Protocol::PresetOpMessage&);
    uint8_t Create(const Protocol::PresetOpMessage&);
    uint8_t Duplicate(const Protocol::PresetOpMessage&);
    uint8_t Remove(const Protocol::PresetOpMessage&);
    bool Execute(const Protocol::PresetOpMessage&, bool external_busy, bool resumed);
    bool Stop(uint16_t tracks);
    SampleMemMgr& memory_;
    AudioEngine::SamplePool& pool_;
    Boundary boundary_;
    Protocol::PresetStatusMessage status_{};
    Protocol::PresetEditSyncMessage edit_{};
    bool reply_ = false, edit_reply_ = false;
    Protocol::PresetOpMessage deferred_request_{};
    bool deferred_ = false, stop_pending_ = false;
};
}  // namespace WaveX::Storage
