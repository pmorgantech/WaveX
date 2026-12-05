#include "uart_protocol.h"

#include <gtest/gtest.h>

#include "../utils/test_helpers.h"

#include <cstring>
#include <vector>

using namespace WaveX::UartProtocol;
using namespace WaveX::Test;

class UartProtocolTest : public ::testing::Test {
   protected:
    void SetUp() override { buffer_.resize(4096); }

    std::vector<uint8_t> buffer_;
};

// Test packet creation with empty payload
TEST_F(UartProtocolTest, CreatePacketEmptyPayload) {
    uint8_t msg_type = 0x12;  // MSG_HEARTBEAT
    uint16_t sequence = 0x1234;
    uint8_t flags = 0;

    size_t result =
        CreateUartPacket(buffer_.data(), buffer_.size(), msg_type, nullptr, 0, sequence, flags);

    EXPECT_GT(result, 0);
    EXPECT_EQ(result, UART_FRAME_OVERHEAD);
    EXPECT_EQ(buffer_[0], UART_START_BYTE);
    EXPECT_EQ(buffer_[result - 1], UART_END_BYTE);
}

// Test packet creation with payload
TEST_F(UartProtocolTest, CreatePacketWithPayload) {
    uint8_t msg_type = 0x01;  // MSG_CONTROL_CHANGE
    uint16_t sequence = 0x5678;
    uint8_t flags = 0;

    struct {
        uint8_t parameter;
        uint8_t channel;
        uint16_t value;
    } payload = {0x01, 0x02, 0x1234};

    size_t result = CreateUartPacket(
        buffer_.data(), buffer_.size(), msg_type, &payload, sizeof(payload), sequence, flags);

    EXPECT_GT(result, 0);
    EXPECT_EQ(result, UART_FRAME_OVERHEAD + sizeof(payload));
    EXPECT_EQ(buffer_[0], UART_START_BYTE);
    EXPECT_EQ(buffer_[result - 1], UART_END_BYTE);
}

// Test packet parsing
TEST_F(UartProtocolTest, ParsePacket) {
    uint8_t msg_type = 0x12;
    uint16_t sequence = 0xABCD;
    uint8_t flags = UART_FLAG_ACK;

    struct {
        uint32_t uptime_ms;
        uint32_t rx_total;
    } payload = {1000, 5000};

    size_t created = CreateUartPacket(
        buffer_.data(), buffer_.size(), msg_type, &payload, sizeof(payload), sequence, flags);

    ASSERT_GT(created, 0);

    uint8_t parsed_type;
    uint8_t parsed_flags;
    uint16_t parsed_seq;
    std::vector<uint8_t> parsed_payload(sizeof(payload));
    size_t parsed_payload_size = parsed_payload.size();

    bool result = ParseUartPacket(buffer_.data(),
                                  created,
                                  parsed_type,
                                  parsed_payload.data(),
                                  parsed_payload_size,
                                  parsed_seq,
                                  parsed_flags);

    EXPECT_TRUE(result);
    EXPECT_EQ(parsed_type, msg_type);
    EXPECT_EQ(parsed_seq, sequence);
    EXPECT_EQ(parsed_flags, flags);
    EXPECT_EQ(parsed_payload_size, sizeof(payload));
    EXPECT_EQ(memcmp(parsed_payload.data(), &payload, sizeof(payload)), 0);
}

// Test frame validation
TEST_F(UartProtocolTest, ValidateFrame) {
    uint8_t msg_type = 0x12;
    uint16_t sequence = 0x0001;

    size_t created =
        CreateUartPacket(buffer_.data(), buffer_.size(), msg_type, nullptr, 0, sequence, 0);

    ASSERT_GT(created, 0);

    EXPECT_TRUE(ValidateUartFrame(buffer_.data(), created));
}

// Test invalid frame detection (wrong start byte)
TEST_F(UartProtocolTest, ValidateFrameInvalidStart) {
    uint8_t msg_type = 0x12;
    uint16_t sequence = 0x0001;

    size_t created =
        CreateUartPacket(buffer_.data(), buffer_.size(), msg_type, nullptr, 0, sequence, 0);

    ASSERT_GT(created, 0);

    buffer_[0] = 0xFF;  // Corrupt start byte
    EXPECT_FALSE(ValidateUartFrame(buffer_.data(), created));
}

