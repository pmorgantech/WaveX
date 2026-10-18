#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

#include <array>
#include <cmath>
#include <cstring>
using namespace WaveX::Protocol;
namespace {
template <typename T>
T RoundTrip(MessageType type, const T& message) {
    std::array<uint8_t, 1024> packet{};
    EXPECT_GT(ProtocolHandler::CreatePacket(
                  packet.data(), packet.size(), type, &message, sizeof(message)),
              0u);
    T read;
    EXPECT_TRUE(ProtocolHandler::ParseMessage(packet.data(), type, &read, sizeof(read)));
    EXPECT_EQ(std::memcmp(&read, &message, sizeof(read)), 0);
    return read;
}
PresetOpMessage Op(uint8_t op) {
    PresetOpMessage m;
    m.request_id = 7;
    m.op = op;
    if (op == PRESET_NEW) {
        m.voice = PRESET_NONE;
        m.track = PRESET_NONE;
        m.dest = PRESET_FIRST_FREE;
        std::strcpy(m.name, "Strings");
        return m;
    }
    m.slot = 3;
    m.id = 40;
    m.revision = 2;
    if (op == PRESET_ASSIGN || op == PRESET_UNASSIGN)
        m.track = 15;
    if (op == PRESET_DUPLICATE) {
        m.dest = PRESET_FIRST_FREE;
        std::strcpy(m.name, "Strings 2");
    }
    if (op == PRESET_RENAME)
        std::strcpy(m.name, "Strings 2");
    return m;
}
}  // namespace

TEST(PresetProtocol, VersionAndMessageIdsAreStable) {
    EXPECT_EQ(PROTOCOL_VERSION, 26u);
    EXPECT_EQ(MSG_PRESET_PAGE_REQ, 0xB4);
    EXPECT_EQ(MSG_PRESET_PAGE, 0xB5);
    EXPECT_EQ(MSG_PRESET_OP, 0xB6);
    EXPECT_EQ(MSG_PRESET_STATUS, 0xB7);
    EXPECT_EQ(MSG_PRESET_EDIT_OP, 0xB8);
    EXPECT_EQ(MSG_PRESET_EDIT_SYNC, 0xB9);
    EXPECT_STREQ(MessageTypeName(MSG_PRESET_EDIT_SYNC), "PRESET_EDIT_SYNC");
}

TEST(PresetProtocol, PageRequestAndPageRoundTripAndBounds) {
    PresetPageReqMessage request;
    request.request_id = 11;
    request.page = PRESET_PAGES - 1;
    EXPECT_TRUE(IsValidPresetPageReq(RoundTrip(MSG_PRESET_PAGE_REQ, request)));
    request.page = PRESET_PAGES;
    EXPECT_FALSE(IsValidPresetPageReq(request));
    request.page = 0;
    request.request_id = 0;
    EXPECT_FALSE(IsValidPresetPageReq(request));

    PresetPageMessage page;
    page.request_id = 11;
    page.generation = 0x12345678;
    page.page = 7;
    page.count = 128;
    page.entries[15].id = 99;
    page.entries[15].revision = 4;
    page.entries[15].tracks = 0x8001;
    page.entries[15].type = PRESET_TYPE_DRUM;
    page.entries[15].refs = 8;
    std::strcpy(page.entries[15].name, "Stacked kit");
    EXPECT_TRUE(IsValidPresetPage(RoundTrip(MSG_PRESET_PAGE, page)));
    auto bad = page;
    bad.count = 129;
    EXPECT_FALSE(IsValidPresetPage(bad));
    bad = page;
    bad.entries[15].refs = 9;
    EXPECT_FALSE(IsValidPresetPage(bad));
    bad = page;
    bad.entries[15].type = 2;
    EXPECT_FALSE(IsValidPresetPage(bad));
    bad = page;
    bad.entries[0].name[0] = 'X';  // an empty slot carries nothing
    EXPECT_FALSE(IsValidPresetPage(bad));
    bad = page;
    std::memset(bad.entries[15].name, 'A', sizeof(bad.entries[15].name));
    EXPECT_FALSE(IsValidPresetPage(bad));
}

