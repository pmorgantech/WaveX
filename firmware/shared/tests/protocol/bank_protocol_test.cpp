#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include <array>
#include <cstring>
using namespace WaveX::Protocol;
TEST(BankProtocol, OperationsAndRetainedResultsRoundTrip) {
    std::array<uint8_t, 128> packet{};
    for (uint8_t op = BANK_GET; op <= BANK_PRELOAD; ++op) {
        BankOpMessage request;
        request.request_id = 123;
        request.revision = 456;
        request.op = op;
        request.slot = 127;
        request.track = 15;
        request.flags = BANK_CONFIRM_REPLACE;
        std::strcpy(request.name, "Live set");
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      packet.data(), packet.size(), MSG_BANK_OP, &request, sizeof(request)),
                  0u);
        BankOpMessage read;
        ASSERT_TRUE(ProtocolHandler::ParseMessage(packet.data(), MSG_BANK_OP, &read, sizeof(read)));
        EXPECT_EQ(std::memcmp(&read, &request, sizeof(read)), 0);
        EXPECT_TRUE(IsValidBankOp(read));
    }
    BankOpMessage portable;
    portable.request_id = 123;
    portable.op = BANK_SAVE_COPY;
    portable.flags = BANK_WITH_SAMPLES;
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  packet.data(), packet.size(), MSG_BANK_OP, &portable, sizeof(portable)),
              0u);
    BankOpMessage portable_read;
    ASSERT_TRUE(ProtocolHandler::ParseMessage(
        packet.data(), MSG_BANK_OP, &portable_read, sizeof(portable_read)));
    EXPECT_EQ(std::memcmp(&portable_read, &portable, sizeof(portable)), 0);
    EXPECT_TRUE(IsValidBankOp(portable_read));
    for (uint8_t error = BANK_OK; error <= BANK_BAD_SLOT; ++error) {
        BankStatusMessage status;
        status.request_id = 1;
        status.active_request_id = 2;
        status.completed_request_id = 3;
        status.busy = 1;
        status.active_op = BANK_STORE_COPY;
        status.completed_op = BANK_PRELOAD;
        status.error = error;
        status.loaded = status.occupied = 1;
        status.slot = 127;
        std::strcpy(status.name, "Night");
        std::strcpy(status.instrument, "Bass");
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      packet.data(), packet.size(), MSG_BANK_STATUS, &status, sizeof(status)),
                  0u);
        BankStatusMessage read;
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(packet.data(), MSG_BANK_STATUS, &read, sizeof(read)));
        EXPECT_EQ(std::memcmp(&read, &status, sizeof(read)), 0);
        EXPECT_TRUE(IsValidBankStatus(read));
    }
}
TEST(BankProtocol, RejectsInvalidBoundsFlagsAndStatus) {
    BankOpMessage op;
    EXPECT_FALSE(IsValidBankOp(op));
    op.request_id = 1;
    EXPECT_TRUE(IsValidBankOp(op));
    op.slot = 128;
    EXPECT_FALSE(IsValidBankOp(op));
    op.slot = 0;
    op.track = 16;
    EXPECT_FALSE(IsValidBankOp(op));
    op.track = 0;
    op.flags = 2;
    EXPECT_FALSE(IsValidBankOp(op));
    op.op = BANK_SAVE_COPY;
    EXPECT_TRUE(IsValidBankOp(op));
    op.flags = 0;
    op.op = BANK_PRELOAD + 1;
    EXPECT_FALSE(IsValidBankOp(op));
    BankStatusMessage status;
    status.request_id = 1;
    EXPECT_TRUE(IsValidBankStatus(status));
    status.occupied = 1;
    EXPECT_FALSE(IsValidBankStatus(status));
    status.loaded = 1;
    status.busy = 1;
    EXPECT_FALSE(IsValidBankStatus(status));
    status.active_request_id = 2;
    status.active_op = BANK_RECALL;
    EXPECT_TRUE(IsValidBankStatus(status));
    std::memset(status.instrument, 'x', sizeof(status.instrument));
    EXPECT_FALSE(IsValidBankStatus(status));
}

