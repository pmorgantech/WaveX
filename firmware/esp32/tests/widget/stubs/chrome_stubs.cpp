// Weak defaults for the inter_mcu functions the navigation chrome (the header's
// cursor chips) reads. A test that cares defines its own, strong, version.
#include "inter_mcu.h"

__attribute__((weak)) bool inter_mcu_get_track_binding(uint8_t,
                                                       WaveX::Protocol::TrackBindingMessage*) {
    return false;
}
