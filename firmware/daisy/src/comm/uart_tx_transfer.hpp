#pragma once

#include "uart_protocol/uart_protocol.h"

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace WaveX::Comm::Uart4Dma {
enum class TxResult : uint8_t { Idle, Pending, Sent, Failed };

// The foreground owns the staging buffer except between Begin and a terminal
// Poll. Only the UART transmission-complete ISR can report a successful send.
class TxTransfer {
   public:
    bool Begin(uint32_t now, size_t bytes, uint32_t baud) {
        if (!baud || !bytes || bytes > UINT16_MAX || state_.load() != State::Idle)
            return false;
        start_ = now;
        timeout_ = UartProtocol::UartTxTimeoutMs(bytes, baud);
        state_.store(State::Active);
        return true;
    }

    void CompleteFromIsr() {
        State expected = State::Active;
        state_.compare_exchange_strong(expected, State::Sent);
    }
    void StartFailed() { state_.store(State::Recover); }

    template <typename Stop>
    TxResult Poll(uint32_t now, Stop stop) {
        State state = state_.load();
        if (state == State::Idle)
            return TxResult::Idle;
        if (state == State::Active) {
            if (now - start_ < timeout_)
                return TxResult::Pending;
            // A completion racing the deadline wins if it arrived first.
            if (state_.compare_exchange_strong(state, State::Recover))
                state = State::Recover;
        }
        if (state == State::Recover && !stop())
            return TxResult::Pending;
        state_.store(State::Idle);
        return state == State::Sent ? TxResult::Sent : TxResult::Failed;
    }

   private:
    enum class State : uint8_t { Idle, Active, Sent, Recover };
    static_assert(std::atomic<State>::is_always_lock_free);
    std::atomic<State> state_{State::Idle};
    uint32_t start_ = 0, timeout_ = 0;
};
}  // namespace WaveX::Comm::Uart4Dma