TEST(BankProtocol, MidiProgramRoundTripAndBounds) {
    std::array<uint8_t, 128> packet{};
    for (uint8_t program: {uint8_t{0}, uint8_t{127}}) {
        MidiProgramMessage request(program, 15), read;
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      packet.data(), packet.size(), MSG_MIDI_PROGRAM, &request, sizeof(request)),
                  0u);
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(packet.data(), MSG_MIDI_PROGRAM, &read, sizeof(read)));
        EXPECT_EQ(std::memcmp(&read, &request, sizeof(read)), 0);
        EXPECT_TRUE(IsValidMidiProgram(read));
    }
    MidiProgramMessage invalid(128, 0);
    EXPECT_FALSE(IsValidMidiProgram(invalid));
    invalid = MidiProgramMessage(0, 16);
    EXPECT_FALSE(IsValidMidiProgram(invalid));
    invalid = MidiProgramMessage(0, 0);
    invalid.reserved = 1;
    EXPECT_FALSE(IsValidMidiProgram(invalid));
    BankStatusMessage status;
    status.request_id = status.completed_request_id = 1;
    status.completed_op = BANK_PROGRAM_RECALL;
    EXPECT_TRUE(IsValidBankStatus(status));
    BankOpMessage op;
    op.request_id = 1;
    op.op = BANK_PROGRAM_RECALL;  // UI must not bypass recall confirmation
    EXPECT_FALSE(IsValidBankOp(op));
}

TEST(BankProtocol, SlotTransfersRoundTripAndRejectInvalidFields) {
    std::array<uint8_t, 128> packet{};
    for (uint8_t op: {BANK_COPY_SLOT, BANK_MOVE_SLOT}) {
        BankSlotOpMessage request, read;
        request.request_id = 123;
        request.revision = 456;
        request.op = op;
        request.source_slot = 127;
        request.destination_slot = 0;
        request.flags = BANK_CONFIRM_REPLACE;
        std::strcpy(request.name, "Reordered kit");
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      packet.data(), packet.size(), MSG_BANK_SLOT_OP, &request, sizeof(request)),
                  0u);
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(packet.data(), MSG_BANK_SLOT_OP, &read, sizeof(read)));
        EXPECT_EQ(std::memcmp(&read, &request, sizeof(read)), 0);
        EXPECT_TRUE(IsValidBankSlotOp(read));
        BankStatusMessage status;
        status.request_id = status.completed_request_id = 1;
        status.completed_op = op;
        EXPECT_TRUE(IsValidBankStatus(status));
    }
    BankSlotOpMessage request;
    EXPECT_FALSE(IsValidBankSlotOp(request));
    request.request_id = 1;
    EXPECT_TRUE(IsValidBankSlotOp(request));
    request.source_slot = 128;
    EXPECT_FALSE(IsValidBankSlotOp(request));
    request.source_slot = 0;
    request.destination_slot = 128;
    EXPECT_FALSE(IsValidBankSlotOp(request));
    request.destination_slot = 1;
    request.flags = 2;
    EXPECT_FALSE(IsValidBankSlotOp(request));
    request.flags = 0;
    request.op = BANK_PROGRAM_RECALL;
    EXPECT_FALSE(IsValidBankSlotOp(request));
    request.op = BANK_MOVE_SLOT + 1;
    EXPECT_FALSE(IsValidBankSlotOp(request));
}

