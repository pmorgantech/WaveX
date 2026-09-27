#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

inline uint32_t test_ipsr = 0;
inline uint32_t __get_IPSR() {
    return test_ipsr;
}

namespace daisy {
struct UsbHandle {
    enum class Result { OK, ERR };
    char packet[64]{};
    size_t size = 0;
    Result TransmitInternal(uint8_t* data, size_t bytes) {
        std::memcpy(packet, data, bytes);
        size = bytes;
        return Result::OK;
    }
};
struct DaisySeed {
    UsbHandle usb_handle;
};
}  // namespace daisy