TEST(PresetProtocol, EveryOperationRoundTripsWithItsOwnFields) {
    for (uint8_t op = PRESET_ASSIGN; op <= PRESET_NEW; ++op) {
        SCOPED_TRACE(op);
        auto m = Op(op);
        m.flags = PRESET_CONFIRM;
        EXPECT_TRUE(IsValidPresetOp(RoundTrip(MSG_PRESET_OP, m)));
        auto bad = m;
        bad.flags = 2;
        EXPECT_FALSE(IsValidPresetOp(bad));
        bad = m;
        bad.reserved = 1;
        EXPECT_FALSE(IsValidPresetOp(bad));
        bad = m;
        bad.request_id = 0;
        EXPECT_FALSE(IsValidPresetOp(bad));
    }
    auto m = Op(PRESET_NEW);
    m.op = PRESET_NEW + 1;
    EXPECT_FALSE(IsValidPresetOp(m));
    m.op = 0;
    EXPECT_FALSE(IsValidPresetOp(m));
}

TEST(PresetProtocol, RejectsFieldsAnOperationDoesNotUse) {
    auto assign = Op(PRESET_ASSIGN);
    assign.track_id = 41;  // the Track's current Preset
    EXPECT_TRUE(IsValidPresetOp(assign));
    assign.track = 16;
    EXPECT_FALSE(IsValidPresetOp(assign));
    assign = Op(PRESET_ASSIGN);
    std::strcpy(assign.name, "X");
    EXPECT_FALSE(IsValidPresetOp(assign));
    assign = Op(PRESET_ASSIGN);
    assign.revision = 0;
    EXPECT_FALSE(IsValidPresetOp(assign));
    assign = Op(PRESET_ASSIGN);
    assign.voice = 1;
    EXPECT_FALSE(IsValidPresetOp(assign));

    auto unassign = Op(PRESET_UNASSIGN);
    unassign.track_id = 1;
    EXPECT_FALSE(IsValidPresetOp(unassign));

    auto copy = Op(PRESET_DUPLICATE);
    copy.dest = 3;  // onto itself
    EXPECT_FALSE(IsValidPresetOp(copy));
    copy.dest = 4;
    copy.dest_id = 77;  // replaces the Preset now at dest
    EXPECT_TRUE(IsValidPresetOp(copy));
    copy.dest = PRESET_FIRST_FREE;  // a free slot cannot expect a Preset
    EXPECT_FALSE(IsValidPresetOp(copy));
    copy = Op(PRESET_DUPLICATE);
    copy.dest = 128;
    EXPECT_FALSE(IsValidPresetOp(copy));
    copy = Op(PRESET_DUPLICATE);
    std::strcpy(copy.name, " bad");
    EXPECT_FALSE(IsValidPresetOp(copy));

    auto rename = Op(PRESET_RENAME);
    rename.name[0] = 0;
    EXPECT_FALSE(IsValidPresetOp(rename));

    auto remove = Op(PRESET_REMOVE);
    remove.track = 1;
    EXPECT_FALSE(IsValidPresetOp(remove));
}