TEST(BankProtocol, ImportRoundTripsAndRejectsInvalidFields) {
    std::array<uint8_t, 128> packet{};
    for (uint8_t op: {BANK_IMPORT_ADD, BANK_IMPORT_REPLACE}) {
        BankImportMessage request, read;
        request.request_id = 77;
        request.revision = 9;
        request.op = op;
        request.flags = BANK_CONFIRM_REPLACE;
        request.selection[0] = 1u;
        request.selection[3] = 0x80000000u;  // slot 127
        ASSERT_TRUE(IsValidBankImport(request));
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      packet.data(), packet.size(), MSG_BANK_IMPORT, &request, sizeof(request)),
                  0u);
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(packet.data(), MSG_BANK_IMPORT, &read, sizeof(read)));
        EXPECT_EQ(std::memcmp(&read, &request, sizeof(read)), 0);
        BankStatusMessage status;
        status.request_id = status.completed_request_id = 1;
        status.completed_op = op;
        status.error = BANK_POOL_FULL;
        EXPECT_TRUE(IsValidBankStatus(status));
    }
    BankImportMessage request;
    request.request_id = 1;
    EXPECT_FALSE(IsValidBankImport(request));  // empty selection
    request.selection[2] = 4u;
    EXPECT_TRUE(IsValidBankImport(request));
    request.request_id = 0;
    EXPECT_FALSE(IsValidBankImport(request));
    request.request_id = 1;
    request.flags = BANK_WITH_SAMPLES;
    EXPECT_FALSE(IsValidBankImport(request));
    request.flags = 0;
    request.reserved[1] = 1;
    EXPECT_FALSE(IsValidBankImport(request));
    request.reserved[1] = 0;
    for (uint8_t op:
         {uint8_t{BANK_RECALL}, uint8_t{BANK_MOVE_SLOT}, uint8_t{BANK_IMPORT_ALL + 1}}) {
        request.op = op;
        EXPECT_FALSE(IsValidBankImport(request));
    }
    BankStatusMessage status;
    status.request_id = status.completed_request_id = 1;
    status.completed_op = BANK_EXPORT + 1;
    EXPECT_FALSE(IsValidBankStatus(status));
    status.completed_op = BANK_GET;
    status.error = BANK_PARTIAL + 1;
    EXPECT_FALSE(IsValidBankStatus(status));
    // Replace complete set takes no selection and needs one.
    BankImportMessage all;
    all.request_id = 3;
    all.op = BANK_IMPORT_ALL;
    all.flags = BANK_CONFIRM_REPLACE;
    EXPECT_TRUE(IsValidBankImport(all));
    all.selection[0] = 1;
    EXPECT_FALSE(IsValidBankImport(all));
    EXPECT_STREQ(MessageTypeName(MSG_BANK_IMPORT), "BANK_IMPORT");
}

TEST(BankProtocol, ImportResultRoundTripsAndChecksDestinations) {
    BankImportResultMessage result, read;
    result.request_id = 5;
    result.destination[0] = 1;
    result.destination[127] = 127;
    result.moved = 1;
    result.needed_bytes = 4096;
    result.available_bytes = 1u << 24;
    result.new_samples = 1;
    result.free_samples = 1000;
    ASSERT_TRUE(IsValidBankImportResult(result));
    std::array<uint8_t, 256> packet{};
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  packet.data(), packet.size(), MSG_BANK_IMPORT_RESULT, &result, sizeof(result)),
              0u);
    ASSERT_TRUE(
        ProtocolHandler::ParseMessage(packet.data(), MSG_BANK_IMPORT_RESULT, &read, sizeof(read)));
    EXPECT_EQ(std::memcmp(&read, &result, sizeof(read)), 0);
    auto bad = result;
    bad.destination[5] = 128;
    EXPECT_FALSE(IsValidBankImportResult(bad));
    bad = result;
    bad.error = BANK_NO_MEMORY;  // a failed import places nothing
    EXPECT_FALSE(IsValidBankImportResult(bad));
    bad.destination[0] = bad.destination[127] = BANK_IMPORT_NONE;
    bad.moved = 0;
    EXPECT_TRUE(IsValidBankImportResult(bad));
    bad = result;
    bad.op = BANK_RECALL;
    EXPECT_FALSE(IsValidBankImportResult(bad));
    // A partial complete-set load lists what it placed, at the same numbers.
    auto partial = result;
    partial.op = BANK_IMPORT_ALL;
    partial.error = BANK_PARTIAL;
    EXPECT_FALSE(IsValidBankImportResult(partial));  // slot 0 -> 1 is a move
    partial.destination[0] = BANK_IMPORT_NONE;
    partial.moved = 0;
    EXPECT_TRUE(IsValidBankImportResult(partial));
    partial.op = BANK_IMPORT_ADD;  // only a complete set can be partial
    EXPECT_FALSE(IsValidBankImportResult(partial));
    EXPECT_STREQ(MessageTypeName(MSG_BANK_IMPORT_RESULT), "BANK_IMPORT_RESULT");
}

