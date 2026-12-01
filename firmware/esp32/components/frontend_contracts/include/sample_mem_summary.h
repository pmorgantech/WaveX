#pragma once
#include <cstdint>

// Sample memory as the backend heartbeat reports it, once a second.
// retired_bytes: PCM that sample edits replaced, freed once nothing plays.
struct wavex_sample_mem_summary_t {
    uint32_t total_bytes;
    uint32_t free_bytes;
    uint32_t largest_free_bytes;
    uint32_t retired_bytes;
};
