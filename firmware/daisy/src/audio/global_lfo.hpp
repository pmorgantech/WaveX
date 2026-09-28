#pragma once
#include "memory_sections.h"
#include "spi_protocol/protocol.h"

#include "lfo.hpp"
#include "snapshot_mailbox.hpp"
#include <cmath>

namespace WaveX::AudioEngine {
// Project-owned performance control. Foreground owns requests/replies; the
// callback owns phase and acquires an immutable settings/reset snapshot.
class GlobalLfo {
   public:
    void Init() {
        mailbox_.Init(published_);
        lfo_.Init(1000.f);
        configured_ = false;
    }
    void Request(const Protocol::GlobalLfoOpMessage& request, bool busy = false) {
        using namespace Protocol;
        if (!IsValidGlobalLfoOp(request))
            return;
        reply_.request_id = request.request_id;
        pending_ = true;
        if (request.op == GLOBAL_LFO_GET || request.request_id == reply_.completed_request_id)
            return;
        reply_.completed_request_id = request.request_id;
        reply_.error = busy ? 2 : request.revision != reply_.revision;
        if (reply_.error)
            return;
        if (request.op == GLOBAL_LFO_SET)
            reply_.value = request.value;
        else
            ++published_.reset;
        if (!++reply_.revision)
            ++reply_.revision;
        published_.value = reply_.value;
        mailbox_.Publish(published_);
    }
    // Foreground Project commit only; uses the existing callback mailbox.
    void Restore(const Protocol::GlobalLfoSettings& value) {
        reply_.value = value;
        reply_.error = 0;
        if (!++reply_.revision)
            ++reply_.revision;
        published_.value = value;
        ++published_.reset;
        mailbox_.Publish(published_);
        pending_ = true;
    }
    template <class Send>
    void Pump(Send send) {
        if (pending_ && send(Protocol::MSG_GLOBAL_LFO_SYNC, &reply_, sizeof(reply_)) >= 0)
            pending_ = false;
    }
    WAVEX_ITCM_CODE_NAMED("lfo.GlobalTick")
    float Tick(float tempo, bool playing, uint32_t run, bool note) {
        const bool changed = mailbox_.ConsumeLatest(active_);
        const auto& v = active_.value;
        // The callback owns these derived settings. Every settings publication
        // and every synced tempo change (including clock servo updates) refreshes
        // them; phase, retriggers and sample-and-hold still advance every tick.
        if (!configured_ || changed)
            lfo_.SetWave(static_cast<LfoWave>(v.wave));
        if (!configured_ || changed || (v.sync_div && tempo != tempo_)) {
            float hz = v.rate_hz;
            if (v.sync_div) {
                const auto& d = LfoControl::kDivisions[v.sync_div];
                hz = std::ldexp(tempo / 60.f, d.shift) / d.divisor;
            }
            lfo_.SetRateHz(hz);
            tempo_ = tempo;
            configured_ = true;
        }
        if (reset_ != active_.reset || (v.restart == 1 && playing && (!playing_ || run != run_)) ||
            (v.restart == 2 && note))
            lfo_.Retrigger();
        reset_ = active_.reset;
        playing_ = playing;
        run_ = run;
        return lfo_.Tick();
    }
    const Protocol::GlobalLfoSyncMessage& State() const { return reply_; }
    float Phase() const { return lfo_.Phase(); }

   private:
    struct Settings {
        Protocol::GlobalLfoSettings value;
        uint32_t reset = 0;
    };
    Protocol::GlobalLfoSyncMessage reply_;
    SnapshotMailbox<Settings> mailbox_;
    Settings published_, active_;
    Lfo lfo_;
    uint32_t reset_ = 0, run_ = 0;
    bool pending_ = false, playing_ = false, configured_ = false;
    float tempo_ = 0;
};
}  // namespace WaveX::AudioEngine
