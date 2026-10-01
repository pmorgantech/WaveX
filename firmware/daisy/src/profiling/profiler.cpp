#include "profiling/profiler.h"

#if WAVEX_PROFILING_ENABLED
#include "util/scopedirqblocker.h"
#endif

namespace WaveX {
namespace Profiling {

void InitHardware() {
    if ((CoreDebug->DEMCR & CoreDebug_DEMCR_TRCENA_Msk) == 0) {
        CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    }

    DWT->CYCCNT = 0;

#if defined(DWT_CTRL_CYCCNTENA_Msk)
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
#endif

#if WAVEX_PROFILING_ENABLED
    DWT->CTRL |= DWT_CTRL_EXCEVTENA_Msk | DWT_CTRL_LSUEVTENA_Msk | DWT_CTRL_SLEEPEVTENA_Msk;

#if WAVEX_PROFILING_ITM_ENABLED
    ITM->LAR = 0xC5ACCE55;
    ITM->TER = 0xFFFFFFFF;
    ITM->TCR = ITM_TCR_ITMENA_Msk;
#endif
#endif
}

uint32_t GetCycles() {
#if defined(DWT)
    return DWT->CYCCNT;
#else
    return 0;
#endif
}

float CyclesToMicroseconds(uint32_t cycles) {
    return (float)cycles / ((float)SystemCoreClock / 1000000.0f);
}

uint32_t CyclesToNanoseconds(uint32_t cycles) {
    const uint32_t mhz = SystemCoreClock / 1000000u;
    if (mhz == 0) {
        return 0;
    }
    // 64-bit intermediate: at 480 MHz a uint32 cycle count reaches ~8.9 s, and
    // cycles * 1000 would overflow 32 bits past ~4.3 M cycles (~9 ms).
    return static_cast<uint32_t>((static_cast<uint64_t>(cycles) * 1000ull) / mhz);
}

void ProfileZone::GetStats(float& avg_us, float& min_us, float& max_us) const {
    avg_us = CyclesToMicroseconds(GetAvgCycles());
    min_us = min_cycles == UINT32_MAX ? 0.0f : CyclesToMicroseconds(min_cycles);
    max_us = CyclesToMicroseconds(max_cycles);
}

void ProfileZone::GetStatsNs(uint32_t& avg_ns, uint32_t& min_ns, uint32_t& max_ns) const {
    avg_ns = CyclesToNanoseconds(GetAvgCycles());
    min_ns = min_cycles == UINT32_MAX ? 0u : CyclesToNanoseconds(min_cycles);
    max_ns = CyclesToNanoseconds(max_cycles);
}

#if WAVEX_PROFILING_ENABLED
ProfileWindows<PROFILE_MAX_ZONES> Profiler::windows_;
#endif

uint32_t Profiler::RegisterZone(const char* name) {
#if WAVEX_PROFILING_ENABLED
    return windows_.Register(name);
#else
    (void)name;
    return 0;
#endif
}

uint32_t Profiler::Begin() {
#if WAVEX_PROFILING_ENABLED
    return GetCycles();
#else
    return 0;
#endif
}

void Profiler::End(uint32_t zone_id, uint32_t start_cycles) {
#if WAVEX_PROFILING_ENABLED
    auto* zone = windows_.Record(zone_id, start_cycles, GetCycles());
#if WAVEX_PROFILING_ITM_ENABLED
    if (zone) {
        struct ItmSink {
            bool Enabled() const { return (ITM->TCR & ITM_TCR_ITMENA_Msk) && (ITM->TER & 1u); }
            bool Ready() const { return ITM->PORT[0].u32 != 0; }
            void Write(uint32_t value) { ITM->PORT[0].u32 = value; }
        } sink;
        // Serialize a single readiness test + write; never spin on the port.
        daisy::ScopedIrqBlocker lock;
        if (!TryTrace(sink, (zone_id << 24) | (zone->last_cycles & 0xFFFFFF)))
            ++zone->trace_dropped;
    }
#else
    (void)zone;
#endif
#else
    (void)zone_id;
    (void)start_cycles;
#endif
}

ProfileWindow Profiler::TakeWindow() {
#if WAVEX_PROFILING_ENABLED
    windows_.PrepareNext();
    daisy::ScopedIrqBlocker lock;
    return windows_.PublishNext();
#else
    return {};
#endif
}

ProfileScope::ProfileScope(uint32_t zone_id)
#if WAVEX_PROFILING_ENABLED
    : zone_id_(zone_id),
      start_cycles_(Profiler::Begin())
#endif
{
#if !WAVEX_PROFILING_ENABLED
    (void)zone_id;
#endif
}

ProfileScope::~ProfileScope() {
#if WAVEX_PROFILING_ENABLED
    Profiler::End(zone_id_, start_cycles_);
#endif
}

}  // namespace Profiling
}  // namespace WaveX