TEST(PresetProtocol, NewIsEmptyOrFromAVoiceAndMayBindATrack) {
    auto created = Op(PRESET_NEW);
    EXPECT_TRUE(IsValidPresetOp(created));  // empty melodic Preset
    created.type = PRESET_TYPE_DRUM;
    EXPECT_TRUE(IsValidPresetOp(created));
    created.type = 2;
    EXPECT_FALSE(IsValidPresetOp(created));
    created = Op(PRESET_NEW);
    created.name[0] = 0;  // an empty Preset needs a name
    EXPECT_FALSE(IsValidPresetOp(created));

    // From a Voice and bound to a Track: the interim Assign. The name may be
    // empty (named after the Voice); the Track's current Preset is named too.
    created = Op(PRESET_NEW);
    created.voice = 127;
    created.track = 15;
    created.track_id = 5;
    created.name[0] = 0;
    EXPECT_TRUE(IsValidPresetOp(created));
    EXPECT_TRUE(IsValidPresetOp(RoundTrip(MSG_PRESET_OP, created)));
    created.type = PRESET_TYPE_DRUM;  // the Voice decides the type
    EXPECT_FALSE(IsValidPresetOp(created));
    created.type = 0;
    created.voice = 128;
    EXPECT_FALSE(IsValidPresetOp(created));
    created.voice = 3;
    created.track = 16;
    EXPECT_FALSE(IsValidPresetOp(created));
    created.track = PRESET_NONE;  // track_id needs a Track
    EXPECT_FALSE(IsValidPresetOp(created));
    created.track_id = 0;
    EXPECT_TRUE(IsValidPresetOp(created));  // from a Voice, unbound
    created.id = 1;
    EXPECT_FALSE(IsValidPresetOp(created));
    created = Op(PRESET_NEW);
    created.dest = 127;
    EXPECT_TRUE(IsValidPresetOp(created));
    created.dest_id = 5;  // New never replaces a Preset
    EXPECT_FALSE(IsValidPresetOp(created));
}

TEST(PresetProtocol, StatusRoundTripAndBounds) {
    PresetStatusMessage status;
    status.request_id = 7;
    status.id = 50;
    status.generation = 3;
    status.op = PRESET_DUPLICATE;
    status.slot = 127;
    status.tracks = 0xFFFF;
    EXPECT_TRUE(IsValidPresetStatus(RoundTrip(MSG_PRESET_STATUS, status)));
    status.slot = 0xFF;
    status.error = PRESET_BAD_REF;
    EXPECT_TRUE(IsValidPresetStatus(status));
    status.error = PRESET_TOO_MANY_KEYS;
    EXPECT_TRUE(IsValidPresetStatus(status));
    status.error = PRESET_BAD_REF + 1;
    EXPECT_FALSE(IsValidPresetStatus(status));
    status.error = PRESET_OK;
    status.slot = 128;
    EXPECT_FALSE(IsValidPresetStatus(status));
    status.slot = 0;
    status.op = PRESET_NEW + 1;
    EXPECT_FALSE(IsValidPresetStatus(status));
}

namespace {
PresetEditOpMessage Edit(uint8_t op) {
    PresetEditOpMessage m;
    m.request_id = 9;
    m.op = op;
    m.slot = 12;
    if (op != PRESET_EDIT_GET) {
        m.id = 77;
        m.revision = 3;
    }
    return m;
}
}  // namespace