// Test invalid frame detection (wrong end byte)
TEST_F(UartProtocolTest, ValidateFrameInvalidEnd) {
    uint8_t msg_type = 0x12;
    uint16_t sequence = 0x0001;

    size_t created =
        CreateUartPacket(buffer_.data(), buffer_.size(), msg_type, nullptr, 0, sequence, 0);

    ASSERT_GT(created, 0);

    buffer_[created - 1] = 0xFF;  // Corrupt end byte
    EXPECT_FALSE(ValidateUartFrame(buffer_.data(), created));
}

// Test invalid frame detection (wrong CRC)
TEST_F(UartProtocolTest, ValidateFrameInvalidCRC) {
    uint8_t msg_type = 0x12;
    uint16_t sequence = 0x0001;

    size_t created =
        CreateUartPacket(buffer_.data(), buffer_.size(), msg_type, nullptr, 0, sequence, 0);

    ASSERT_GT(created, 0);

    buffer_[created - 3] ^= 0xFF;  // Corrupt CRC
    EXPECT_FALSE(ValidateUartFrame(buffer_.data(), created));
}

// Test frame too small
TEST_F(UartProtocolTest, ValidateFrameTooSmall) {
    EXPECT_FALSE(ValidateUartFrame(buffer_.data(), UART_FRAME_OVERHEAD - 1));
}

// Test FindFrameStart
TEST_F(UartProtocolTest, FindFrameStart) {
    // Create a packet
    size_t created = CreateUartPacket(buffer_.data(), buffer_.size(), 0x12, nullptr, 0, 0x0001, 0);

    ASSERT_GT(created, 0);

    // Add some garbage before the frame
    std::vector<uint8_t> test_buffer(created + 10);
    test_buffer[0] = 0x00;
    test_buffer[1] = 0xFF;
    memcpy(&test_buffer[2], buffer_.data(), created);

    int start_pos = FindFrameStart(test_buffer.data(), test_buffer.size());
    EXPECT_EQ(start_pos, 2);
}

// Test FindFrameStart with no valid frame
TEST_F(UartProtocolTest, FindFrameStartNotFound) {
    std::vector<uint8_t> test_buffer(100, 0xFF);
    int start_pos = FindFrameStart(test_buffer.data(), test_buffer.size());
    EXPECT_LT(start_pos, 0);
}

// Test GetFrameLength
TEST_F(UartProtocolTest, GetFrameLength) {
    uint8_t msg_type = 0x12;
    size_t payload_size = 10;
    std::vector<uint8_t> payload(payload_size, 0xAA);

    size_t created = CreateUartPacket(
        buffer_.data(), buffer_.size(), msg_type, payload.data(), payload_size, 0x0001, 0);

    ASSERT_GT(created, 0);

    size_t frame_length = GetFrameLength(buffer_.data(), buffer_.size());
    EXPECT_EQ(frame_length, created);
}

// Test sequence number wraparound
TEST_F(UartProtocolTest, SequenceWraparound) {
    uint16_t sequences[] = {0xFFFF, 0x0000, 0x0001};

    for (auto seq: sequences) {
        size_t created = CreateUartPacket(buffer_.data(), buffer_.size(), 0x12, nullptr, 0, seq, 0);

        ASSERT_GT(created, 0);

        uint8_t parsed_type;
        uint8_t parsed_flags;
        uint16_t parsed_seq;
        std::vector<uint8_t> parsed_payload(1);
        size_t parsed_payload_size = 0;

        bool result = ParseUartPacket(buffer_.data(),
                                      created,
                                      parsed_type,
                                      parsed_payload.data(),
                                      parsed_payload_size,
                                      parsed_seq,
                                      parsed_flags);

        EXPECT_TRUE(result);
        EXPECT_EQ(parsed_seq, seq);
    }
}

