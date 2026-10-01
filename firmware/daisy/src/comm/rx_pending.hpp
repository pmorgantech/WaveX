#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace WaveX::Comm {

// One serialized UART IRQ producer, one foreground consumer on the same core.
// Detach/Init require the producer IRQ to be excluded by the adapter. Append
// copies DMA bytes while audio IRQs remain enabled; Consume runs outside the
// mask. A detached span cannot be reused until Release, even on RX overflow.
template <size_t Capacity>
class RxPending {
   public:
    struct Span {
        const uint8_t* data = nullptr;
        size_t size = 0;
    };
    struct AppendResult {
        size_t accepted = 0;
        bool truncated = false, discarded_pending = false;
    };
    void Init() {
        active_ = 0;
        length_ = 0;
        leased_ = false;
        // Payload is written before publication; NOLOAD buffers need no clear.
    }
    AppendResult Append(const uint8_t* data, size_t size) {
        AppendResult result;
        if (!data || !size)
            return result;
        if (size > Capacity) {
            data += size - Capacity;
            size = Capacity;
            result.truncated = true;
        }
        size_t length = length_;
        if (size > Capacity - length) {
            length = 0;  // Preserve the existing whole-pending-span drop policy.
            result.discarded_pending = true;
        }
        std::memcpy(buffers_[active_] + length, data, size);
        length_ = length + size;
        result.accepted = size;
        return result;
    }
    // Constant work under the IRQ mask: no payload copy/clear/compaction.
    Span Detach() {
        if (leased_ || !length_)
            return {};
        const Span span{buffers_[active_], length_};
        active_ ^= 1u;
        length_ = 0;
        leased_ = true;
        return span;
    }
    // Foreground only. Producer never touches leased_; the next Detach is the
    // only operation that can return this buffer to it.
    void Release() { leased_ = false; }
    bool HasPending() const { return length_ != 0; }

   private:
    static_assert(Capacity > 0);
    uint8_t buffers_[2][Capacity];
    volatile size_t length_ = 0;
    uint8_t active_ = 0;
    bool leased_ = false;
};
}  // namespace WaveX::Comm
