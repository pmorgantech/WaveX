#pragma once
#include "audio/live_note_id.hpp"
#include "audio/note_event_queue.hpp"

namespace WaveX::AudioEngine {
struct LiveNoteEvent {
    LiveNoteId id;
    uint32_t sequence = 0;
    uint16_t tracks = 0;   // destinations at note-on, never re-route note-off
    uint8_t velocity = 0;  // zero is release
    uint32_t preview = 0;  // immutable audition generation at press, zero = Track playback
};

// Foreground-only identity ledger. Its owner supplies storage that outlives the
// queue; no callback reads it. Init explicitly resets every key before use.
struct LiveNoteProducerState {
    struct Key {
        uint32_t pressed, released;
    };
    Key keys[32][128];
};
static_assert(sizeof(LiveNoteProducerState) == 32768);

// Foreground owns press/release serials; callback owns rendering. Overflow
// releases retain an exact FIFO watermark, never an unscoped pitch bitmap.
template <uint32_t Capacity = 64>
class LiveNoteQueue {
   public:
    void Init(LiveNoteProducerState& producer) {
        producer_ = &producer;
        queue_.Init();
        for (auto& source: producer_->keys)
            for (auto& key: source)
                key = {};
        for (auto& source: overflow_)
            for (auto& watermark: source)
                __atomic_store_n(&watermark, 0u, __ATOMIC_RELAXED);
        sequence_ = refused_ = 0;
    }
    bool Press(
        uint8_t source, uint8_t note, uint8_t velocity, uint16_t tracks, uint32_t preview = 0) {
        if (source >= 32 || note >= 128 || !velocity || velocity > 127)
            return false;
        auto& key = producer_->keys[source][note];
        // Never alias an ancient held key after serial wrap. Reinitialization
        // requires the existing stopped-engine/session initialization boundary.
        if (key.pressed == UINT32_MAX) {
            ++refused_;
            return false;
        }
        const auto serial = ++key.pressed;
        const auto sequence = __atomic_add_fetch(&sequence_, 1u, __ATOMIC_RELEASE);
        if (queue_.Push({{serial, source, note}, sequence, tracks, velocity, preview}))
            return true;
        ++refused_;
        return false;
    }
    bool Release(uint8_t source, uint8_t note) {
        if (source >= 32 || note >= 128)
            return false;
        auto& key = producer_->keys[source][note];
        if (key.released == key.pressed)
            return true;  // unmatched off does not consume a future press
        const auto serial = ++key.released;
        if (queue_.Push({{serial, source, note}, 0, 0, 0}))
            return true;
        __atomic_store_n(&overflow_[source][note], serial, __ATOMIC_RELEASE);
        return false;
    }
    bool Peek(LiveNoteEvent& event) const { return queue_.Peek(event); }
    bool Pop(LiveNoteEvent& event) { return queue_.Pop(event); }
    uint32_t LastSequence() const { return __atomic_load_n(&sequence_, __ATOMIC_ACQUIRE); }
    bool OverflowReleased(LiveNoteId id) const {
        return id.Valid() &&
               id.serial <= __atomic_load_n(&overflow_[id.source][id.note], __ATOMIC_ACQUIRE);
    }
    // Foreground-only scan of producer-owned identity fields. Keep outside an
    // interrupt mask; only foreground writes serials and overflow watermarks.
    bool HasHeldInput() const {
        for (const auto& source: producer_->keys)
            for (const auto& key: source)
                if (key.pressed != key.released)
                    return true;
        return false;
    }
    // Foreground. Releases every press that has no release yet, oldest first, as the
    // real offs would; returns how many. A press nobody released (a bench run that
    // died holding a key) shifts the FIFO for that (source, pitch): every later off
    // would release the dead press and leave the live one sounding.
    uint32_t ReleaseAllHeld() {
        uint32_t released = 0;
        for (uint8_t source = 0; source < 32; ++source)
            for (uint8_t note = 0; note < 128; ++note) {
                const auto& key = producer_->keys[source][note];
                while (key.pressed != key.released) {
                    Release(source, note);
                    ++released;
                }
            }
        return released;
    }
    uint32_t Refused() const { return refused_; }  // foreground diagnostic

   private:
    LiveNoteProducerState* producer_ = nullptr;
    // Foreground publishes failed releases; callback consumes these in DTCM.
    uint32_t overflow_[32][128]{};
    NoteEventQueue<LiveNoteEvent, Capacity> queue_;
    uint32_t sequence_ = 0, refused_ = 0;
};
}  // namespace WaveX::AudioEngine
