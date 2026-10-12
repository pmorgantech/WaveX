#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include <array>
#include <cstring>
using namespace WaveX::Protocol;
TEST(BankProtocol, OperationsAndRetainedResultsRoundTrip) {
    std::array<uint8_t, 128> packet{};
    for (uint8_t op: {BANK_GET, BANK_NEW, BANK_OPEN, BANK_SAVE_COPY}) {
        BankOpMessage request;
        request.request_id = 123;
        request.revision = 456;
        request.op = op;
        request.slot = 127;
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
    for (uint8_t error = BANK_OK; error <= BANK_PRESET_FULL; ++error) {
        BankStatusMessage status;
        status.request_id = 1;
        status.active_request_id = 2;
        status.completed_request_id = 3;
        status.busy = 1;
        status.active_op = BANK_IMPORT_REPLACE;
        status.completed_op = BANK_IMPORT_ALL;
        status.error = error;
        status.loaded = status.occupied = 1;
        status.slot = 127;
        std::strcpy(status.name, "Night");
        std::strcpy(status.preset, "Bass");
        status.preset_type = 1;
        status.preset_refs = WaveX::kMaxPresetRefs;
        status.presets = 128;
        status.voices = 77;
        status.omitted = 3;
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
    op.reserved = 1;
    EXPECT_FALSE(IsValidBankOp(op));
    op.reserved = 0;
    op.flags = BANK_WITH_SAMPLES;
    EXPECT_FALSE(IsValidBankOp(op));  // WAV copies are Save copy only
    op.op = BANK_SAVE_COPY;
    EXPECT_TRUE(IsValidBankOp(op));
    op.flags = BANK_CONFIRM_REPLACE;
    EXPECT_FALSE(IsValidBankOp(op));  // no Bank op needs a confirm flag any more
    op.flags = 0;
    // Retired Track recall, Preload, Store/Clear copy and slot copy/move are no
    // longer requests, and the import/export ops have their own messages.
    for (uint8_t retired: {uint8_t{BANK_RETIRED_STORE_COPY},
                           uint8_t{BANK_RETIRED_CLEAR_COPY},
                           uint8_t{BANK_RETIRED_RECALL},
                           uint8_t{BANK_RETIRED_PRELOAD},
                           uint8_t{BANK_RETIRED_COPY_SLOT},
                           uint8_t{BANK_RETIRED_MOVE_SLOT},
                           uint8_t{BANK_IMPORT_ADD},
                           uint8_t{BANK_EXPORT}}) {
        op.op = retired;
        EXPECT_FALSE(IsValidBankOp(op)) << int(retired);
    }
    BankStatusMessage status;
    status.request_id = 1;
    EXPECT_TRUE(IsValidBankStatus(status));
    status.occupied = 1;
    EXPECT_FALSE(IsValidBankStatus(status));
    status.loaded = 1;
    status.busy = 1;
    EXPECT_FALSE(IsValidBankStatus(status));
    status.active_request_id = 2;
    status.active_op = BANK_IMPORT_ADD;
    EXPECT_TRUE(IsValidBankStatus(status));
    status.preset_type = 2;
    EXPECT_FALSE(IsValidBankStatus(status));
    status.preset_type = 0;
    status.preset_refs = WaveX::kMaxPresetRefs + 1;
    EXPECT_FALSE(IsValidBankStatus(status));
    status.preset_refs = 0;
    status.presets = 129;
    EXPECT_FALSE(IsValidBankStatus(status));
    status.presets = 0;
    status.reserved[1] = 1;
    EXPECT_FALSE(IsValidBankStatus(status));
    status.reserved[1] = 0;
    std::memset(status.preset, 'x', sizeof(status.preset));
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
        status.error = BANK_PRESET_FULL;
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
    request.flags = 4;  // no such import flag (value 2 is BANK_IMPORT_ALL_VOICES)
    EXPECT_FALSE(IsValidBankImport(request));
    request.flags = 0;
    request.reserved = 1;
    EXPECT_FALSE(IsValidBankImport(request));
    request.reserved = 0;
    // A chosen destination places exactly one Add selection.
    request.destination = 127;
    EXPECT_TRUE(IsValidBankImport(request));
    request.destination = 128;
    EXPECT_FALSE(IsValidBankImport(request));
    request.destination = 5;
    request.selection[0] = 1u;
    EXPECT_FALSE(IsValidBankImport(request));  // two slots selected
    request.selection[0] = 0;
    request.op = BANK_IMPORT_REPLACE;
    request.flags = BANK_CONFIRM_REPLACE;
    EXPECT_FALSE(IsValidBankImport(request));  // Add only
    request.op = BANK_IMPORT_ADD;
    request.flags = 0;
    request.destination = BANK_IMPORT_NONE;
    for (uint8_t op: {uint8_t{BANK_RETIRED_STORE_COPY},
                      uint8_t{BANK_RETIRED_MOVE_SLOT},
                      uint8_t{BANK_IMPORT_ALL + 1}}) {
        request.op = op;
        EXPECT_FALSE(IsValidBankImport(request));
    }
    BankStatusMessage status;
    status.request_id = status.completed_request_id = 1;
    status.completed_op = BANK_EXPORT + 1;
    EXPECT_FALSE(IsValidBankStatus(status));
    status.completed_op = BANK_GET;
    status.error = BANK_PRESET_FULL + 1;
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

// Bank 4.0: an import can also bring the Bank Voices no selected Preset names.
TEST(BankProtocol, ImportAllVoicesFlagAllowsAVoicesOnlyAddButNeverACompleteSet) {
    BankImportMessage request;
    request.request_id = 4;
    request.op = BANK_IMPORT_ADD;
    request.flags = BANK_IMPORT_ALL_VOICES;
    EXPECT_TRUE(IsValidBankImport(request));  // no Preset selected: Voices only
    request.selection[0] = 2;
    EXPECT_TRUE(IsValidBankImport(request));
    request.op = BANK_IMPORT_REPLACE;
    request.flags = BANK_CONFIRM_REPLACE | BANK_IMPORT_ALL_VOICES;
    EXPECT_TRUE(IsValidBankImport(request));
    request.selection[0] = 0;
    EXPECT_FALSE(IsValidBankImport(request));  // Replace still needs a Preset
    BankImportMessage all;
    all.request_id = 5;
    all.op = BANK_IMPORT_ALL;
    all.flags = BANK_CONFIRM_REPLACE | BANK_IMPORT_ALL_VOICES;
    EXPECT_FALSE(IsValidBankImport(all));  // it always brings every Voice
    all.flags = BANK_CONFIRM_REPLACE;
    EXPECT_TRUE(IsValidBankImport(all));
    // A chosen destination still needs exactly one Preset.
    BankImportMessage placed;
    placed.request_id = 6;
    placed.flags = BANK_IMPORT_ALL_VOICES;
    placed.destination = 3;
    EXPECT_FALSE(IsValidBankImport(placed));
    placed.selection[0] = 1;
    EXPECT_TRUE(IsValidBankImport(placed));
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
    result.voices = 3;
    result.voices_needed = 3;
    result.voices_free = 100;
    result.presets_needed = 2;
    result.presets_free = 126;
    result.voices_skipped = 4;
    ASSERT_TRUE(IsValidBankImportResult(result));
    EXPECT_EQ(sizeof(result), 156u);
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
    bad.voices_skipped = 129;
    EXPECT_FALSE(IsValidBankImportResult(bad));
    bad = result;
    bad.reserved[1] = 1;
    EXPECT_FALSE(IsValidBankImportResult(bad));
    bad = result;
    bad.voices_free = 129;
    EXPECT_FALSE(IsValidBankImportResult(bad));
    bad = result;
    bad.presets_needed = 129;
    EXPECT_FALSE(IsValidBankImportResult(bad));
    // A size-report refusal places nothing but names what did not fit.
    bad = result;
    bad.error = BANK_PRESET_FULL;
    bad.destination[0] = bad.destination[127] = BANK_IMPORT_NONE;
    bad.moved = 0;
    bad.presets_needed = 5;
    bad.presets_free = 1;
    EXPECT_TRUE(IsValidBankImportResult(bad));
    bad.error = BANK_PRESET_FULL + 1;
    EXPECT_FALSE(IsValidBankImportResult(bad));
    bad = result;
    bad.error = BANK_NO_MEMORY;  // a failed import places nothing
    EXPECT_FALSE(IsValidBankImportResult(bad));
    bad.destination[0] = bad.destination[127] = BANK_IMPORT_NONE;
    bad.moved = 0;
    EXPECT_TRUE(IsValidBankImportResult(bad));
    bad = result;
    bad.op = BANK_RETIRED_STORE_COPY;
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
    request.selection[1] = 0x10u;  // Preset slot 37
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
