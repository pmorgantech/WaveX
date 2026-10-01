#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define DEVICE_FS 0
#define DEVICE_HS 1
#define USBD_malloc malloc
#define USBD_free free
#define USBD_memset memset
#define USBD_memcpy memcpy
#define __ALIGN_BEGIN
#define __ALIGN_END __attribute__((aligned(4)))
#define __PACKED __attribute__((packed))
#define __IO volatile
#define __STATIC_INLINE static inline
#define UNUSED(x) ((void)(x))

typedef struct {
    struct {
        uint32_t maxpacket;
    } IN_ep[16];
} PCD_HandleTypeDef;