// Test flags encoding/decoding
TEST_F(UartProtocolTest, FlagsEncoding) {
    uint8_t flags[] = {0, UART_FLAG_ACK, UART_FLAG_NACK, UART_FLAG_ACK | UART_FLAG_NACK};

    for (auto flag: flags) {
        size_t created =
            CreateUartPacket(buffer_.data(), buffer_.size(), 0x12, nullptr, 0, 0x0001, flag);

        ASSERT_GT(created, 0);

        uint8_t parsed_type;
        uint8_t parsed_flags;
        uint16_t parsed_seq;
        std::vector<uint8_t> parsed_payload(1);
        size_t parsed_payload_size = 0;

        bool result = ParseUartPacket(buffer_.data(),
                                      created,
                                      parsed_type,
                                      parsed_payload.data(),
                                      parsed_payload_size,
                                      parsed_seq,
                                      parsed_flags);

        EXPECT_TRUE(result);
        EXPECT_EQ(parsed_flags, flag);
    }
}

// Test maximum payload size - and that the max-size frame round-trips
// byte-exact (previously only "result > 0" was checked, so a frame that
// truncated or corrupted the payload at the boundary still passed).
TEST_F(UartProtocolTest, MaximumPayloadSize) {
    std::vector<uint8_t> large_payload(UART_MAX_PAYLOAD);
    for (size_t i = 0; i < large_payload.size(); ++i) {
        large_payload[i] = static_cast<uint8_t>(i * 31 + 7);  // non-repeating pattern
    }

    size_t result = CreateUartPacket(buffer_.data(),
                                     buffer_.size(),
                                     0x12,
                                     large_payload.data(),
                                     large_payload.size(),
                                     0x0001,
                                     0);

    ASSERT_EQ(result, UART_FRAME_OVERHEAD + UART_MAX_PAYLOAD);
    EXPECT_EQ(buffer_[0], UART_START_BYTE);
    EXPECT_EQ(buffer_[result - 1], UART_END_BYTE);

    uint8_t parsed_type;
    uint8_t parsed_flags;
    uint16_t parsed_seq;
    std::vector<uint8_t> parsed_payload(UART_MAX_PAYLOAD);
    size_t parsed_payload_size = parsed_payload.size();
    ASSERT_TRUE(ParseUartPacket(buffer_.data(),
                                result,
                                parsed_type,
                                parsed_payload.data(),
                                parsed_payload_size,
                                parsed_seq,
                                parsed_flags));
    EXPECT_EQ(parsed_payload_size, UART_MAX_PAYLOAD);
    EXPECT_EQ(memcmp(parsed_payload.data(), large_payload.data(), UART_MAX_PAYLOAD), 0);
}

// Test payload size exceeds maximum
TEST_F(UartProtocolTest, PayloadExceedsMaximum) {
    std::vector<uint8_t> too_large_payload(UART_MAX_PAYLOAD + 1, 0xAA);

    size_t result = CreateUartPacket(buffer_.data(),
                                     buffer_.size(),
                                     0x12,
                                     too_large_payload.data(),
                                     too_large_payload.size(),
                                     0x0001,
                                     0);

    EXPECT_EQ(result, 0);
}

// Test buffer too small
TEST_F(UartProtocolTest, BufferTooSmall) {
    uint8_t msg_type = 0x12;
    std::vector<uint8_t> payload(100, 0xAA);
    std::vector<uint8_t> small_buffer(10);  // Too small

    size_t result = CreateUartPacket(small_buffer.data(),
                                     small_buffer.size(),
                                     msg_type,
                                     payload.data(),
                                     payload.size(),
                                     0x0001,
                                     0);

    EXPECT_EQ(result, 0);
}

// Test CRC calculation consistency
TEST_F(UartProtocolTest, CRCConsistency) {
    const uint8_t test_data[] = "Hello, World!";
    size_t data_len = sizeof(test_data) - 1;  // Exclude null terminator

    uint16_t crc1 = CalculateUartCrc(test_data, data_len);
    uint16_t crc2 = CalculateUartCrc(test_data, data_len);

    EXPECT_EQ(crc1, crc2);
}

// Test CRC with different data produces different CRC
TEST_F(UartProtocolTest, CRCDifferentData) {
    const uint8_t data1[] = "Hello";
    const uint8_t data2[] = "World";

    uint16_t crc1 = CalculateUartCrc(data1, sizeof(data1) - 1);
    uint16_t crc2 = CalculateUartCrc(data2, sizeof(data2) - 1);

    EXPECT_NE(crc1, crc2);
}

