#pragma once
#include "heap_break.hpp"

namespace WaveX::Runtime {
// Foreground only, like newlib malloc/free on this bare-metal target.
HeapStats SystemHeapStats();
}  // namespace WaveX::Runtime
