#pragma once
#include "sample_pool.hpp"

namespace WaveX::AudioEngine {
// Foreground-only private ownership table for a whole-Project load. The live
// pool must remain immutable while Active(); its payloads stay allocated.
// Whole-Project replacement starts with empty Instrument ownership. Bank
// recall retains the full working Instrument table and its Sample owners;
// borrowed PCM remains live until commit or rollback finishes.
class SamplePoolStage {
   public:
    SamplePoolStage(SamplePool& live, SamplePool& candidate, SampleMemMgr& memory)
        : live_(live), candidate_(candidate), memory_(memory) {}
    ~SamplePoolStage() { Rollback(); }
    SamplePoolStage(const SamplePoolStage&) = delete;
    SamplePoolStage& operator=(const SamplePoolStage&) = delete;
    bool Begin(uint16_t retained_tracks = 0, bool retain_instruments = false) {
        if (active_ || &live_ == &candidate_)
            return false;
        candidate_.CopyStateFrom(live_);
        candidate_.ForEach([retained_tracks, retain_instruments](SamplePool::Record& record) {
            record.used_by &= retained_tracks;
            if (!retain_instruments)
                record.instrument_owners.Clear();
        });
        additions_ = false;
        active_ = true;
        return true;
    }
    // Additive preload preserves every live record, including unpinned orphans.
    // No old PCM is retired and no audio stop fence is needed at commit.
    bool BeginAdditions() {
        if (!Begin(UINT16_MAX, true))
            return false;
        additions_ = true;
        return true;
    }
    bool Active() const { return active_; }
    // Caller has cancelled/drained the current loader job first. Only samples
    // admitted into the candidate are released; live ids/handles/undo survive.
    void Rollback() {
        if (!active_)
            return;
        candidate_.ForEach([&](SamplePool::Record& record) {
            if (!live_.Find(record.sample_id))
                Release(record);
        });
        active_ = false;
    }
    // Replacement requires the audio stop fence and a complete candidate Instrument/Track state.
    // BeginAdditions instead requires immutable live PCM/metadata throughout.
    // This metadata copy cannot fail or allocate. Only now retire old PCM
    // that candidate Instruments, explicit pins and render/voice holds do not retain.
    bool Commit() {
        if (!active_)
            return false;
        candidate_.ForEach([&](SamplePool::Record& record) {
            if (!additions_ && candidate_.Releasable(record.sample_id))
                Release(record);
        });
        live_.CopyStateFrom(candidate_);
        active_ = false;
        return true;
    }

   private:
    void Release(SamplePool::Record& record) {
        const uint16_t id = record.sample_id;
        record.instrument_owners.Clear();  // private-only on rollback; releasable on commit
        if (record.payload.handle.len)
            memory_.release(&record.payload.handle);
        candidate_.Remove(id);
    }
    SamplePool& live_;
    SamplePool& candidate_;
    SampleMemMgr& memory_;
    bool active_ = false;
    bool additions_ = false;
};
}  // namespace WaveX::AudioEngine
