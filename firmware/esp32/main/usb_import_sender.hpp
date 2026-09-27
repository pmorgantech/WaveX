#pragma once
#include "spi_protocol/protocol.h"

#include <algorithm>
#include <cstring>

namespace wavex_usb {
// One worker owns this sender and its open source file. Status is copied in
// from the link mailbox; the source is never consumed before the prior ACK.
class ImportSender {
    using Op = WaveX::Protocol::ImportOpMessage;
    using Data = WaveX::Protocol::ImportDataMessage;
    using Status = WaveX::Protocol::ImportStatusMessage;

   public:
    struct Io {
        bool (*op)(const Op&);
        bool (*data)(const Data&);
        bool (*read)(uint32_t offset, uint8_t* out, uint16_t size);
    };
    enum class Result { Idle, Busy, Done, Failed, Unknown };
    bool Begin(uint32_t id, const char* name, uint32_t bytes, uint32_t now) {
        if (Busy() || !name || std::strlen(name) >= sizeof(request_.name))
            return false;
        request_ = {};
        request_.request_id = id;
        request_.op = WaveX::Protocol::IMPORT_BEGIN;
        request_.total_bytes = bytes;
        std::strcpy(request_.name, name);
        if (!WaveX::Protocol::IsValidImportOp(request_))
            return false;
        result_ = Result::Busy;
        phase_ = Phase::Begin;
        offset_ = 0;
        error_ = 0;
        since_ = polled_ = now;
        attempts_ = 0;
        admitted_ = false;
        return true;
    }
    bool Busy() const { return result_ == Result::Busy; }
    Result Outcome() const { return result_; }
    uint8_t Error() const { return error_; }
    uint32_t Received() const { return offset_; }
    uint32_t Total() const { return request_.total_bytes; }
    void Abandon(const Io& io) {
        if (!Busy())
            return;
        if (admitted_) {
            auto cancel = request_;
            cancel.op = WaveX::Protocol::IMPORT_CANCEL;
            io.op(cancel);
        }
        result_ = admitted_ ? Result::Unknown : Result::Failed;
    }
    void Cancel(const Io& io, uint32_t now) {
        if (!Busy() || phase_ == Phase::Cancel || phase_ == Phase::WaitCancel)
            return;
        error_ = WaveX::Protocol::IMPORT_CANCELLED;
        if (!admitted_) {
            result_ = Result::Failed;
            return;
        }
        phase_ = Phase::Cancel;
        since_ = now;
        Pump(io, now);
    }
    void Accept(const Status& s, uint32_t now) {
        using namespace WaveX::Protocol;
        if (!Busy() || !IsValidImportStatus(s) || s.request_id != request_.request_id)
            return;
        if (s.error) {
            if (s.error != IMPORT_CANCELLED || error_ == 0)
                error_ = s.error;
            result_ = Result::Failed;
            return;
        }
        if (s.transfer_id != request_.request_id || s.total_bytes != request_.total_bytes)
            return;
        if (s.state == IMPORT_DONE && s.received == Total()) {
            offset_ = s.received;
            error_ = IMPORT_OK;
            result_ = Result::Done;
        } else if (s.state == IMPORT_RECEIVING) {
            if (phase_ == Phase::WaitBegin && s.received == 0) {
                phase_ = Phase::Read;
                since_ = now;
            } else if (phase_ == Phase::WaitData && s.received == offset_ + chunk_.size) {
                offset_ = s.received;
                phase_ = offset_ == Total() ? Phase::Commit : Phase::Read;
                since_ = now;
            }
        }
    }
    void Pump(const Io& io, uint32_t now) {
        using namespace WaveX::Protocol;
        if (!Busy())
            return;
        if (now - since_ >= 5000) {
            Abandon(io);
            error_ = IMPORT_TIMEOUT;
            return;
        }
        if (phase_ == Phase::Cancel) {
            auto cancel = request_;
            cancel.op = IMPORT_CANCEL;
            if (io.op(cancel)) {
                phase_ = Phase::WaitCancel;
                polled_ = now;
            }
        } else if (phase_ == Phase::Begin || phase_ == Phase::Commit) {
            request_.op = phase_ == Phase::Begin ? IMPORT_BEGIN : IMPORT_COMMIT;
            if (io.op(request_)) {
                admitted_ = true;
                phase_ = phase_ == Phase::Begin ? Phase::WaitBegin : Phase::WaitCommit;
                since_ = polled_ = now;
            }
        } else if (phase_ == Phase::Read) {
            chunk_ = {};
            chunk_.request_id = request_.request_id;
            chunk_.offset = offset_;
            chunk_.size =
                static_cast<uint16_t>(std::min<uint32_t>(IMPORT_CHUNK_BYTES, Total() - offset_));
            if (!io.read(offset_, chunk_.bytes, chunk_.size)) {
                Cancel(io, now);
                error_ = IMPORT_IO;
                return;
            }
            phase_ = Phase::Send;
            attempts_ = 0;
            since_ = now;
        } else if (phase_ == Phase::Send) {
            if (io.data(chunk_)) {
                ++attempts_;
                phase_ = Phase::WaitData;
                polled_ = now;
            }
        } else if (now - polled_ >= 500) {
            if (phase_ == Phase::WaitData && attempts_ < 5)
                phase_ = Phase::Send;  // offset-addressed writes are idempotent
            else {
                auto get = request_;
                get.op = IMPORT_GET;
                io.op(get);
            }
            polled_ = now;
        }
    }

   private:
    enum class Phase {
        Begin,
        WaitBegin,
        Read,
        Send,
        WaitData,
        Commit,
        WaitCommit,
        Cancel,
        WaitCancel
    };
    Op request_{};
    Data chunk_{};
    uint32_t offset_ = 0, since_ = 0, polled_ = 0;
    uint8_t error_ = 0, attempts_ = 0;
    bool admitted_ = false;
    Phase phase_ = Phase::Begin;
    Result result_ = Result::Idle;
};
}  // namespace wavex_usb
