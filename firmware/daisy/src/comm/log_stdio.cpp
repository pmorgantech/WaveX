#include "log_ring.h"

// stdout does not exist on this firmware: --specs=nosys.specs makes _write()
// a stub that fails, so anything printf()ed is discarded - yet the call still
// links newlib's whole buffered-stdio machinery (_vfprintf_r, __sfvwrite_r,
// __sinit, the FILE table, fflush/fclose...), about 5 KB. The only remaining
// caller is libDaisy's USB device stack: its usbd_conf.h pins
// USBD_DEBUG_LEVEL 3, so usbd_core.c's four invalid-handle USBD_ErrLog()s
// expand to printf()/putchar(). Defining both here keeps stdio out of the
// image and puts those four messages where every other line goes. Nothing
// first-party may call printf(): use WaveX::Log or the UART_LOGx macros.
extern "C" int printf(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    const int n = WaveX::Log::VPrintf(fmt, args);
    va_end(args);
    return n;
}

extern "C" int putchar(int c) {
    const char ch = static_cast<char>(c);
    WaveX::Log::Write(&ch, 1);
    return c;
}
