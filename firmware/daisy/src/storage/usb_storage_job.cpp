#include "usb_storage_job.hpp"

#include "card_space.hpp"
#include "fatfs_wav_reader.hpp"
#include "usb_copy_io.hpp"
#include "wav/wav_header_parser.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
namespace WaveX::Storage {
using namespace Protocol;
namespace {
bool ValidWav(FIL& file) {
    Wav::WavInfo wav;
    FatFsWavReader reader(file);
    return f_size(&file) <= USB_STORAGE_MAX_BYTES &&
           Wav::ParseWavHeader(reader, wav) == Wav::ParseResult::Ok && wav.audio_format == 1 &&
           wav.bits_per_sample == 16 && (wav.num_channels == 1 || wav.num_channels == 2) &&
           wav.sample_rate && wav.data_size && wav.data_offset <= f_size(&file) &&
           wav.data_size <= f_size(&file) - wav.data_offset &&
           wav.data_size % (2u * wav.num_channels) == 0;
}
}  // namespace
void UsbStorageJob::Respond(uint32_t id) {
    reply_ = state_;
    reply_.request_id = id;
    reply_pending_ = true;
}
void UsbStorageJob::Finish(uint8_t error) {
    if (source_open_ && f_close(&source_) != FR_OK)
        error = USB_STORAGE_IO;
    if (target_open_ && f_close(&destination_) != FR_OK)
        error = USB_STORAGE_IO;
    if (dir_open_ && f_closedir(&directory_) != FR_OK)
        error = USB_STORAGE_IO;
    source_open_ = target_open_ = dir_open_ = false;
    if (owned_ && f_unlink(temporary_) != FR_OK)
        error = USB_STORAGE_IO;
    owned_ = false;
    phase_ = Phase::Idle;
    state_.error = error;
    state_.state = error                               ? USB_STORAGE_FAILED
                   : request_.op == USB_STORAGE_BROWSE ? USB_STORAGE_READY
                                                       : USB_STORAGE_DONE;
    Respond(state_.operation_id);
}
void UsbStorageJob::DestinationLost() {
    if (!Busy())
        return;
    // The old volume has already been unmounted. Its FIL is invalid; never
    // unlink an identically named file on a newly inserted card.
    target_open_ = owned_ = false;
    if (CanPlayResident()) {
        cancel_ = true;
        if (!terminal_error_)
            terminal_error_ = USB_STORAGE_NOT_READY;
    } else
        Finish(USB_STORAGE_NOT_READY);
}
void UsbStorageJob::Media(bool ready, uint32_t generation) {
    ready_ = ready;
    generation_ = generation;
    if (Busy() && phase_ != Phase::Wait && (!ready || state_.media != generation)) {
        if (CanPlayResident()) {
            cancel_ = true;
            if (!terminal_error_)
                terminal_error_ = USB_STORAGE_STALE;
        } else
            Finish(USB_STORAGE_STALE);
    }
}
void UsbStorageJob::Request(
    const UsbStorageOpMessage& m, uint32_t now, bool available, bool idle, bool destination_ready) {
    if (!IsValidUsbStorageOp(m))
        return;
    Respond(m.request_id);
    if (m.op == USB_STORAGE_GET)
        return;
    if (m.op == USB_STORAGE_CANCEL) {
        if (m.target_id == state_.operation_id && Busy()) {
            if (CanPlayResident()) {
                cancel_ = true;
                if (!terminal_error_)
                    terminal_error_ = USB_STORAGE_CANCELLED;
            } else
                Finish(USB_STORAGE_CANCELLED);
            Respond(m.request_id);
        } else if (m.target_id != state_.operation_id)
            reply_.error = USB_STORAGE_STALE;
        return;
    }
    if (m.request_id == state_.operation_id)
        return;  // no mutation replay
    if (m.op == USB_STORAGE_COPY && !destination_ready) {
        reply_.error = USB_STORAGE_NOT_READY;
        return;
    }
    if (Busy() || !available || !idle) {
        reply_.error = Busy() || !available ? USB_STORAGE_BUSY : USB_STORAGE_STOP_FIRST;
        return;
    }
    cancel_ = false;
    terminal_error_ = USB_STORAGE_OK;
    request_ = m;
    state_ = {};
    state_.operation_id = m.request_id;
    state_.page = m.page;
    std::strcpy(state_.path, m.path);
    state_.state = USB_STORAGE_WAITING;
    phase_ = Phase::Wait;
    started_ = now;
    skipped_ = 0;
    Respond(m.request_id);
}
void UsbStorageJob::Pump(uint32_t now, bool idle_lease) {
    if (!Busy() || (NeedsIdle() && !idle_lease))
        return;
    if (phase_ == Phase::Wait) {
        if (now - started_ >= 10000) {
            Finish(USB_STORAGE_TIMEOUT);
            return;
        }
        if (!ready_)
            return;
        if (request_.media && request_.media != generation_) {
            Finish(USB_STORAGE_STALE);
            return;
        }
        state_.media = generation_;
        phase_ = request_.op == USB_STORAGE_BROWSE ? Phase::OpenDirectory : Phase::OpenSource;
        state_.state =
            request_.op == USB_STORAGE_BROWSE ? USB_STORAGE_SCANNING : USB_STORAGE_PREPARING;
        Respond(state_.operation_id);
        return;
    }
    switch (phase_) {
        case Phase::OpenDirectory:
            if (f_opendir(&directory_, request_.path) != FR_OK) {
                Finish(USB_STORAGE_IO);
                break;
            }
            dir_open_ = true;
            phase_ = Phase::Scan;
            break;
        case Phase::Scan: {
            FILINFO info{};
#if defined(FF_USE_LFN) && FF_USE_LFN
            char lfn[256]{};
            info.lfname = lfn;
            info.lfsize = sizeof(lfn);
#endif
            if (f_readdir(&directory_, &info) != FR_OK) {
                Finish(USB_STORAGE_IO);
                break;
            }
            if (!info.fname[0]) {
                Finish(USB_STORAGE_OK);
                break;
            }
            const char* name = info.fname;
#if defined(FF_USE_LFN) && FF_USE_LFN
            if (lfn[0])
                name = lfn;
#endif
            const bool folder = info.fattrib & AM_DIR;
            if (!UsbStorageName(name, 64, !folder))
                break;
            if (skipped_++ < uint32_t{state_.page} * USB_STORAGE_ENTRIES)
                break;
            if (state_.count == USB_STORAGE_ENTRIES) {
                state_.more = 1;
                Finish(USB_STORAGE_OK);
                break;
            }
            auto& e = state_.entries[state_.count++];
            std::strcpy(e.name, name);
            e.directory = folder;
            break;
        }
        case Phase::OpenSource: {
            const char* name = std::strrchr(request_.path, '/') + 1;
            if (!UsbStorageName(name, 64, true)) {
                Finish(USB_STORAGE_BAD_FILE);
                break;
            }
            if (f_open(&source_, request_.path, FA_READ) != FR_OK) {
                Finish(USB_STORAGE_IO);
                break;
            }
            source_open_ = true;
            if (!ValidWav(source_) || f_lseek(&source_, 0) != FR_OK) {
                Finish(USB_STORAGE_BAD_FILE);
                break;
            }
            state_.total = f_size(&source_);
            std::snprintf(target_, sizeof(target_), "0:/wavex/imports/%s", name);
            std::snprintf(temporary_,
                          sizeof(temporary_),
                          "0:/wavex/imports/.usb-%08lx.part",
                          static_cast<unsigned long>(state_.operation_id));
            phase_ = Phase::Prepare;
            break;
        }
        case Phase::Prepare: {
            const auto space = CheckSaveSpace(state_.total);
            if (space != SaveSpace::Ready) {
                Finish(space == SaveSpace::Full ? USB_STORAGE_NO_SPACE : USB_STORAGE_IO);
                break;
            }
            auto result = f_mkdir("0:/wavex");
            if (result == FR_OK || result == FR_EXIST)
                result = f_mkdir("0:/wavex/imports");
            if (result != FR_OK && result != FR_EXIST) {
                Finish(USB_STORAGE_IO);
                break;
            }
            FILINFO info{};
            result = f_stat(target_, &info);
            if (result != FR_NO_FILE) {
                Finish(result == FR_OK ? USB_STORAGE_EXISTS : USB_STORAGE_IO);
                break;
            }
            result = f_open(&destination_, temporary_, FA_WRITE | FA_CREATE_NEW);
            if (result != FR_OK) {
                Finish(result == FR_EXIST ? USB_STORAGE_EXISTS : USB_STORAGE_IO);
                break;
            }
            target_open_ = owned_ = true;
            if (!UsbCopyIo::Prepare(source_, destination_, state_.total)) {
                Finish(USB_STORAGE_IO);
                break;
            }
            const auto a = f_close(&source_), b = f_close(&destination_);
            source_open_ = target_open_ = false;
            if (a != FR_OK || b != FR_OK) {
                Finish(USB_STORAGE_IO);
                break;
            }
            phase_ = Phase::Copy;
            state_.state = USB_STORAGE_COPYING;
            Respond(state_.operation_id);
            break;
        }
        case Phase::Copy: {
            auto copied = state_.copied;
            const auto result = UsbCopyIo::Poll(now, cancel_, copied);
            state_.copied = copied;
            if (result == UsbCopyIo::Result::Busy)
                break;
            if (result == UsbCopyIo::Result::Error)
                terminal_error_ = USB_STORAGE_RESTART_REQUIRED;
            if (result == UsbCopyIo::Result::Cancelled && !terminal_error_)
                terminal_error_ = USB_STORAGE_CANCELLED;
            if (UsbCopyIo::DestinationFailed())
                owned_ = false;  // Controller reset: leave orphan on the old card.
            phase_ = Phase::AwaitIdle;
            state_.state = USB_STORAGE_FINALIZING;
            Respond(state_.operation_id);
            break;
        }
        case Phase::AwaitIdle:
            if (terminal_error_)
                Finish(terminal_error_);
            else
                phase_ = Phase::Verify;
            break;
        case Phase::Verify: {
            if (f_open(&destination_, temporary_, FA_READ) != FR_OK) {
                Finish(USB_STORAGE_IO);
                break;
            }
            target_open_ = true;
            const bool valid = f_size(&destination_) == state_.total && ValidWav(destination_);
            const auto closed = f_close(&destination_);
            target_open_ = false;
            if (!valid || closed != FR_OK) {
                Finish(closed == FR_OK ? USB_STORAGE_BAD_FILE : USB_STORAGE_IO);
                break;
            }
            phase_ = Phase::Publish;
            break;
        }
        case Phase::Publish: {
            const auto result = f_rename(temporary_, target_);
            if (result != FR_OK)
                Finish(result == FR_EXIST ? USB_STORAGE_EXISTS : USB_STORAGE_IO);
            else {
                owned_ = false;
                Finish(USB_STORAGE_OK);
            }
            break;
        }
        default:
            break;
    }
}
}  // namespace WaveX::Storage