TEST(PresetProtocol, EditOpsValidateTheirOwnFieldsOnly) {
    auto get = Edit(PRESET_EDIT_GET);
    EXPECT_TRUE(IsValidPresetEditOp(RoundTrip(MSG_PRESET_EDIT_OP, get)));
    get.index = 1;
    EXPECT_FALSE(IsValidPresetEditOp(get));

    auto set = Edit(PRESET_EDIT_SET_REF);
    set.index = 7;  // replace or append row 7
    set.ref.voice = 20;
    set.ref.key_lo = 36;
    set.ref.key_hi = 60;
    set.ref.vel_lo = 20;
    set.ref.vel_hi = 100;
    set.ref.volume = 0.5f;
    set.ref.pan = -0.25f;
    set.ref.coarse_tune = -12;
    set.ref.fine_tune = 7;
    EXPECT_TRUE(IsValidPresetEditOp(RoundTrip(MSG_PRESET_EDIT_OP, set)));
    auto bad = set;
    bad.index = WaveX::kMaxPresetRefs;  // a ninth ref
    EXPECT_FALSE(IsValidPresetEditOp(bad));
    bad = set;
    bad.ref.voice = 128;
    EXPECT_FALSE(IsValidPresetEditOp(bad));
    bad = set;
    bad.ref.key_lo = 61;  // inverted window
    EXPECT_FALSE(IsValidPresetEditOp(bad));
    bad = set;
    bad.ref.vel_lo = 0;
    EXPECT_FALSE(IsValidPresetEditOp(bad));
    bad = set;
    bad.ref.volume = 4.5f;
    EXPECT_FALSE(IsValidPresetEditOp(bad));
    bad = set;
    bad.ref.pan = 1.5f;
    EXPECT_FALSE(IsValidPresetEditOp(bad));
    bad = set;
    bad.ref.coarse_tune = 49;
    EXPECT_FALSE(IsValidPresetEditOp(bad));
    bad = set;
    bad.ref.fine_tune = -101;
    EXPECT_FALSE(IsValidPresetEditOp(bad));
    bad = set;
    bad.master_volume = 1.0f;  // a ref edit carries no globals
    EXPECT_FALSE(IsValidPresetEditOp(bad));
    bad = set;
    bad.revision = 0;  // edits name what they edit
    EXPECT_FALSE(IsValidPresetEditOp(bad));

    auto remove = Edit(PRESET_EDIT_REMOVE_REF);
    remove.index = 2;
    EXPECT_TRUE(IsValidPresetEditOp(RoundTrip(MSG_PRESET_EDIT_OP, remove)));
    remove.ref.voice = 3;
    EXPECT_FALSE(IsValidPresetEditOp(remove));

    auto globals = Edit(PRESET_EDIT_SET_GLOBALS);
    globals.master_volume = 1.5f;
    globals.transpose = -7;
    globals.effect_send = 0.25f;
    EXPECT_TRUE(IsValidPresetEditOp(RoundTrip(MSG_PRESET_EDIT_OP, globals)));
    bad = globals;
    bad.effect_send = 1.5f;
    EXPECT_FALSE(IsValidPresetEditOp(bad));
    bad = globals;
    bad.transpose = 60;
    EXPECT_FALSE(IsValidPresetEditOp(bad));
    bad = globals;
    bad.master_volume = 5.0f;
    EXPECT_FALSE(IsValidPresetEditOp(bad));
    bad = globals;
    bad.master_volume = std::nanf("");
    EXPECT_FALSE(IsValidPresetEditOp(bad));

    auto type = Edit(PRESET_EDIT_SET_TYPE);
    type.type = PRESET_TYPE_DRUM;
    EXPECT_TRUE(IsValidPresetEditOp(RoundTrip(MSG_PRESET_EDIT_OP, type)));
    type.type = 2;
    EXPECT_FALSE(IsValidPresetEditOp(type));
    auto none = Edit(0);
    EXPECT_FALSE(IsValidPresetEditOp(none));
    none.op = PRESET_EDIT_SET_TYPE + 1;
    EXPECT_FALSE(IsValidPresetEditOp(none));
    auto slot = Edit(PRESET_EDIT_GET);
    slot.slot = 128;
    EXPECT_FALSE(IsValidPresetEditOp(slot));
}

TEST(PresetProtocol, EditSyncCarriesTheWholePresetAndValidatesRefs) {
    PresetEditSyncMessage sync;
    sync.request_id = 9;
    sync.id = 77;
    sync.revision = 3;
    sync.slot = 12;
    sync.type = PRESET_TYPE_DRUM;
    sync.count = 2;
    sync.transpose = -5;
    sync.master_volume = 0.75f;
    sync.effect_send = 0.5f;
    std::strcpy(sync.name, "Split bass + kit");
    sync.refs[0].voice = 4;
    sync.refs[0].key_hi = 59;
    sync.refs[1].voice = 5;
    sync.refs[1].key_lo = 60;
    EXPECT_TRUE(IsValidPresetEditSync(RoundTrip(MSG_PRESET_EDIT_SYNC, sync)));
    EXPECT_EQ(sizeof(PresetEditSyncMessage), 180u);
    auto bad = sync;
    bad.count = 9;
    EXPECT_FALSE(IsValidPresetEditSync(bad));
    bad = sync;
    bad.refs[1].voice = 200;
    EXPECT_FALSE(IsValidPresetEditSync(bad));
    bad = sync;
    bad.error = PRESET_BAD_REF + 1;
    EXPECT_FALSE(IsValidPresetEditSync(bad));
    bad = sync;
    std::memset(bad.name, 'A', sizeof(bad.name));
    EXPECT_FALSE(IsValidPresetEditSync(bad));
    bad = sync;
    bad.reserved[0] = 1;
    EXPECT_FALSE(IsValidPresetEditSync(bad));
    // An error reply for an empty slot is a well-formed empty body.
    PresetEditSyncMessage empty;
    empty.request_id = 10;
    empty.slot = 99;
    empty.error = PRESET_EMPTY_SLOT;
    EXPECT_TRUE(IsValidPresetEditSync(empty));
}

