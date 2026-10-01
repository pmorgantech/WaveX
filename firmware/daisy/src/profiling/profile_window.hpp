#pragma once

#include <cstddef>
#include <cstdint>

namespace WaveX::Profiling {

struct ProfileZone {
    uint64_t total_cycles = 0;
    const char* name = nullptr;
    uint32_t min_cycles = UINT32_MAX;
    uint32_t max_cycles = 0;
    uint32_t entry_count = 0;
    uint32_t last_cycles = 0;
    uint32_t trace_dropped = 0;

    void Reset() {
        total_cycles = 0;
        min_cycles = UINT32_MAX;
        max_cycles = entry_count = last_cycles = trace_dropped = 0;
    }
    void Record(uint32_t elapsed) {
        last_cycles = elapsed;
        total_cycles += elapsed;
        ++entry_count;
        if (elapsed < min_cycles)
            min_cycles = elapsed;
        if (elapsed > max_cycles)
            max_cycles = elapsed;
    }
    uint32_t GetAvgCycles() const {
        return entry_count ? static_cast<uint32_t>(total_cycles / entry_count) : 0;
    }
    void GetStats(float& avg_us, float& min_us, float& max_us) const;
    void GetStatsNs(uint32_t& avg_ns, uint32_t& min_ns, uint32_t& max_ns) const;
};
static_assert(sizeof(void*) != 4 || sizeof(ProfileZone) == 32,
              "Keep the target profiler record size at 32 bytes");

// Foreground-borrowed immutable view, valid until the next PrepareNext().
struct ProfileWindow {
    const ProfileZone* zones = nullptr;
    uint32_t count = 0;
    uint32_t sequence = 0;
};

// Single-core ownership: register before interrupts start; each zone has one
// writer context. Foreground prepares the inactive bank without masking IRQs,
// then masks only PublishNext(). Records belong to the bank active at End().
template <size_t Capacity>
class ProfileWindows {
   public:
    uint32_t Register(const char* name) {
        if (count_ == Capacity)
            return UINT32_MAX;
        for (auto& bank: banks_) {
            bank[count_].name = name;
            bank[count_].Reset();
        }
        return count_++;
    }
    ProfileZone* Record(uint32_t id, uint32_t start, uint32_t end) {
        if (id >= count_)
            return nullptr;
        auto& zone = banks_[active_][id];
        zone.Record(end - start);  // DWT wrap is unsigned subtraction.
        return &zone;
    }
    void PrepareNext() {
        for (uint32_t i = 0; i < count_; ++i)
            banks_[active_ ^ 1u][i].Reset();
    }
    ProfileWindow PublishNext() {
        const uint32_t retired = active_;
        active_ = retired ^ 1u;
        return {banks_[retired], count_, ++sequence_};
    }

   private:
    ProfileZone banks_[2][Capacity]{};
    // Only foreground writes, under the platform IRQ mask; ISR only reads.
    volatile uint32_t active_ = 0;
    uint32_t count_ = 0;
    uint32_t sequence_ = 0;
};

// The platform serializes readiness + write against its other trace producers.
// A disconnected/full trace sink must never delay the measured code.
template <typename Sink>
bool TryTrace(Sink& sink, uint32_t value) {
    if (!sink.Enabled() || !sink.Ready())
        return false;
    sink.Write(value);
    return true;
}

}  // namespace WaveX::Profiling
