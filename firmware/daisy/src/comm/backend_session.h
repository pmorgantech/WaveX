#pragma once
#include "spi_protocol/protocol.h"

namespace WaveX::Comm {
// Set once after hardware initialization, before link/audio startup. Foreground
// only thereafter. Zero disables boot-scoped sample commands if RNG fails.
inline uint64_t backend_session = 0;
inline void InitBackendSession(uint32_t high, uint32_t low) {
    backend_session = high && low ? (static_cast<uint64_t>(high) << 32) | low : 0;
}
inline uint64_t BackendSession() {
    return backend_session;
}
inline bool AcceptSampleSession(uint64_t expected) {
    return Protocol::SameBackendSession(expected, backend_session);
}
}  // namespace WaveX::Comm
