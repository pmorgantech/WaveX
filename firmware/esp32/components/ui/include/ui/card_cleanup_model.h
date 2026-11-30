#pragma once
#include "spi_protocol/protocol.h"
namespace wavex_ui {
// Clean up card on the Storage page. Only this page's own SCAN can arm a
// CONFIRM: the scan's request id is the token the Daisy answers with, so a
// confirmation left by another visit (or read by a GET) never authorizes one.
class CardCleanupModel {
   public:
    bool CanConfirm() const {
        return !pending_ && scanned_ && state_.state == WaveX::Protocol::CLEANUP_CONFIRMATION &&
               state_.token == scanned_;
    }
    WaveX::Protocol::CardCleanupOpMessage Request(uint8_t op, uint32_t id) {
        using namespace WaveX::Protocol;
        CardCleanupOpMessage request{id, 0, op, {}};
        if (op == CLEANUP_CONFIRM) {
            if (!CanConfirm())
                return {};  // not a valid command
            request.token = state_.token;
            confirmed_ = last_ = id;
            scanned_ = 0;
        } else if (op == CLEANUP_SCAN) {
            scanned_ = last_ = id;
            confirmed_ = 0;
        } else if (op == CLEANUP_CANCEL) {
            scanned_ = confirmed_ = last_ = 0;
        }
        expected_ = id;
        if (op != CLEANUP_GET)
            pending_ = true;
        return request;
    }
    bool Accept(const WaveX::Protocol::CardCleanupStateMessage& state) {
        using namespace WaveX::Protocol;
        if (!IsValidCardCleanupState(state) || state.request_id != expected_ ||
            state.request_id == accepted_)
            return false;
        accepted_ = state.request_id;
        state_ = state;
        pending_ = false;
        if (state.state != CLEANUP_SCANNING && state.state != CLEANUP_CONFIRMATION)
            scanned_ = 0;
        return true;
    }
    void SendFailed() {
        pending_ = false;
        scanned_ = confirmed_ = last_ = 0;
    }
    const WaveX::Protocol::CardCleanupStateMessage& State() const { return state_; }
    bool Pending() const { return pending_; }
    // This page's scan is running or waiting for the user.
    bool Armed() const { return scanned_ != 0; }
    bool Busy() const {
        return pending_ || state_.state == WaveX::Protocol::CLEANUP_SCANNING ||
               state_.state == WaveX::Protocol::CLEANUP_CLEANING;
    }
    // The counts and result shown belong to this page's last SCAN or CONFIRM:
    // its walk is running, or it is the walk that finished last.
    bool Ours() const {
        using namespace WaveX::Protocol;
        return last_ && (state_.completed_request_id == last_ || state_.state == CLEANUP_SCANNING ||
                         state_.state == CLEANUP_CLEANING);
    }
    bool Confirmed() const { return confirmed_ != 0; }
    // A CONFIRM was sent but the Daisy no longer remembers it (it restarted).
    bool UnknownResult() const {
        return !pending_ && confirmed_ && state_.completed_request_id != confirmed_ &&
               state_.state != WaveX::Protocol::CLEANUP_CLEANING;
    }

   private:
    WaveX::Protocol::CardCleanupStateMessage state_{};
    uint32_t expected_ = 0, scanned_ = 0, accepted_ = 0, confirmed_ = 0, last_ = 0;
    bool pending_ = false;
};
}  // namespace wavex_ui
