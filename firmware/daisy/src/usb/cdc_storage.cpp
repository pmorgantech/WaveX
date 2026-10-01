#include "cdc_storage.h"

#include "memory_sections.h"
#include "usbd_cdc.h"

#include <cstddef>
#include <cstring>

namespace {
static_assert(DEVICE_FS == 0 && DEVICE_HS == 1);
static_assert(USBD_MAX_SUPPORTED_CLASS == 1, "Revisit CDC ownership for composite devices");

// One class record per hardware device, never shared between FS and HS.
// Explicit startup initialization is required for this NOLOAD section.
alignas(32) WAVEX_BACKGROUND_DATA USBD_CDC_HandleTypeDef states[2];
const USBD_HandleTypeDef* owners[2];
bool initialized = false;
}  // namespace

extern "C" void wavex_cdc_storage_init(void) {
    std::memset(states, 0, sizeof(states));
    owners[0] = owners[1] = nullptr;
    initialized = true;
}

extern "C" void* wavex_cdc_acquire(USBD_HandleTypeDef* device, size_t bytes) {
    if (!initialized || !device || device->id > DEVICE_HS || device->classId != 0 ||
        bytes != sizeof(USBD_CDC_HandleTypeDef))
        return nullptr;
    const auto id = device->id;
    if (owners[id] && owners[id] != device)
        return nullptr;
    // The same device may retry configuration after an incomplete class init.
    // The vendor clears the returned record before installing its endpoints.
    owners[id] = device;
    return &states[id];
}

extern "C" void wavex_cdc_release(USBD_HandleTypeDef* device, void* storage) {
    if (device && device->id <= DEVICE_HS && device->classId == 0 && owners[device->id] == device &&
        storage == &states[device->id])
        owners[device->id] = nullptr;
}