// Test CRC with empty data
TEST_F(UartProtocolTest, CRCEmptyData) {
    uint16_t crc = CalculateUartCrc(nullptr, 0);
    EXPECT_EQ(crc, 0);
}

// Known-answer vectors pin the actual CRC variant (CRC-16/CCITT-FALSE).
// Consistency checks above pass for any hash; only fixed expected values
// catch a changed polynomial, init value, or bit order - which on this link
// would mean the two MCUs silently rejecting every frame from each other.
TEST_F(UartProtocolTest, CRCKnownAnswers) {
    const uint8_t check[] = "123456789";
    EXPECT_EQ(CalculateUartCrc(check, sizeof(check) - 1), 0x29B1);  // published check value

    const CRCTestVectors::TestVector* vectors = CRCTestVectors::GetTestVectors();
    for (size_t i = 0; i < CRCTestVectors::GetTestVectorCount(); ++i) {
        EXPECT_EQ(CalculateUartCrc(vectors[i].data, vectors[i].length), vectors[i].expected_crc)
            << "vector " << i;
    }
}

// A corrupted length field must fail validation (the frame's byte count no
// longer matches), not read a CRC from the wrong offset and "pass".
TEST_F(UartProtocolTest, ValidateFrameRejectsCorruptedLengthField) {
    size_t created = CreateUartPacket(buffer_.data(), buffer_.size(), 0x12, nullptr, 0, 0x0001, 0);
    ASSERT_GT(created, 0u);

    buffer_[1] ^= 0x04;  // low byte of the length field
    EXPECT_FALSE(ValidateUartFrame(buffer_.data(), created));
}

// A frame cut short by even one byte (a DMA window boundary, a dropped
// byte) must be rejected outright.
TEST_F(UartProtocolTest, ValidateFrameRejectsTruncatedFrame) {
    std::vector<uint8_t> payload(20, 0x3C);
    size_t created = CreateUartPacket(
        buffer_.data(), buffer_.size(), 0x12, payload.data(), payload.size(), 0x0001, 0);
    ASSERT_GT(created, 0u);

    EXPECT_FALSE(ValidateUartFrame(buffer_.data(), created - 1));
}

// GetFrameLength must refuse to derive a length from anything that cannot
// begin a frame: no start byte, an impossible length field, or a window too
// small to hold the minimum frame. The scanner uses 0 as its "not a frame
// boundary" signal, so a wrong non-zero answer here desyncs the stream.
TEST_F(UartProtocolTest, GetFrameLengthRejectsNonFrames) {
    size_t created = CreateUartPacket(buffer_.data(), buffer_.size(), 0x12, nullptr, 0, 0x0001, 0);
    ASSERT_GT(created, 0u);

    // Window smaller than the minimum frame.
    EXPECT_EQ(GetFrameLength(buffer_.data(), UART_FRAME_OVERHEAD - 1), 0u);
    EXPECT_EQ(GetFrameLength(nullptr, 4096), 0u);

    // Wrong start byte.
    uint8_t bad_start[UART_FRAME_OVERHEAD] = {0};
    EXPECT_EQ(GetFrameLength(bad_start, sizeof(bad_start)), 0u);

    // Start byte with an impossible length field (larger than any frame).
    uint8_t bogus_len[UART_FRAME_OVERHEAD] = {UART_START_BYTE, 0xFF, 0xFF};
    EXPECT_EQ(GetFrameLength(bogus_len, sizeof(bogus_len)), 0u);

    // Start byte with a length field below the fixed body size.
    uint8_t tiny_len[UART_FRAME_OVERHEAD] = {UART_START_BYTE, 0x01, 0x00};
    EXPECT_EQ(GetFrameLength(tiny_len, sizeof(tiny_len)), 0u);
}

// FindFrameStart on a window too small to hold a frame must give up, not
// report a start it can never complete.
TEST_F(UartProtocolTest, FindFrameStartWindowTooSmall) {
    uint8_t tiny[UART_FRAME_OVERHEAD - 1];
    memset(tiny, UART_START_BYTE, sizeof(tiny));
    EXPECT_LT(FindFrameStart(tiny, sizeof(tiny)), 0);
    EXPECT_LT(FindFrameStart(nullptr, 4096), 0);
}

