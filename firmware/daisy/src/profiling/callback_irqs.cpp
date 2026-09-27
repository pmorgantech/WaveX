#include "profiling/callback_detail.hpp"

#if WAVEX_PROFILE_CALLBACK_DETAIL
#include "util/scopedirqblocker.h"

namespace WaveX::Profiling {
namespace {
constexpr size_t kVectorCount = 16 + WAKEUP_PIN_IRQn + 1;
static_assert(kVectorCount == 166, "Recheck diagnostic vector coverage for this MCU");
// Entire cache lines and next-power-of-two VTOR alignment. AXI .bss, CPU only.
alignas(1024) uint32_t vectors[256];
const uint32_t* original_vectors = nullptr;
CallbackIrqTracker tracker;

void TraceHandler() {
    const uint32_t exception = __get_IPSR();
    CallbackIrqTracker::Frame parent;
    {
        daisy::ScopedIrqBlocker lock;
        parent = tracker.Enter(exception, GetCycles());
    }
    reinterpret_cast<void (*)()>(original_vectors[exception])();
    {
        daisy::ScopedIrqBlocker lock;
        tracker.Exit(parent, GetCycles());
    }
}
}  // namespace

void InitCallbackIrqs() {
    // Foreground, once before StartAudio. Fault/NMI/reset vectors stay intact.
    daisy::ScopedIrqBlocker lock;
    if (original_vectors)
        return;
    original_vectors = reinterpret_cast<const uint32_t*>(SCB->VTOR);
    for (size_t i = 0; i < kVectorCount; ++i)
        vectors[i] = i >= 15 && original_vectors[i] ? reinterpret_cast<uint32_t>(&TraceHandler)
                                                    : original_vectors[i];
    SCB_CleanDCache_by_Addr(vectors, sizeof(vectors));
    __DSB();
    SCB->VTOR = reinterpret_cast<uint32_t>(vectors);
    __DSB();
    __ISB();
}

void BeginCallbackIrqs() {
    daisy::ScopedIrqBlocker lock;
    tracker.Begin(GetCycles());
}

const CallbackIrqs& EndCallbackIrqs() {
    {
        daisy::ScopedIrqBlocker lock;
        tracker.End(GetCycles());
    }
    return tracker.Snapshot();
}
}  // namespace WaveX::Profiling
#endif