TEST(BankProtocol, ExportRoundTripsAndRequiresATerminatedName) {
    BankExportMessage request, read;
    request.request_id = 11;
    request.revision = 2;
    request.selection[1] = 0x10u;  // Pool slot 36
    std::strcpy(request.name, "Gig set");
    ASSERT_TRUE(IsValidBankExport(request));
    std::array<uint8_t, 128> packet{};
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  packet.data(), packet.size(), MSG_BANK_EXPORT, &request, sizeof(request)),
              0u);
    ASSERT_TRUE(ProtocolHandler::ParseMessage(packet.data(), MSG_BANK_EXPORT, &read, sizeof(read)));
    EXPECT_EQ(std::memcmp(&read, &request, sizeof(read)), 0);
    auto bad = request;
    bad.name[0] = 0;
    EXPECT_FALSE(IsValidBankExport(bad));
    bad = request;
    std::memset(bad.name, 'x', sizeof(bad.name));
    EXPECT_FALSE(IsValidBankExport(bad));
    bad = request;
    bad.reserved[2] = 1;
    EXPECT_FALSE(IsValidBankExport(bad));
    bad = request;
    bad.request_id = 0;
    EXPECT_FALSE(IsValidBankExport(bad));
    BankStatusMessage status;
    status.request_id = status.completed_request_id = 1;
    status.completed_op = BANK_EXPORT;
    EXPECT_TRUE(IsValidBankStatus(status));
    EXPECT_STREQ(MessageTypeName(MSG_BANK_EXPORT), "BANK_EXPORT");
}

TEST(BankProtocol, MapOperationsAndStatusRoundTripAndBounds) {
    std::array<uint8_t, 128> packet{};
    for (uint8_t op = BANK_MAP_GET; op <= BANK_MAP_CLEAR; ++op) {
        BankMapOpMessage request, read;
        request.request_id = 123;
        request.revision = 456;
        request.number = 16383;
        request.op = op;
        ASSERT_TRUE(IsValidBankMapOp(request));
        ASSERT_GT(ProtocolHandler::CreatePacket(
                      packet.data(), packet.size(), MSG_BANK_MAP_OP, &request, sizeof(request)),
                  0u);
        ASSERT_TRUE(
            ProtocolHandler::ParseMessage(packet.data(), MSG_BANK_MAP_OP, &read, sizeof(read)));
        EXPECT_EQ(std::memcmp(&request, &read, sizeof(read)), 0);
    }
    BankMapStatusMessage status, read;
    status.request_id = 1;
    status.revision = 2;
    status.completed_request_id = 3;
    status.completed_op = BANK_MAP_ASSIGN;
    status.number = 16383;
    status.loaded = 1;
    status.count = 128;
    std::strcpy(status.name, "Mapped");
    std::strcpy(status.current, "Current");
    ASSERT_TRUE(IsValidBankMapStatus(status));
    ASSERT_GT(ProtocolHandler::CreatePacket(
                  packet.data(), packet.size(), MSG_BANK_MAP_STATUS, &status, sizeof(status)),
              0u);
    ASSERT_TRUE(
        ProtocolHandler::ParseMessage(packet.data(), MSG_BANK_MAP_STATUS, &read, sizeof(read)));
    EXPECT_EQ(std::memcmp(&status, &read, sizeof(read)), 0);
    status.count = 129;
    EXPECT_FALSE(IsValidBankMapStatus(status));
    BankMapOpMessage invalid;
    EXPECT_FALSE(IsValidBankMapOp(invalid));
    invalid.request_id = 1;
    invalid.number = 16384;
    EXPECT_FALSE(IsValidBankMapOp(invalid));
    invalid.number = 0;
    invalid.reserved = 1;
    EXPECT_FALSE(IsValidBankMapOp(invalid));
}