// Empty-payload frame parsed with a zero-capacity (null) destination: legal,
// and must report zero payload bytes.
TEST_F(UartProtocolTest, ParseEmptyPayloadWithNullDestination) {
    size_t created = CreateUartPacket(buffer_.data(), buffer_.size(), 0x12, nullptr, 0, 0x0042, 0);
    ASSERT_GT(created, 0u);

    uint8_t parsed_type;
    uint8_t parsed_flags;
    uint16_t parsed_seq;
    size_t capacity = 0;
    ASSERT_TRUE(ParseUartPacket(
        buffer_.data(), created, parsed_type, nullptr, capacity, parsed_seq, parsed_flags));
    EXPECT_EQ(capacity, 0u);
    EXPECT_EQ(parsed_type, 0x12);
    EXPECT_EQ(parsed_seq, 0x0042);
}

// Test round-trip: create -> parse -> verify
TEST_F(UartProtocolTest, RoundTrip) {
    struct {
        uint32_t value1;
        uint16_t value2;
        uint8_t value3;
    } original_payload = {0x12345678, 0xABCD, 0x42};

    size_t created = CreateUartPacket(buffer_.data(),
                                      buffer_.size(),
                                      0x12,
                                      &original_payload,
                                      sizeof(original_payload),
                                      0x1234,
                                      UART_FLAG_ACK);

    ASSERT_GT(created, 0);

    uint8_t parsed_type;
    uint8_t parsed_flags;
    uint16_t parsed_seq;
    decltype(original_payload) parsed_payload;
    size_t parsed_payload_size = sizeof(parsed_payload);

    bool result = ParseUartPacket(buffer_.data(),
                                  created,
                                  parsed_type,
                                  reinterpret_cast<uint8_t*>(&parsed_payload),
                                  parsed_payload_size,
                                  parsed_seq,
                                  parsed_flags);

    EXPECT_TRUE(result);
    EXPECT_EQ(parsed_type, 0x12);
    EXPECT_EQ(parsed_seq, 0x1234);
    EXPECT_EQ(parsed_flags, UART_FLAG_ACK);
    EXPECT_EQ(parsed_payload_size, sizeof(original_payload));
    EXPECT_EQ(memcmp(&parsed_payload, &original_payload, sizeof(original_payload)), 0);
}

// UartTxTimeoutMs (dma-timing-review-2026-07-03.md Finding 2): a transmit
// timeout must always exceed the frame's own wire time.
TEST_F(UartProtocolTest, TxTimeoutAlwaysExceedsWireTime) {
    // Wire time = frame_bytes * 10 bits / baud. The timeout must clear it
    // for every frame size up to the protocol maximum.
    constexpr uint32_t kBaud = 2'000'000;
    for (size_t frame = 1; frame <= UART_MAX_PAYLOAD + UART_FRAME_OVERHEAD; frame += 97) {
        double wire_ms = static_cast<double>(frame) * 10.0 * 1000.0 / kBaud;
        EXPECT_GT(static_cast<double>(UartTxTimeoutMs(frame, kBaud)), wire_ms) << "frame=" << frame;
    }
}

// The regression this guards against: a max-size frame at 2 Mbaud has
// 10.29ms of wire time - MORE than the old fixed 10ms timeout, which made
// such frames deterministically un-sendable (mid-frame abort + retry storm).
TEST_F(UartProtocolTest, TxTimeoutMaxFrameExceedsOldFixedTimeout) {
    constexpr size_t kMaxFrame = UART_MAX_PAYLOAD + UART_FRAME_OVERHEAD;  // 2058
    constexpr uint32_t kBaud = 2'000'000;
    constexpr uint32_t kOldFixedTimeoutMs = 10;

    // Documents the old bug: the max frame's wire time really does exceed
    // the old fixed timeout...
    double max_frame_wire_ms = static_cast<double>(kMaxFrame) * 10.0 * 1000.0 / kBaud;
    EXPECT_GT(max_frame_wire_ms, static_cast<double>(kOldFixedTimeoutMs));

    // ...and the derived timeout clears it.
    EXPECT_GT(UartTxTimeoutMs(kMaxFrame, kBaud), kOldFixedTimeoutMs);
    EXPECT_GT(static_cast<double>(UartTxTimeoutMs(kMaxFrame, kBaud)), max_frame_wire_ms);
}

