#pragma once
#include "ff.h"
#include "spi_protocol/protocol.h"
namespace WaveX::Storage {
// Foreground only. Caller owns the audio/storage lease for the entire Busy lifetime.
class UsbStorageJob {
   public:
    void Request(const Protocol::UsbStorageOpMessage&,
                 uint32_t now,
                 bool available,
                 bool idle,
                 bool destination_ready = true);
    void Media(bool ready, uint32_t generation);
    void DestinationLost();
    void Pump(uint32_t now);
    bool Busy() const { return phase_ != Phase::Idle; }
    bool ReplyPending() const { return reply_pending_; }
    void ReplySent() { reply_pending_ = false; }
    const Protocol::UsbStorageStatusMessage& Reply() const { return reply_; }

   private:
    enum class Phase {
        Idle,
        Wait,
        OpenDirectory,
        Scan,
        OpenSource,
        Prepare,
        Read,
        Write,
        Close,
        Verify,
        Publish
    };
    void Respond(uint32_t id);
    void Finish(uint8_t error);
    Protocol::UsbStorageStatusMessage state_{}, reply_{};
    Protocol::UsbStorageOpMessage request_{};
    FIL source_{}, destination_{};
    DIR directory_{};
    alignas(32) uint8_t buffer_[512]{};
    char target_[112]{}, temporary_[112]{};
    uint32_t started_ = 0, generation_ = 0, skipped_ = 0;
    UINT bytes_ = 0;
    Phase phase_ = Phase::Idle;
    bool ready_ = false, source_open_ = false, target_open_ = false, dir_open_ = false,
         owned_ = false, reply_pending_ = false;
};
}  // namespace WaveX::Storage
