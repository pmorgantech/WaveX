#include "uart_protocol.h"

#include "../config/hardware_config.h"
#include "../config/uart_debug_config.h"

#if defined(STM32H750xx) && WAVEX_DAISY_UART_HW_CRC
#include "stm32h7xx.h"
#define WAVEX_UART_HW_CRC_PATH 1
#else
#define WAVEX_UART_HW_CRC_PATH 0
#endif

#include <cstdio>
#include <cstring>

namespace WaveX {
namespace UartProtocol {

using WaveX::Protocol::ProtocolHandler;

namespace {

constexpr size_t kHeaderSize = 1 /*start*/ + 2 /*length*/;
constexpr size_t kBodyFixedSize = 1 /*flags*/ + 1 /*type*/ + 2 /*seq*/ + 2 /*crc*/;

}  // namespace

#if WAVEX_UART_HW_CRC_PATH
namespace {

bool s_hw_crc_enabled = false;
volatile bool s_hw_crc_busy = false;

void ConfigureHwCrc() {
    RCC->AHB4ENR |= RCC_AHB4ENR_CRCEN;
    (void)RCC->AHB4ENR;  // let the clock enable land before the first access
    CRC->POL = 0x1021u;
    CRC->INIT = 0xFFFFu;
    // 16-bit polynomial, no input/output reflection: CRC-16-CCITT (FALSE).
    CRC->CR = CRC_CR_POLYSIZE_0;
}

// Words are fed MSB first by the peripheral, so byte-swap a little-endian
// load to keep the byte order the software loop uses.
uint16_t HwCrc(const uint8_t* data, size_t length) {
    CRC->CR = CRC_CR_POLYSIZE_0 | CRC_CR_RESET;
    size_t i = 0;
    for (; i + 4 <= length; i += 4) {
        uint32_t word;
        std::memcpy(&word, data + i, sizeof(word));
        CRC->DR = __REV(word);
    }
    for (; i < length; ++i) {
        *reinterpret_cast<volatile uint8_t*>(&CRC->DR) = data[i];
    }
    return static_cast<uint16_t>(CRC->DR & 0xFFFFu);
}

}  // namespace
#endif

uint16_t CalculateUartCrc(const uint8_t* data, size_t length) {
    if (!data || length == 0) {
        return 0;
    }
#if WAVEX_UART_HW_CRC_PATH
    if (s_hw_crc_enabled && !s_hw_crc_busy) {
        s_hw_crc_busy = true;
        const uint16_t crc = HwCrc(data, length);
        s_hw_crc_busy = false;
        return crc;
    }
#endif
    return ProtocolHandler::CalculateWaveXCrc(data, length);
}

UartCrcSelfTest UartCrcHardwareSelfTest() {
    UartCrcSelfTest result;
#if WAVEX_UART_HW_CRC_PATH
    s_hw_crc_enabled = false;
    ConfigureHwCrc();

    // Deterministic bytes covering every value. Init-only, so the buffer
    // lives on the stack rather than costing permanent RAM. Lengths and
    // offsets exercise every word tail and unaligned starts.
    uint8_t buffer[UART_MAX_PAYLOAD + 8];
    uint32_t x = 0x12345678u;
    for (uint8_t& b: buffer) {
        x = x * 1664525u + 1013904223u;
        b = static_cast<uint8_t>(x >> 24);
    }
    static const uint8_t kCheck[] = "123456789";
    bool match = HwCrc(kCheck, 9) == 0x29B1u;
    static const size_t kLengths[] = {1, 2, 3, 4, 5, 7, 8, 9, 14, 63, 266, 1323};
    for (size_t offset = 0; offset < 4 && match; ++offset) {
        for (size_t len: kLengths) {
            if (HwCrc(buffer + offset, len) !=
                ProtocolHandler::CalculateWaveXCrc(buffer + offset, len)) {
                match = false;
                break;
            }
        }
    }

    // Time one maximum payload each way.
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    const size_t timed = UART_MAX_PAYLOAD;
    uint32_t start = DWT->CYCCNT;
    const uint16_t hw = HwCrc(buffer, timed);
    result.hw_cycles = DWT->CYCCNT - start;
    start = DWT->CYCCNT;
    const uint16_t sw = ProtocolHandler::CalculateWaveXCrc(buffer, timed);
    result.sw_cycles = DWT->CYCCNT - start;
    start = DWT->CYCCNT;
    const uint16_t bitwise = ProtocolHandler::CalculateWaveXCrcBitwise(buffer, timed);
    result.bitwise_cycles = DWT->CYCCNT - start;

    result.available = true;
    result.match = match && hw == sw && sw == bitwise;
    result.bytes = static_cast<uint32_t>(timed);
    s_hw_crc_enabled = result.match;
#endif
    return result;
}

size_t CreateUartPacket(uint8_t* buffer,
                        size_t buffer_size,
                        uint8_t msg_type,
                        const void* payload,
                        size_t payload_size,
                        uint16_t sequence_number,
                        uint8_t flags) {
    if (!buffer) {
        return 0;
    }

    if (payload_size > UART_MAX_PAYLOAD) {
        return 0;
    }

    const size_t body_len = payload_size + (kBodyFixedSize);
    const size_t total_frame = UART_FRAME_OVERHEAD + payload_size;

    if (buffer_size < total_frame) {
        return 0;
    }

    // Length field includes flags, msg_type, seq, payload, crc (but not start/length/end)
    const uint16_t length_field = static_cast<uint16_t>(body_len);

    size_t offset = 0;
    buffer[offset++] = UART_START_BYTE;
    buffer[offset++] = static_cast<uint8_t>(length_field & 0xFF);
    buffer[offset++] = static_cast<uint8_t>((length_field >> 8) & 0xFF);
    buffer[offset++] = flags;
    buffer[offset++] = msg_type;
    buffer[offset++] = static_cast<uint8_t>(sequence_number & 0xFF);
    buffer[offset++] = static_cast<uint8_t>((sequence_number >> 8) & 0xFF);

    if (payload_size > 0 && payload) {
        std::memcpy(&buffer[offset], payload, payload_size);
    }
    offset += payload_size;

    const uint16_t crc = CalculateUartCrc(&buffer[kHeaderSize], body_len - 2);
    buffer[offset++] = static_cast<uint8_t>(crc & 0xFF);
    buffer[offset++] = static_cast<uint8_t>((crc >> 8) & 0xFF);
    buffer[offset++] = UART_END_BYTE;

    return total_frame;
}

namespace {

// Everything ValidateUartFrame checks except the CRC. On success
// `length_field` holds the frame's length field.
bool CheckUartFrameStructure(const uint8_t* buffer, size_t buffer_size, uint16_t& length_field) {
    if (!buffer || buffer_size < UART_FRAME_OVERHEAD) {
        return false;
    }

    if (buffer[0] != UART_START_BYTE) {
        return false;
    }

    length_field = static_cast<uint16_t>(buffer[1]) | (static_cast<uint16_t>(buffer[2]) << 8);

    if (length_field < kBodyFixedSize) {
        return false;
    }

    const size_t expected_frame = kHeaderSize + length_field + 1;  // + end byte
    if (expected_frame != buffer_size) {
        return false;
    }

    if (length_field > UART_MAX_PAYLOAD + kBodyFixedSize) {
        return false;
    }

    return buffer[expected_frame - 1] == UART_END_BYTE;
}

bool ParseUartFrameBody(const uint8_t* buffer,
                        uint16_t length_field,
                        uint8_t& msg_type,
                        uint8_t* payload_out,
                        size_t& payload_size,
                        uint16_t& sequence_number,
                        uint8_t& flags) {
    const uint8_t* body = &buffer[kHeaderSize];

    flags = body[0];
    msg_type = body[1];
    sequence_number = static_cast<uint16_t>(body[2]) | (static_cast<uint16_t>(body[3]) << 8);

    const size_t payload_len = length_field - kBodyFixedSize;
    if (payload_len > UART_MAX_PAYLOAD) {
        return false;
    }

    // `payload_size` is in/out: on entry it is the caller's destination
    // capacity (review H5 - previously the copy length came entirely from
    // the wire, the same overflow class fixed in ParseWaveXPacket). Unlike
    // the SPI path, a UART payload length is exact rather than padded, so a
    // destination too small for the message rejects the frame outright -
    // delivering a truncated message is never valid.
    if (payload_len > payload_size) {
        return false;
    }

    if (payload_len > 0 && payload_out) {
        std::memcpy(payload_out, &body[4], payload_len);
    }

    payload_size = payload_len;

    return true;
}

}  // namespace

bool ValidateUartFrame(const uint8_t* buffer, size_t buffer_size) {
    uint16_t length_field = 0;
    if (!CheckUartFrameStructure(buffer, buffer_size, length_field)) {
        return false;
    }

    const size_t expected_frame = kHeaderSize + length_field + 1;
    const uint16_t received_crc = static_cast<uint16_t>(buffer[expected_frame - 3]) |
                                  (static_cast<uint16_t>(buffer[expected_frame - 2]) << 8);
    const uint16_t calculated_crc = CalculateUartCrc(&buffer[kHeaderSize], length_field - 2);

    return received_crc == calculated_crc;
}

bool ParseUartPacket(const uint8_t* buffer,
                     size_t buffer_size,
                     uint8_t& msg_type,
                     uint8_t* payload_out,
                     size_t& payload_size,
                     uint16_t& sequence_number,
                     uint8_t& flags) {
    if (!ValidateUartFrame(buffer, buffer_size)) {
        return false;
    }
    const uint16_t length_field =
        static_cast<uint16_t>(buffer[1]) | (static_cast<uint16_t>(buffer[2]) << 8);
    return ParseUartFrameBody(
        buffer, length_field, msg_type, payload_out, payload_size, sequence_number, flags);
}

bool ParseValidatedUartPacket(const uint8_t* buffer,
                              size_t buffer_size,
                              uint8_t& msg_type,
                              uint8_t* payload_out,
                              size_t& payload_size,
                              uint16_t& sequence_number,
                              uint8_t& flags) {
    uint16_t length_field = 0;
    if (!CheckUartFrameStructure(buffer, buffer_size, length_field)) {
        return false;
    }
    return ParseUartFrameBody(
        buffer, length_field, msg_type, payload_out, payload_size, sequence_number, flags);
}

int FindFrameStart(const uint8_t* buffer, size_t buffer_size) {
    if (!buffer || buffer_size < UART_FRAME_OVERHEAD) {
        return -1;
    }

    for (size_t i = 0; i + UART_FRAME_OVERHEAD <= buffer_size; ++i) {
        if (buffer[i] == UART_START_BYTE) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

size_t GetFrameLength(const uint8_t* buffer, size_t buffer_size) {
    if (!buffer || buffer_size < UART_FRAME_OVERHEAD) {
        return 0;
    }

    if (buffer[0] != UART_START_BYTE) {
        return 0;
    }

    const uint16_t length_field =
        static_cast<uint16_t>(buffer[1]) | (static_cast<uint16_t>(buffer[2]) << 8);

    if (length_field < kBodyFixedSize || length_field > UART_MAX_PAYLOAD + kBodyFixedSize) {
        return 0;
    }

    return kHeaderSize + length_field + 1;
}

void DumpPacket(const char* tag, const uint8_t* data, size_t length) {
#if WAVEX_UART_DEBUG_LEVEL >= UART_LOG_DUMP
    if (!data || length == 0) {
        UART_LOGI(tag ? tag : "uartpkt", "<empty packet>");
        return;
    }

    constexpr size_t bytes_per_line = 16;
    for (size_t i = 0; i < length; i += bytes_per_line) {
        char line[bytes_per_line * 3 + 16];
        size_t pos = 0;
        pos += std::snprintf(&line[pos], sizeof(line) - pos, "%04zx:", i);
        for (size_t j = 0; j < bytes_per_line && (i + j) < length; ++j) {
            pos += std::snprintf(&line[pos], sizeof(line) - pos, " %02X", data[i + j]);
        }
        UART_LOGI(tag ? tag : "uartpkt", "%s", line);
    }
#else
    (void)tag;
    (void)data;
    (void)length;
#endif
}

}  // namespace UartProtocol
}  // namespace WaveX