// Small control frames (heartbeat ~26B, meter ~18B) keep short timeouts -
// the derived value must not balloon the main-loop blocking bound for the
// common case.
TEST_F(UartProtocolTest, TxTimeoutSmallFramesStaySmall) {
    constexpr uint32_t kBaud = 2'000'000;
    EXPECT_LE(UartTxTimeoutMs(32, kBaud), 4u);
    EXPECT_LE(UartTxTimeoutMs(128, kBaud), 5u);
}

// Review H5: payload_size is in/out (destination capacity on entry). A
// frame whose payload exceeds the caller's buffer must be rejected, not
// copied past the end and not silently truncated.
TEST_F(UartProtocolTest, ParseRejectsPayloadLargerThanDestination) {
    std::vector<uint8_t> payload(100, 0x5C);
    size_t created = CreateUartPacket(
        buffer_.data(), buffer_.size(), 0x12, payload.data(), payload.size(), 0x0001, 0);
    ASSERT_GT(created, 0u);

    uint8_t parsed_type;
    uint8_t parsed_flags;
    uint16_t parsed_seq;
    uint8_t small_dest[50];

    size_t capacity = sizeof(small_dest);
    EXPECT_FALSE(ParseUartPacket(
        buffer_.data(), created, parsed_type, small_dest, capacity, parsed_seq, parsed_flags));

    uint8_t big_dest[100];
    capacity = sizeof(big_dest);
    ASSERT_TRUE(ParseUartPacket(
        buffer_.data(), created, parsed_type, big_dest, capacity, parsed_seq, parsed_flags));
    EXPECT_EQ(capacity, payload.size());
    EXPECT_EQ(memcmp(big_dest, payload.data(), payload.size()), 0);
}

TEST_F(UartProtocolTest, EveryPayloadLengthRoundTripsWithoutCrossingBufferBounds) {
    for (size_t size = 0; size <= UART_MAX_PAYLOAD; ++size) {
        SCOPED_TRACE(size);
        std::vector<uint8_t> payload(size);
        for (size_t i = 0; i < size; ++i)
            payload[i] = static_cast<uint8_t>((i * 73u + size) & 0xFFu);
        // Offset both buffers by one: framing cannot rely on native alignment.
        std::vector<uint8_t> frame(size + UART_FRAME_OVERHEAD + 2u, 0xCC);
        const size_t written = CreateUartPacket(frame.data() + 1,
                                                frame.size() - 2,
                                                0x57,
                                                payload.empty() ? nullptr : payload.data(),
                                                size,
                                                0x3210,
                                                UART_FLAG_PRIORITY);
        ASSERT_EQ(written, size + UART_FRAME_OVERHEAD);
        EXPECT_EQ(frame.front(), 0xCC);
        EXPECT_EQ(frame.back(), 0xCC);
        ASSERT_TRUE(ValidateUartFrame(frame.data() + 1, written));
        EXPECT_EQ(GetFrameLength(frame.data() + 1, written), written);

        std::vector<uint8_t> destination(size + 2u, 0xCC);
        uint8_t type = 0, flags = 0;
        uint16_t sequence = 0;
        size_t capacity = size;
        ASSERT_TRUE(ParseUartPacket(
            frame.data() + 1, written, type, destination.data() + 1, capacity, sequence, flags));
        EXPECT_EQ(capacity, size);
        EXPECT_EQ(type, 0x57);
        EXPECT_EQ(sequence, 0x3210);
        EXPECT_EQ(flags, UART_FLAG_PRIORITY);
        EXPECT_EQ(destination.front(), 0xCC);
        EXPECT_EQ(destination.back(), 0xCC);
        EXPECT_EQ(std::vector<uint8_t>(destination.begin() + 1, destination.end() - 1), payload);

        if (size > 0) {
            std::vector<uint8_t> too_small(size + 2u, 0xCC);
            const auto before = too_small;
            capacity = size - 1;
            EXPECT_FALSE(ParseUartPacket(
                frame.data() + 1, written, type, too_small.data() + 1, capacity, sequence, flags));
            EXPECT_EQ(too_small, before) << "a refused payload must not copy a prefix";
        }
    }
}

