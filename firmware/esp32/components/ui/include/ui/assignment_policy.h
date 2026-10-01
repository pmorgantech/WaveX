#pragma once
#include "spi_protocol/protocol.h"

#include <cstdio>
#include <cstring>

namespace wavex_ui {
// UI-owned consent for one selected Pool sample and one displayed Track binding.
// Missing/stale readback is Unknown, never an empty Track. Names are part of the
// wire binding identity; this policy does not invent a backend Instrument ID.
class AssignmentPolicy {
   public:
    enum class Decision { Unknown, Loading, Confirm, Ready };
    void Cancel() { shown_ = false; }
    void Present(uint8_t track, uint16_t sample, const WaveX::Protocol::TrackBindingMessage* b) {
        shown_ = b && b->track == track;
        track_ = track;
        sample_ = sample;
        if (shown_)
            binding_ = *b;
    }
    bool Matches(uint8_t track,
                 uint16_t sample,
                 const WaveX::Protocol::TrackBindingMessage* b) const {
        return shown_ && b && track == track_ && sample == sample_ && b->track == track &&
               b->state == binding_.state && b->sample_id == binding_.sample_id &&
               std::strncmp(b->name, binding_.name, sizeof(b->name)) == 0;
    }
    Decision Decide(uint8_t track, uint16_t sample, const WaveX::Protocol::TrackBindingMessage* b) {
        using namespace WaveX::Protocol;
        if (!b || b->track != track) {
            Cancel();
            return Decision::Unknown;
        }
        if (b->state == TRACK_BINDING_LOADING) {
            Cancel();
            return Decision::Loading;
        }
        if (b->state == TRACK_BINDING_EMPTY ||
            (sample && b->state == TRACK_BINDING_SAMPLE && b->sample_id == sample))
            return Decision::Ready;
        if (b->state != TRACK_BINDING_PATCH && b->state != TRACK_BINDING_SAMPLE) {
            Cancel();
            return Decision::Unknown;
        }
        if (Matches(track, sample, b))
            return Decision::Ready;
        Present(track, sample, b);
        return Decision::Confirm;
    }
    static void Describe(const WaveX::Protocol::TrackBindingMessage& b,
                         const WaveX::Protocol::SampleMetadata* sample,
                         char* out,
                         size_t cap) {
        using namespace WaveX::Protocol;
        if (b.state == TRACK_BINDING_PATCH || b.state == TRACK_BINDING_LOADING)
            std::snprintf(out, cap, "Instrument %.23s", b.name[0] ? b.name : "(unnamed)");
        else if (b.state == TRACK_BINDING_SAMPLE)
            std::snprintf(
                out, cap, "sample %.32s", sample && sample->name[0] ? sample->name : "(unnamed)");
        else
            std::snprintf(out, cap, "empty Track");
    }

   private:
    WaveX::Protocol::TrackBindingMessage binding_;
    uint16_t sample_ = 0;
    uint8_t track_ = 0;
    bool shown_ = false;
};
}  // namespace wavex_ui
