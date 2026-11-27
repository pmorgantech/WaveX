#pragma once

#include <cstdint>

namespace WaveX {
namespace Cv {

// Defers the CV calibration table's SD save out of the MSG_CV_CAL_SET
// handler. The handler applies the values and replies at once; the main
// loop saves once the request has settled and no storage job owns the card,
// then reports the outcome. Repeated requests before the save coalesce into
// one write of the then-current table (it is always written whole).
// Main-loop only.
class CvCalSaveSchedule {
   public:
    static constexpr uint32_t kSettleMs = 250;

    void Request(uint8_t group, uint32_t now_ms) {
        pending_ = true;
        group_ = group;
        requested_ms_ = now_ms;
    }
    bool Pending() const { return pending_; }
    // Elapsed-time test, so it holds across the millisecond tick's wrap.
    bool Due(uint32_t now_ms, bool storage_busy) const {
        return pending_ && !storage_busy && now_ms - requested_ms_ >= kSettleMs;
    }
    // Clears the request; returns the group whose reply carries the outcome.
    uint8_t Take() {
        pending_ = false;
        return group_;
    }

   private:
    bool pending_ = false;
    uint8_t group_ = 0;
    uint32_t requested_ms_ = 0;
};

}  // namespace Cv
}  // namespace WaveX
