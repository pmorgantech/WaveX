#pragma once

#include "spi_protocol/protocol.h"

namespace wavex_ui {

// UI-owned intent. The backend remains the owner of the Sample, Voice, Preset and
// Track. A load result cannot authorize replacing a different Track or session.
class SamplePlayIntent {
   public:
    enum class Phase { Idle, Confirm, Loading, Binding };
    Phase phase = Phase::Idle;
    WaveX::Protocol::TrackBindingMessage before{};
    uint32_t epoch = 0;
    uint16_t sample = 0;

    void Reset() { phase = Phase::Idle; }
    bool Active() const { return phase != Phase::Idle; }
    bool Busy() const { return phase == Phase::Loading || phase == Phase::Binding; }
    bool Begin(const WaveX::Protocol::TrackBindingMessage& binding, uint32_t session) {
        using namespace WaveX::Protocol;
        if (Active() || !session || binding.track >= 16 || binding.state == TRACK_BINDING_LOADING)
            return false;
        before = binding;
        epoch = session;
        sample = 0;
        phase = binding.state == TRACK_BINDING_EMPTY ? Phase::Loading : Phase::Confirm;
        return true;
    }
    bool SameTarget(uint8_t track,
                    uint32_t session,
                    const WaveX::Protocol::TrackBindingMessage& binding) const {
        return Active() && track == before.track && session == epoch &&
               binding.track == before.track && binding.state == before.state &&
               binding.sample_id == before.sample_id && binding.preset_id == before.preset_id &&
               binding.preset_revision == before.preset_revision &&
               binding.voice_id == before.voice_id;
    }
    bool Confirm(uint8_t track,
                 uint32_t session,
                 const WaveX::Protocol::TrackBindingMessage& binding) {
        if (phase != Phase::Confirm || !SameTarget(track, session, binding))
            return false;
        phase = Phase::Loading;
        return true;
    }
    bool Loaded(uint16_t id,
                uint8_t track,
                uint32_t session,
                const WaveX::Protocol::TrackBindingMessage& binding) {
        if (!id || phase != Phase::Loading || !SameTarget(track, session, binding))
            return false;
        sample = id;
        phase = Phase::Binding;
        return true;
    }
    bool Ready(const WaveX::Protocol::TrackBindingMessage& binding) const {
        return phase == Phase::Binding && binding.track == before.track &&
               binding.state == WaveX::Protocol::TRACK_BINDING_SAMPLE &&
               binding.sample_id == sample && binding.voice_id && binding.preset_id;
    }
};

}  // namespace wavex_ui
