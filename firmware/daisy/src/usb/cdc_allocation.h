#pragma once

// Force-included only in the pinned CDC translation unit. Load the vendor
// configuration first, then replace its two allocation hooks without changing
// the submodule or the allocator used by any other USB class.
#include "usbd_cdc.h"

#ifdef __cplusplus
extern "C" {
#endif
void* wavex_cdc_acquire(USBD_HandleTypeDef* device, size_t bytes);
void wavex_cdc_release(USBD_HandleTypeDef* device, void* storage);
#ifdef __cplusplus
}
#endif

#undef USBD_malloc
#undef USBD_free
#define USBD_malloc(bytes) wavex_cdc_acquire(pdev, (bytes))
#define USBD_free(storage) wavex_cdc_release(pdev, (storage))
