#pragma once
#include "spi_protocol/protocol.h"
namespace wavex_ui {
// One admitted mutation, independent of GET correlation and page widgets.
// No timeout replays a command. Only a later authoritative idle read reconciles
// an unconfirmed outcome; positively observed active jobs retain ownership.
class SampleProcessModel {
   public:
    static constexpr uint32_t kAdmissionMs = 5000;
    bool Pending() const { return phase_ != Phase::Idle; }
    bool Unconfirmed() const { return uncertain_; }
    void Sent(const WaveX::Protocol::SampleProcessOpMessage& request, uint32_t now) {
        request_ = request;
        admitted_ = now;
        phase_ = Phase::Admitted;
        uncertain_ = false;
    }
    void Check(uint32_t now) {
        if (phase_ == Phase::Admitted && uint32_t(now - admitted_) >= kAdmissionMs) {
            phase_ = Phase::Unconfirmed;
            uncertain_ = true;
        }
    }
    void Observe(const WaveX::Protocol::SampleProcessStatusMessage& s,
                 uint32_t now,
                 uint32_t query_at) {
        if (!Pending() || s.track != request_.track || s.oscillator != request_.oscillator ||
            s.zone != request_.zone)
            return;
        Check(now);
        if (s.completed_request_id == request_.request_id) {
            phase_ = Phase::Idle;
            uncertain_ = false;
        } else if (s.busy && s.active_request_id == request_.request_id) {
            phase_ = Phase::Active;
            uncertain_ = false;
        } else if (!s.busy) {
            if (phase_ == Phase::Active) {
                phase_ = Phase::Unconfirmed;
                uncertain_ = true;
                admitted_ = now - kAdmissionMs;
                return;  // obtain a subsequent read before restoring readiness
            }
            if (phase_ == Phase::Unconfirmed && uint32_t(query_at - admitted_) < 0x80000000u &&
                uint32_t(query_at - admitted_) >= kAdmissionMs)
                phase_ = Phase::Idle;
        }
    }

   private:
    enum class Phase { Idle, Admitted, Active, Unconfirmed };
    WaveX::Protocol::SampleProcessOpMessage request_;
    uint32_t admitted_ = 0;
    Phase phase_ = Phase::Idle;
    bool uncertain_ = false;
};
}  // namespace wavex_ui
