#pragma once
#include "ff.h"
#include "spi_protocol/protocol.h"

namespace WaveX::Storage {
// Main-loop only, including request dispatch. FIL and block are AXI SRAM.
// Accepted transfer excludes competing storage jobs until terminal cleanup.
class UsbImportJob {
   public:
    void Request(const Protocol::ImportOpMessage&, uint32_t now, bool busy);
    void Data(const Protocol::ImportDataMessage&, uint32_t now);
    void Pump(uint32_t now);
    bool Busy() const { return phase_ != Phase::Idle; }
    const Protocol::ImportStatusMessage& Status() const { return reply_; }
    bool ReplyPending() const { return reply_pending_; }
    void ReplySent() { reply_pending_ = false; }

   private:
    enum class Phase { Idle, Prepare, Receive, Write, Close, Verify, Publish };
    void Finish(uint8_t error);
    void Reply(uint32_t request);
    FIL file_{};
    alignas(32) uint8_t block_[Protocol::IMPORT_CHUNK_BYTES]{};
    Protocol::ImportStatusMessage status_{}, reply_{};
    char destination_[112]{}, temporary_[112]{};
    uint32_t last_activity_ = 0;
    uint16_t pending_bytes_ = 0;
    Phase phase_ = Phase::Idle;
    bool open_ = false, owned_ = false, reply_pending_ = false;
};
}  // namespace WaveX::Storage