TEST(PresetProtocol, WireRefMirrorsTheEngineRef) {
    WaveX::VoiceRef ref;
    ref.voice = 9;
    ref.key_lo = 12;
    ref.key_hi = 99;
    ref.vel_lo = 5;
    ref.vel_hi = 120;
    ref.volume = 1.25f;
    ref.pan = 0.5f;
    ref.coarse_tune = -7;
    ref.fine_tune = 33;
    const auto back = FromWire(ToWire(ref));
    EXPECT_EQ(back.voice, ref.voice);
    EXPECT_EQ(back.key_lo, ref.key_lo);
    EXPECT_EQ(back.key_hi, ref.key_hi);
    EXPECT_EQ(back.vel_lo, ref.vel_lo);
    EXPECT_EQ(back.vel_hi, ref.vel_hi);
    EXPECT_EQ(back.coarse_tune, ref.coarse_tune);
    EXPECT_EQ(back.fine_tune, ref.fine_tune);
    EXPECT_FLOAT_EQ(back.volume, ref.volume);
    EXPECT_FLOAT_EQ(back.pan, ref.pan);
    EXPECT_TRUE(IsValidPresetRefWire(ToWire(ref)));
    PresetRefWire reserved = ToWire(ref);
    reserved.reserved = 1;
    EXPECT_FALSE(IsValidPresetRefWire(reserved));
}

TEST(VoicePreviewProtocol, CommandsAndRepliesRoundTripWithStrictIdentityAndFields) {
    VoicePreviewOpMessage m;
    m.boot_id = 0x123456789abcdef0ULL;
    m.request_id = 9;
    m.session = 4;
    for (uint8_t op = VOICE_PREVIEW_SELECT; op <= VOICE_PREVIEW_AUDITION; ++op) {
        m.op = op;
        const bool select = op == VOICE_PREVIEW_SELECT;
        m.voice_id = select ? 101 : 0;
        m.voice_revision = select ? 37 : 0;
        m.preset_id = select ? 902 : 0;
        m.preset_revision = select ? 13 : 0;
        m.voice = select ? 127 : 0;
        m.preset = select ? 126 : 0;
        m.index = select ? 7 : 0;
        m.track = select ? 15 : 0;
        EXPECT_TRUE(IsValidVoicePreviewOp(RoundTrip(MSG_VOICE_PREVIEW_OP, m)));
        auto bad = m;
        bad.session = 0;
        EXPECT_FALSE(IsValidVoicePreviewOp(bad));
        bad = m;
        bad.boot_id = 0;
        EXPECT_FALSE(IsValidVoicePreviewOp(bad));
        bad = m;
        bad.reserved[2] = 1;
        EXPECT_FALSE(IsValidVoicePreviewOp(bad));
        bad = m;
        bad.track = 16;
        EXPECT_FALSE(IsValidVoicePreviewOp(bad));
        VoicePreviewStatusMessage status;
        status.boot_id = m.boot_id;
        status.request_id = m.request_id;
        status.session = m.session;
        status.op = op;
        EXPECT_TRUE(IsValidVoicePreviewStatus(RoundTrip(MSG_VOICE_PREVIEW_STATUS, status)));
    }
    EXPECT_STREQ(MessageTypeName(MSG_VOICE_PREVIEW_OP), "VOICE_PREVIEW_OP");
    EXPECT_STREQ(MessageTypeName(MSG_VOICE_PREVIEW_STATUS), "VOICE_PREVIEW_STATUS");
}
