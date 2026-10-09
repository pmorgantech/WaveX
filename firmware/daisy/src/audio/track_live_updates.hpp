#pragma once

#include "audio/preset.hpp"
#include "snapshot_mailbox.hpp"
#include "voice_manager.hpp"
#include <array>

namespace WaveX {
namespace AudioEngine {

// Main owns voice/extras state and publishes complete per-(Track, layer) values.
// The callback alone applies them to sounding voices. Coalescing is scoped to
// one (Track, layer): an edit to another Track, or to another stacked Voice of
// the same Preset, cannot replace an unconsumed update.
//
// A layer is the Preset ref a voice instance was admitted from (0-7). The
// mailbox storage is 16 x 8 x 3 snapshots, far too large for internal SRAM, so
// the owner places a Storage in SDRAM; only the dirty summary (one byte per
// Track, one bit per layer) lives here, so the callback still polls 16 bytes
// per block and touches a mailbox only after its bit is set.
class TrackLiveUpdates {
   public:
    static constexpr uint8_t kLayers = kMaxPresetRefs;
    using Mailbox = SnapshotMailbox<PreparedVoiceLiveParams>;
    struct Storage {
        Mailbox mailboxes[Mix::kNumTracks][kLayers];
    };

    // Detaches from any storage; Publish and ApplyTo do nothing until Init.
    void Reset() {
        storage_ = nullptr;
        for (auto& bits: dirty_)
            bits = 0;
    }

    void Init(Storage& storage) {
        storage_ = &storage;
        for (uint8_t track = 0; track < Mix::kNumTracks; ++track) {
            dirty_[track] = 0;
            for (uint8_t layer = 0; layer < kLayers; ++layer) {
                VoiceLiveParams initial;
                initial.track = track;
                initial.layer = layer;
                storage.mailboxes[track][layer].Init(PreparedVoiceLiveParams{initial});
            }
        }
    }

    // params.layer 0xFF publishes the same values to every layer.
    void Publish(const VoiceLiveParams& params) {
        if (!storage_ || params.track >= Mix::kNumTracks)
            return;
        if (params.layer == 0xFF) {
            for (uint8_t layer = 0; layer < kLayers; ++layer) {
                VoiceLiveParams each = params;
                each.layer = layer;
                PublishOne(each);
            }
        } else if (params.layer < kLayers) {
            PublishOne(params);
        }
    }

    void ApplyTo(VoiceManager& voices) {
        if (!storage_)
            return;
        for (uint8_t track = 0; track < Mix::kNumTracks; ++track) {
            if (!__atomic_load_n(&dirty_[track], __ATOMIC_RELAXED))
                continue;
            // Clear first: a publication racing this scan sets its bit again.
            uint8_t bits = __atomic_exchange_n(&dirty_[track], uint8_t{0}, __ATOMIC_ACQUIRE);
            for (uint8_t layer = 0; bits; ++layer, bits = static_cast<uint8_t>(bits >> 1)) {
                if (!(bits & 1u))
                    continue;
                auto& mailbox = storage_->mailboxes[track][layer];
                if (mailbox.AcquireLatest()) {
                    CALLBACK_DETAIL_SCOPE(LiveApply);
                    // This slot remains consumer-owned until this mailbox's next
                    // acquisition. Apply copies values and retains no references.
                    voices.ApplyLiveParams(mailbox.ConsumerValue());
                }
            }
        }
    }

   private:
    void PublishOne(const VoiceLiveParams& params) {
        storage_->mailboxes[params.track][params.layer].Publish(PreparedVoiceLiveParams{params});
        __atomic_fetch_or(
            &dirty_[params.track], static_cast<uint8_t>(1u << params.layer), __ATOMIC_RELEASE);
    }

    Storage* storage_ = nullptr;
    uint8_t dirty_[Mix::kNumTracks]{};
};

}  // namespace AudioEngine
}  // namespace WaveX
