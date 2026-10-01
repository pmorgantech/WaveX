#include "system_heap.h"

#include <cerrno>
#include <cstddef>

#undef errno  // newlib's _sbrk_r copies this syscall errno into its reent object.
extern "C" {
extern int errno;
extern char g_heap_start __asm__("end");
extern char g_heap_limit __asm__("__wavex_heap_limit");
}

namespace {
// Constant-initialized .bss: malloc can reach _sbrk during global constructors.
WaveX::Runtime::HeapBreak heap;
bool initialized = false;
void EnsureInit() {
    if (!initialized) {
        heap.Init(reinterpret_cast<uintptr_t>(&g_heap_start),
                  reinterpret_cast<uintptr_t>(&g_heap_limit));
        initialized = true;
    }
}
}  // namespace

extern "C" void* _sbrk(ptrdiff_t increment) {
    EnsureInit();
    uintptr_t previous = 0;
    if (!heap.Adjust(increment, previous)) {
        errno = ENOMEM;
        return reinterpret_cast<void*>(-1);
    }
    return reinterpret_cast<void*>(previous);
}

WaveX::Runtime::HeapStats WaveX::Runtime::SystemHeapStats() {
    EnsureInit();
    return heap.Stats();
}
