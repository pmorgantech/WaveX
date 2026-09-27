#include "config/logging_config.h"
#include "log_ring.h"

#include <cstdarg>

// Daisy-side logging helper. Routes through the non-blocking ring (log_ring.h)
// rather than DaisySeed::PrintLine, whose libDaisy Logger spins unbounded
// waiting for the USB host and stalls the audio ring refill.
void wavex_daisy_log(const char* format, ...) {
    va_list args;
    va_start(args, format);
    WaveX::Log::VPrintLine(format, args);
    va_end(args);
}

void wavex_daisy_log_raw(const char* format, ...) {
    va_list args;
    va_start(args, format);
    WaveX::Log::VPrintf(format, args);
    va_end(args);
}
