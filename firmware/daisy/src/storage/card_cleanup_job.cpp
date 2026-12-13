#include "card_cleanup_job.hpp"

#include <strings.h>

#include "temp_names.hpp"
#include <cstdio>
#include <cstring>

namespace WaveX::Storage {
namespace {
constexpr char kRoot[] = "0:/";
bool Dot(const char* name) {
    return name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2]));
}
bool EndsWithNoCase(const char* s, const char* suffix) {
    const size_t n = std::strlen(s), m = std::strlen(suffix);
    return n >= m && strcasecmp(s + n - m, suffix) == 0;
}
uint32_t Le32(const uint8_t* p) {
    return p[0] | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
}  // namespace

void CardCleanupJob::Handle(
    const Request& request, uint32_t now, uint32_t media, bool mounted, bool storage_busy) {
    using namespace Protocol;
    if (!IsValidCardCleanupOp(request))
        return;
    state_.request_id = request.request_id;
    state_.mounted = mounted;
    dirty_ = true;
    if (request.op == CLEANUP_GET || request.request_id == state_.completed_request_id)
        return;
    if (request.op == CLEANUP_CANCEL) {  // also stops a walk: each delete stands alone
        CloseAll();
        state_.token = 0;
        state_.state = CLEANUP_IDLE;
        state_.error = CARD_OK;
        return;
    }
    if (Busy())
        return;
    const bool confirmed = request.op == CLEANUP_SCAN ||
                           (state_.state == CLEANUP_CONFIRMATION && request.token == state_.token &&
                            media == media_ && now - armed_at_ < kTokenMs);
    state_.token = 0;
    if (!confirmed || !mounted || storage_busy) {
        state_.completed_request_id = request.request_id;
        state_.state = CLEANUP_FAILED;
        state_.error = !confirmed ? CARD_BAD_CONFIRMATION : !mounted ? CARD_NOT_READY : CARD_BUSY;
        return;
    }
    media_ = media;
    active_ = request.request_id;
    Start(request.op == CLEANUP_CONFIRM);
}
void CardCleanupJob::Start(bool clean) {
    CloseAll();
    clean_ = clean;
    started_ = false;
    state_.state = clean ? Protocol::CLEANUP_CLEANING : Protocol::CLEANUP_SCANNING;
    state_.error = Protocol::CARD_OK;
    state_.temporaries = state_.partial_wavs = state_.deleted = state_.failed = 0;
    state_.bytes = 0;
}
void CardCleanupJob::Pump(uint32_t now, uint32_t media, bool mounted) {
    if (!Busy())
        return;
    if (!mounted || media != media_) {
        Finish(Protocol::CARD_NOT_READY);
        state_.mounted = mounted;
        return;
    }
    Step();
    if (Busy() || state_.state != Protocol::CLEANUP_DONE || clean_)
        return;
    // A scan that found something waits for the user; one that found nothing is done.
    if (state_.temporaries || state_.partial_wavs) {
        state_.state = Protocol::CLEANUP_CONFIRMATION;
        state_.token = state_.completed_request_id;
        armed_at_ = now;
    }
}
void CardCleanupJob::CloseAll() {
    while (depth_)
        f_closedir(&dirs_[--depth_]);
}
void CardCleanupJob::Finish(uint8_t error) {
    CloseAll();
    state_.completed_request_id = active_;
    state_.state = error ? Protocol::CLEANUP_FAILED : Protocol::CLEANUP_DONE;
    state_.error = error;
    state_.token = 0;
    dirty_ = true;
}
bool CardCleanupJob::WavFolder(const char* path) {
    if (!strcasecmp(path, "0:/wavex/samples") || !strcasecmp(path, "0:/wavex/recordings") ||
        !strcasecmp(path, "0:/wavex/edits"))
        return true;
    constexpr char kBanks[] = "0:/wavex/banks/";
    if (strncasecmp(path, kBanks, sizeof(kBanks) - 1) != 0)
        return false;
    const char* bank = path + sizeof(kBanks) - 1;
    const char* slash = std::strchr(bank, '/');
    return *bank && (!slash || (slash > bank && !strcasecmp(slash, "/samples")));
}
bool CardCleanupJob::RecorderFolder(const char* path) {
    return !strcasecmp(path, "0:") || !strcasecmp(path, "0:/wavex/recordings") ||
           !strcasecmp(path, "0:/wavex/edits");
}
bool CardCleanupJob::Join(const char* name) {
    const size_t end = ends_[depth_ - 1];
    const int n = std::snprintf(path_ + end, sizeof(path_) - end, "/%s", name);
    return n > 0 && end + static_cast<size_t>(n) < sizeof(path_);
}
void CardCleanupJob::Step() {
    if (!started_) {
        started_ = true;
        if (f_opendir(&dirs_[0], kRoot) != FR_OK) {
            Finish(Protocol::CARD_IO);
            return;
        }
        std::strcpy(path_, "0:");
        ends_[0] = 2;
        wav_[0] = 2;  // the SD probe writes at the root
        depth_ = 1;
        return;
    }
    if (!depth_) {
        Finish(Protocol::CARD_OK);
        return;
    }
    path_[ends_[depth_ - 1]] = '\0';
    FILINFO info{};
    const auto read = f_readdir(&dirs_[depth_ - 1], &info);
    if (read != FR_OK || !info.fname[0]) {
        if (read != FR_OK)
            ++state_.failed;
        f_closedir(&dirs_[--depth_]);
        if (!depth_)
            Finish(Protocol::CARD_OK);
        return;
    }
    if (Dot(info.fname))
        return;
    // Only mount recovery can decide whether a Project Save committed.
    if (!(info.fattrib & AM_DIR) && info.fname[0] == '.' && TempNames::RequestTemp(info.fname) &&
        strcasecmp(path_, "0:/wavex/projects") == 0)
        return;
    if (!Join(info.fname))
        return;  // a path this long is nothing WaveX wrote; like kMaxDepth, not walked
    if (!(info.fattrib & AM_DIR)) {
        Entry(info.fname, info.fsize);
        return;
    }
    if ((info.fattrib & AM_SYS) || depth_ == kMaxDepth)
        return;
    if (f_opendir(&dirs_[depth_], path_) != FR_OK) {
        ++state_.failed;
        return;
    }
    ends_[depth_] = static_cast<uint16_t>(std::strlen(path_));
    wav_[depth_] = (WavFolder(path_) ? 1 : 0) | (RecorderFolder(path_) ? 2 : 0);
    ++depth_;
}
void CardCleanupJob::Entry(const char* name, uint32_t size) {
    using namespace TempNames;
    const uint8_t folder = wav_[depth_ - 1];
    const bool temp = RequestTemp(name) || VoiceTemp(name) || ImportTemp(name) ||
                      ((folder & 2) && RecorderTemp(name));
    // "._<x>.wav" is the metadata file macOS writes beside a copied WAV, not a WAV.
    const bool wav = !temp && (folder & 1) && std::strncmp(name, "._", 2) != 0 &&
                     EndsWithNoCase(name, ".wav") && Partial();
    if (!temp && !wav)
        return;
    if (temp)
        ++state_.temporaries;
    else
        ++state_.partial_wavs;
    state_.bytes = state_.bytes > UINT32_MAX - size ? UINT32_MAX : state_.bytes + size;
    if (!clean_)
        return;
    if (f_unlink(path_) != FR_OK) {
        ++state_.failed;
        return;
    }
    ++state_.deleted;
    const size_t n = std::strlen(path_);
    if (wav && n + 4 < sizeof(path_)) {
        std::strcpy(path_ + n, ".wxs");
        f_unlink(path_);  // its sidecar, if it has one
    }
}
// RIFF/WAVE, then the chunks up to "data": partial when the header is not there
// or the data chunk claims more bytes than follow it. A file the walk cannot
// read counts as failed and stays.
bool CardCleanupJob::Partial() {
    auto& file = file_;
    if (f_open(&file, path_, FA_READ) != FR_OK) {
        ++state_.failed;
        return false;
    }
    const uint32_t size = f_size(&file);
    uint8_t header[12]{};
    UINT got = 0;
    bool partial = true, known = true;
    if (f_read(&file, header, sizeof(header), &got) != FR_OK) {
        known = false;
    } else if (got == sizeof(header) && !std::memcmp(header, "RIFF", 4) &&
               !std::memcmp(header + 8, "WAVE", 4)) {
        uint32_t offset = 12;
        known = false;  // a header with more chunks than this is left alone
        for (unsigned chunk = 0; chunk < 32; ++chunk) {
            if (size - offset < 8) {
                known = true;  // the file ends before any data chunk
                break;
            }
            uint8_t head[8]{};
            if (f_lseek(&file, offset) != FR_OK || f_read(&file, head, 8, &got) != FR_OK ||
                got != 8)
                break;
            const uint32_t length = Le32(head + 4);
            if (!std::memcmp(head, "data", 4)) {
                partial = length > size - offset - 8;
                known = true;
                break;
            }
            const uint64_t next = uint64_t(offset) + 8u + length + (length & 1u);
            if (next > size) {
                known = true;  // a chunk runs off the end: cut before its data
                break;
            }
            offset = static_cast<uint32_t>(next);
        }
    }
    f_close(&file);
    if (!known) {
        ++state_.failed;
        return false;
    }
    return partial;
}
}  // namespace WaveX::Storage
