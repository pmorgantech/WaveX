#pragma once
#include "spi_protocol/protocol.h"

#include <array>
#include <cstdint>

namespace wavex_ui {
// UI-owned ordered selection/delivery only. Confirmed maps remain backend-owned.
// One mutation at a time; no replay after timeout, failure or replacement.
class MapAssignmentModel {
   public:
    enum class State { Selecting, Applying, Done, Failed, Stopped };
    bool Toggle(uint16_t sample) {
        if (!sample || state_ != State::Selecting)
            return false;
        for (uint8_t i = 0; i < count_; ++i)
            if (samples_[i] == sample) {
                for (uint8_t j = i + 1; j < count_; ++j)
                    samples_[j - 1] = samples_[j];
                --count_;
                return true;
            }
        if (count_ == samples_.size())
            return false;
        samples_[count_++] = sample;
        return true;
    }
    uint8_t Order(uint16_t sample) const {
        for (uint8_t i = 0; i < count_; ++i)
            if (samples_[i] == sample)
                return i + 1;
        return 0;
    }
    bool Start(uint8_t first, uint8_t capacity, uint32_t revision) {
        if (state_ != State::Selecting || !count_ || !revision || first >= capacity ||
            count_ > capacity - first)
            return false;
        first_ = first;
        revision_ = revision;
        state_ = State::Applying;
        return true;
    }
    bool Ready(uint32_t revision) const {
        return state_ == State::Applying && !pending_ && !stopping_ && revision == revision_;
    }
    void Sent(uint32_t id) {
        if (state_ == State::Applying && !pending_)
            pending_ = id;
    }
    bool Accept(uint32_t completed, uint32_t revision, uint8_t error) {
        if (state_ != State::Applying || !pending_ || completed != pending_)
            return false;
        pending_ = 0;
        if (error || !revision || revision == revision_) {
            Fail();
            return true;
        }
        revision_ = revision;
        if (++done_ == count_)
            state_ = State::Done;
        else if (stopping_)
            state_ = State::Stopped;
        return true;
    }
    void Stop() {
        if (!Active())
            return;
        stopping_ = true;
        if (!pending_)
            state_ = State::Stopped;
    }
    void Fail() {
        state_ = State::Failed;
        pending_ = 0;
    }
    State Status() const { return state_; }
    bool Active() const { return state_ == State::Applying; }
    uint8_t Count() const { return count_; }
    uint8_t Done() const { return done_; }
    uint8_t Destination() const { return first_ + done_; }
    uint16_t Sample() const { return done_ < count_ ? samples_[done_] : 0; }
    WaveX::Protocol::VoiceKeyZone SpreadZone() const {
        WaveX::Protocol::VoiceKeyZone z;
        z.sample_id = Sample();
        if (!count_)
            return z;
        z.key_lo = static_cast<uint8_t>(128u * done_ / count_);
        z.key_hi = static_cast<uint8_t>(128u * (done_ + 1u) / count_ - 1u);
        z.root_note = count_ == 1 ? 60 : static_cast<uint8_t>((z.key_lo + z.key_hi) / 2);
        return z;
    }

   private:
    std::array<uint16_t, 32> samples_{};
    uint32_t revision_ = 0, pending_ = 0;
    uint8_t count_ = 0, first_ = 0, done_ = 0;
    State state_ = State::Selecting;
    bool stopping_ = false;
};
}  // namespace wavex_ui
