#include "usb_import_job.hpp"

#include "card_space.hpp"
#include "fatfs_wav_reader.hpp"
#include "wav/import_policy.hpp"
#include <cstdio>
#include <cstring>

namespace WaveX::Storage {
using namespace Protocol;
void UsbImportJob::Reply(uint32_t request) {
    reply_ = status_;
    reply_.request_id = request;
    reply_pending_ = true;
}
void UsbImportJob::Finish(uint8_t error) {
    if (open_ && f_close(&file_) != FR_OK)
        error = IMPORT_IO;
    open_ = false;
    if (owned_ && f_unlink(temporary_) != FR_OK)
        error = IMPORT_IO;
    owned_ = false;
    phase_ = Phase::Idle;
    status_.state = error ? IMPORT_FAILED : IMPORT_DONE;
    status_.error = error;
    Reply(status_.transfer_id);
}
void UsbImportJob::Request(const ImportOpMessage& m, uint32_t now, bool busy) {
    if (!IsValidImportOp(m))
        return;
    Reply(m.request_id);
    if (m.op == IMPORT_GET)
        return;
    if (m.request_id == status_.transfer_id) {
        if (!Busy())
            return;  // idempotent terminal BEGIN/COMMIT/CANCEL
        if (m.op == IMPORT_CANCEL)
            Finish(IMPORT_CANCELLED);
        else if (m.op == IMPORT_COMMIT && phase_ == Phase::Receive) {
            if (status_.received == status_.total_bytes) {
                last_activity_ = now;
                phase_ = Phase::Close;
            } else {
                reply_.error = IMPORT_BAD_OFFSET;
            }
        }
        return;
    }
    if (m.op != IMPORT_BEGIN) {
        reply_.error = IMPORT_NOT_READY;
        return;
    }
    if (Busy() || busy) {
        reply_.error = IMPORT_BUSY;
        return;
    }
    status_ = {};
    status_.transfer_id = m.request_id;
    status_.total_bytes = m.total_bytes;
    status_.state = IMPORT_RECEIVING;
    std::snprintf(destination_, sizeof(destination_), "0:/wavex/imports/%s", m.name);
    std::snprintf(temporary_,
                  sizeof(temporary_),
                  "0:/wavex/imports/.usb-%08lx.part",
                  static_cast<unsigned long>(m.request_id));
    last_activity_ = now;
    phase_ = Phase::Prepare;
    // No Receiving reply until file admission has actually succeeded.
    reply_pending_ = false;
}
void UsbImportJob::Data(const ImportDataMessage& m, uint32_t now) {
    if (!IsValidImportData(m))
        return;
    Reply(m.request_id);
    if (m.request_id != status_.transfer_id || !Busy()) {
        reply_.error = IMPORT_NOT_READY;
        return;
    }
    if (m.offset < status_.received && m.size <= status_.received - m.offset)
        return;  // acknowledged chunk retry; never write twice
    if (phase_ != Phase::Receive)
        return;
    if (m.offset != status_.received || m.size > status_.total_bytes - status_.received) {
        reply_.error = IMPORT_BAD_OFFSET;
        return;
    }
    std::memcpy(block_, m.bytes, m.size);
    pending_bytes_ = m.size;
    last_activity_ = now;
    phase_ = Phase::Write;
    reply_pending_ = false;
}
void UsbImportJob::Pump(uint32_t now) {
    if (!Busy())
        return;
    if (now - last_activity_ >= 10000) {
        Finish(IMPORT_TIMEOUT);
        return;
    }
    switch (phase_) {
        case Phase::Prepare: {
            const auto space = CheckSaveSpace(status_.total_bytes);
            if (space != SaveSpace::Ready) {
                Finish(space == SaveSpace::Full ? IMPORT_NO_SPACE : IMPORT_IO);
                break;
            }
            auto r = f_mkdir("0:/wavex");
            if (r == FR_OK || r == FR_EXIST)
                r = f_mkdir("0:/wavex/imports");
            if (r != FR_OK && r != FR_EXIST) {
                Finish(IMPORT_IO);
                break;
            }
            FILINFO info{};
            r = f_stat(destination_, &info);
            if (r != FR_NO_FILE) {
                Finish(r == FR_OK ? IMPORT_EXISTS : IMPORT_IO);
                break;
            }
            r = f_open(&file_, temporary_, FA_WRITE | FA_CREATE_NEW);
            if (r != FR_OK) {
                Finish(r == FR_EXIST ? IMPORT_EXISTS : IMPORT_IO);
                break;
            }
            open_ = owned_ = true;
            phase_ = Phase::Receive;
            Reply(status_.transfer_id);
            break;
        }
        case Phase::Write: {
            UINT written = 0;
            if (f_write(&file_, block_, pending_bytes_, &written) != FR_OK ||
                written != pending_bytes_) {
                Finish(IMPORT_IO);
                break;
            }
            status_.received += pending_bytes_;
            phase_ = Phase::Receive;
            Reply(status_.transfer_id);
            break;
        }
        case Phase::Close:
            if (f_close(&file_) != FR_OK) {
                open_ = false;
                Finish(IMPORT_IO);
                break;
            }
            open_ = false;
            phase_ = Phase::Verify;
            break;
        case Phase::Verify: {
            if (f_open(&file_, temporary_, FA_READ) != FR_OK) {
                Finish(IMPORT_IO);
                break;
            }
            open_ = true;
            Wav::WavInfo wav;
            FatFsWavReader reader(file_);
            const bool valid = f_size(&file_) == status_.total_bytes &&
                               Wav::ParseWavHeader(reader, wav) == Wav::ParseResult::Ok &&
                               Wav::IsImportable(wav, status_.total_bytes);
            const bool closed = f_close(&file_) == FR_OK;
            open_ = false;
            if (!valid || !closed) {
                Finish(closed ? IMPORT_BAD_FILE : IMPORT_IO);
                break;
            }
            phase_ = Phase::Publish;
            break;
        }
        case Phase::Publish:
            // FatFs rename refuses existing destinations; never truncate/replace.
            if (const auto r = f_rename(temporary_, destination_); r != FR_OK) {
                Finish(r == FR_EXIST ? IMPORT_EXISTS : IMPORT_IO);
            } else {
                owned_ = false;
                Finish(IMPORT_OK);
            }
            break;
        default:
            break;
    }
}
}  // namespace WaveX::Storage
