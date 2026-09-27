#pragma once

#include <array>
#include <cstdint>

namespace WaveX::Profiling {

struct CallbackIrq {
    uint32_t exception = 0;  // IPSR number; external IRQn = exception - 16.
    uint32_t calls = 0;
    uint32_t cycles = 0;  // Exclusive of nested handlers.
};

struct CallbackIrqs {
    std::array<CallbackIrq, 8> handlers{};
    uint32_t dispatch_cycles = 0;  // Wrapped IRQ entry to callback entry, not event latency.
    uint32_t callback_exception = 0;
    uint32_t overflow_calls = 0;
    uint32_t overflow_cycles = 0;
};

// One core, protected by PRIMASK in the device adapter. Parent frames live on
// the natural interrupt stack; there is no separate nesting-depth limit.
class CallbackIrqTracker {
   public:
    struct Frame {
        uint32_t exception = 0;
        uint32_t entered = 0;
    };

    Frame Enter(uint32_t exception, uint32_t now) {
        Charge(now);
        const Frame parent = current_;
        current_ = {exception, now};
        if (active_ && exception != snapshot_.callback_exception) {
            if (auto* handler = Find(exception))
                ++handler->calls;
            else
                ++snapshot_.overflow_calls;
        }
        return parent;
    }

    void Exit(Frame parent, uint32_t now) {
        Charge(now);
        current_ = parent;
    }

    void Begin(uint32_t now) {
        snapshot_ = {};
        snapshot_.callback_exception = current_.exception;
        if (current_.exception)
            snapshot_.dispatch_cycles = now - current_.entered;
        segment_ = now;
        active_ = true;
    }

    void End(uint32_t now) {
        Charge(now);
        active_ = false;
    }

    // Read after End, before the next Begin. Inactive Enter/Exit never write it.
    const CallbackIrqs& Snapshot() const { return snapshot_; }

   private:
    CallbackIrq* Find(uint32_t exception) {
        for (auto& handler: snapshot_.handlers) {
            if (handler.exception == exception)
                return &handler;
            if (!handler.exception) {
                handler.exception = exception;
                return &handler;
            }
        }
        return nullptr;
    }

    void Charge(uint32_t now) {
        if (active_ && current_.exception != snapshot_.callback_exception) {
            if (auto* handler = Find(current_.exception))
                handler->cycles += now - segment_;
            else
                snapshot_.overflow_cycles += now - segment_;
        }
        segment_ = now;
    }

    Frame current_{};
    uint32_t segment_ = 0;
    bool active_ = false;
    CallbackIrqs snapshot_{};
};

}  // namespace WaveX::Profiling
