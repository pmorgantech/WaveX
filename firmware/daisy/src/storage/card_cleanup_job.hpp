#pragma once
#include "ff.h"
#include "spi_protocol/protocol.h"

#include <cstddef>
#include <cstdint>

namespace WaveX::Storage {
// Clean up card: a confirmed sweep of what interrupted saves leave where the
// mount-time pass (save_recovery.hpp) does not look.
//  - Save temporaries anywhere on the card: request temps "<x>-<8 hex>.tmp",
//    Voice snapshot "<x>.wxv.tmp" and USB import ".usb-<8 hex>.part"; the
//    recorder's "<8 hex>.tmp" / ".met" and the SD probe's "wx<6 hex>.tmp" only
//    where those writers put them (recordings, edits, the card root).
//  - Partial WAVs, only in the folders WaveX writes WAVs into (samples,
//    recordings, edits, a Bank's banks/<name>/ and banks/<name>/samples/): no
//    RIFF/WAVE header, or a data chunk longer than the file holds. A deleted
//    WAV's ".wxs" sidecar goes with it.
// "<x>.old" backups are left alone: mount recovery decides which file each is.
// SCAN walks the card one entry per Pump() and, when it finds anything, arms a
// one-use token for 60 s; CONFIRM walks again with the same rules and deletes.
// The caller admits a request only while no other storage job runs, and every
// other job is refused while a walk runs (Owner::kCardCleanup). A card change
// fails the walk and disarms the token.
class CardCleanupJob {
   public:
    using Request = Protocol::CardCleanupOpMessage;
    using Reply = Protocol::CardCleanupStateMessage;
    static constexpr uint8_t kMaxDepth = 8;  // folders deeper than this are not walked
    static constexpr uint32_t kTokenMs = 60000u;

    const Reply& State() const { return state_; }
    bool Busy() const {
        return state_.state == Protocol::CLEANUP_SCANNING ||
               state_.state == Protocol::CLEANUP_CLEANING;
    }
    bool Dirty() const { return dirty_; }
    void Sent() { dirty_ = false; }
    void Handle(
        const Request& request, uint32_t now, uint32_t media, bool mounted, bool storage_busy);
    void Pump(uint32_t now, uint32_t media, bool mounted);

   private:
    void Start(bool clean);
    void Step();
    void Entry(const char* name, uint32_t size);
    bool Partial();
    bool Join(const char* name);
    void Finish(uint8_t error);
    void CloseAll();
    static bool WavFolder(const char* path);
    static bool RecorderFolder(const char* path);

    Reply state_{};
    DIR dirs_[kMaxDepth]{};
    FIL file_{};                  // AXI SRAM: SDMMC DMA fills its sector window, never the stack
    uint16_t ends_[kMaxDepth]{};  // path_ length of each open folder
    uint8_t wav_[kMaxDepth]{};    // bit 0: WAV folder, bit 1: recorder folder
    char path_[264]{};
    uint8_t depth_ = 0;
    bool started_ = false, clean_ = false, dirty_ = false;
    uint32_t active_ = 0, armed_at_ = 0, media_ = 0;  // active_: the running SCAN / CONFIRM
};
}  // namespace WaveX::Storage
