#pragma once

#ifdef __cplusplus
extern "C" {
#endif
// Before UsbHandle::Init enables either device's interrupts. USB device DMA
// is disabled in pinned libDaisy; these class records are CPU-owned storage.
void wavex_cdc_storage_init(void);
#ifdef __cplusplus
}
#endif