// The table CRC the link uses must equal the bit-at-a-time definition for
// every length and alignment; the boot timings compare the two as well.
TEST_F(UartProtocolTest, TableCrcMatchesBitwiseReference) {
    using WaveX::Protocol::ProtocolHandler;
    std::vector<uint8_t> data(UART_MAX_PAYLOAD + 8);
    uint32_t x = 0x12345678u;
    for (auto& b: data) {
        x = x * 1664525u + 1013904223u;
        b = static_cast<uint8_t>(x >> 24);
    }
    for (size_t offset = 0; offset < 4; ++offset) {
        for (size_t len = 0; len <= 300; ++len) {
            ASSERT_EQ(ProtocolHandler::CalculateWaveXCrc(data.data() + offset, len),
                      ProtocolHandler::CalculateWaveXCrcBitwise(data.data() + offset, len))
                << "offset " << offset << " len " << len;
        }
    }
    EXPECT_EQ(ProtocolHandler::CalculateWaveXCrc(data.data(), UART_MAX_PAYLOAD),
              ProtocolHandler::CalculateWaveXCrcBitwise(data.data(), UART_MAX_PAYLOAD));
}

// The validated parse yields exactly what the full parse does on a good
// frame, keeps every structural check, and skips only the CRC (callers have
// already checked it).
TEST_F(UartProtocolTest, ParseValidatedMatchesFullParseAndSkipsOnlyCrc) {
    const uint8_t payload[] = {1, 2, 3, 4, 5, 6, 7};
    const size_t created = CreateUartPacket(
        buffer_.data(), buffer_.size(), 0x21, payload, sizeof(payload), 0xBEEF, 0x02);
    ASSERT_GT(created, 0u);
    ASSERT_TRUE(ValidateUartFrame(buffer_.data(), created));

    uint8_t type_a = 0, type_b = 0, flags_a = 0, flags_b = 0;
    uint16_t seq_a = 0, seq_b = 0;
    uint8_t out_a[16] = {}, out_b[16] = {};
    size_t len_a = sizeof(out_a), len_b = sizeof(out_b);
    ASSERT_TRUE(ParseUartPacket(buffer_.data(), created, type_a, out_a, len_a, seq_a, flags_a));
    ASSERT_TRUE(
        ParseValidatedUartPacket(buffer_.data(), created, type_b, out_b, len_b, seq_b, flags_b));
    EXPECT_EQ(type_a, type_b);
    EXPECT_EQ(flags_a, flags_b);
    EXPECT_EQ(seq_a, seq_b);
    ASSERT_EQ(len_a, len_b);
    EXPECT_EQ(0, std::memcmp(out_a, out_b, len_a));

    // Corrupt the CRC: the full parse rejects, the validated parse does not.
    std::vector<uint8_t> bad_crc(buffer_.begin(), buffer_.begin() + created);
    bad_crc[created - 2] ^= 0xFF;
    len_a = sizeof(out_a);
    len_b = sizeof(out_b);
    EXPECT_FALSE(ParseUartPacket(bad_crc.data(), created, type_a, out_a, len_a, seq_a, flags_a));
    EXPECT_TRUE(
        ParseValidatedUartPacket(bad_crc.data(), created, type_b, out_b, len_b, seq_b, flags_b));

    // Structural damage is still rejected.
    std::vector<uint8_t> bad_end(buffer_.begin(), buffer_.begin() + created);
    bad_end[created - 1] ^= 0xFF;
    len_b = sizeof(out_b);
    EXPECT_FALSE(
        ParseValidatedUartPacket(bad_end.data(), created, type_b, out_b, len_b, seq_b, flags_b));
    len_b = sizeof(out_b);
    EXPECT_FALSE(ParseValidatedUartPacket(
        buffer_.data(), created - 1, type_b, out_b, len_b, seq_b, flags_b));
    size_t too_small = 3;
    EXPECT_FALSE(ParseValidatedUartPacket(
        buffer_.data(), created, type_b, out_b, too_small, seq_b, flags_b));
}
