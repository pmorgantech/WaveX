#pragma once
#include "spi_protocol/protocol.h"
namespace wavex_ui {
class VoiceTagsModel {
   public:
    void Reset(uint8_t voice, uint32_t voice_id) {
        *this = {};
        state_.voice = voice;
        state_.voice_id = voice_id;
    }
    void Expect(uint32_t id) { expected_ = id; }
    bool Accept(const WaveX::Protocol::VoiceZoneSyncMessage& state) {
        if (!expected_ || state.request_id != expected_ || state.voice != state_.voice ||
            state.voice_id != state_.voice_id || !state.revision || state.loaded > 1 ||
            state.busy > 1)
            return false;
        const bool complete = pending_ && state.completed_request_id == pending_;
        const bool replaced = valid_ && state.revision != state_.revision;
        expected_ = 0;
        state_ = state;
        valid_ = true;
        if (complete)
            pending_ = 0;
        if (!dirty_ || complete || replaced)
            Revert();
        return true;
    }
    bool Ready() const { return valid_ && state_.loaded && !state_.busy && !pending_; }
    bool Pending() const { return pending_ != 0; }
    bool Dirty() const { return dirty_; }
    uint8_t Draft() const { return draft_; }
    const auto& State() const { return state_; }
    void Revert() {
        draft_ = state_.tags;
        dirty_ = false;
    }
    void Toggle(uint8_t tag) {
        if (!Ready() || tag >= 8)
            return;
        draft_ ^= WaveX::VoiceTags::Mask(tag);
        dirty_ = draft_ != state_.tags;
    }
    WaveX::Protocol::VoiceOpMessage Request(uint32_t id) const {
        WaveX::Protocol::VoiceOpMessage request(
            id, state_.voice, WaveX::Protocol::VOICE_OP_SET_TAGS, "");
        request.tags = draft_;
        request.voice_id = state_.voice_id;
        request.revision = state_.revision;
        return request;
    }
    void Sent(uint32_t id) { pending_ = id; }

   private:
    WaveX::Protocol::VoiceZoneSyncMessage state_;
    uint32_t expected_ = 0, pending_ = 0;
    uint8_t draft_ = 0;
    bool valid_ = false, dirty_ = false;
};
}  // namespace wavex_ui
