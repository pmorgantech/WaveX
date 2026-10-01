#include "comm/note_delivery.h"

#include <gtest/gtest.h>

#include <vector>
using namespace WaveX;
namespace {
Protocol::NoteMessage Note(uint8_t note = 60, uint8_t channel = 0) {
    Protocol::NoteMessage m;
    m.note = note;
    m.velocity = 100;
    m.channel = channel;
    m.reserved = 0;
    return m;
}
}  // namespace
TEST(NoteDelivery, RetriesReleaseBeforeAcceptingSameAddressRetrigger) {
    Comm::NoteDelivery delivery;
    bool ready = true;
    std::vector<uint8_t> types;
    auto send = [&](uint8_t type, const Protocol::NoteMessage&) {
        if (!ready)
            return false;
        types.push_back(type);
        return true;
    };
    ASSERT_TRUE(delivery.Send(Protocol::MSG_NOTE_ON, Note(), send));
    ready = false;
    EXPECT_TRUE(delivery.Send(Protocol::MSG_NOTE_OFF, Note(), send));
    delivery.Service(send);
    EXPECT_FALSE(delivery.Send(Protocol::MSG_NOTE_ON, Note(), send));
    ready = true;
    EXPECT_FALSE(delivery.Send(Protocol::MSG_NOTE_ON, Note(), send));
    delivery.Service(send);
    EXPECT_TRUE(delivery.Send(Protocol::MSG_NOTE_ON, Note(), send));
    EXPECT_EQ(types,
              (std::vector<uint8_t>{
                  Protocol::MSG_NOTE_ON, Protocol::MSG_NOTE_OFF, Protocol::MSG_NOTE_ON}));
}
TEST(NoteDelivery, RepeatedPressesRetainEveryReleaseAndAddress) {
    Comm::NoteDelivery delivery;
    bool ready = true;
    std::vector<uint8_t> released;
    auto send = [&](uint8_t type, const Protocol::NoteMessage& m) {
        if (!ready)
            return false;
        if (type == Protocol::MSG_NOTE_OFF)
            released.push_back(m.channel);
        return true;
    };
    const auto note = Note(62, Protocol::NoteChannelForTrack(3));
    for (int i = 0; i < 3; ++i)
        ASSERT_TRUE(delivery.Send(Protocol::MSG_NOTE_ON, note, send));
    ready = false;
    for (int i = 0; i < 3; ++i)
        ASSERT_TRUE(delivery.Send(Protocol::MSG_NOTE_OFF, note, send));
    ready = true;
    for (int i = 0; i < 4; ++i)
        delivery.Service(send);
    EXPECT_EQ(released, std::vector<uint8_t>(3, note.channel));
}
TEST(NoteDelivery, ReservesReleaseCapacityAndNeverReplaysRejectedNoteOn) {
    Comm::NoteDelivery delivery;
    bool ready = true;
    int on = 0, off = 0;
    auto send = [&](uint8_t type, const Protocol::NoteMessage&) {
        if (!ready)
            return false;
        if (type == Protocol::MSG_NOTE_ON)
            ++on;
        else
            ++off;
        return true;
    };
    for (size_t i = 0; i < Comm::NoteDelivery::kCapacity; ++i)
        ASSERT_TRUE(delivery.Send(Protocol::MSG_NOTE_ON, Note(static_cast<uint8_t>(i)), send));
    EXPECT_FALSE(delivery.Send(Protocol::MSG_NOTE_ON, Note(0, 1), send));
    ready = false;
    for (size_t i = 0; i < Comm::NoteDelivery::kCapacity; ++i)
        ASSERT_TRUE(delivery.Send(Protocol::MSG_NOTE_OFF, Note(static_cast<uint8_t>(i)), send));
    ready = true;
    for (int i = 0; i < 20; ++i)
        delivery.Service(send);
    EXPECT_EQ(on, 128);
    EXPECT_EQ(off, 128);
}

TEST(NoteDelivery, RetirementCannotReleaseAnotherSourceOnTheSameWireAddress) {
    Comm::NoteDelivery delivery;
    bool ready = true;
    unsigned off = 0;
    auto send = [&](uint8_t type, const Protocol::NoteMessage&) {
        if (!ready)
            return false;
        off += type == Protocol::MSG_NOTE_OFF;
        return true;
    };
    ASSERT_TRUE(delivery.Send(Protocol::MSG_NOTE_ON, Note(), send, Comm::NoteSource::Midi));
    EXPECT_FALSE(delivery.Send(Protocol::MSG_NOTE_ON, Note(), send, Comm::NoteSource::UsbDevice));
    delivery.Send(Protocol::MSG_NOTE_OFF, Note(), send, Comm::NoteSource::UsbDevice);
    delivery.Retire(Comm::NoteSource::UsbDevice);
    delivery.Service(send);
    EXPECT_EQ(off, 0u);
    ASSERT_TRUE(delivery.Send(Protocol::MSG_NOTE_ON, Note(61), send, Comm::NoteSource::UsbDevice));
    ASSERT_TRUE(delivery.Send(Protocol::MSG_NOTE_ON, Note(61), send, Comm::NoteSource::UsbDevice));
    ready = false;
    delivery.Retire(Comm::NoteSource::UsbDevice);
    delivery.Service(send);
    EXPECT_EQ(off, 0u);
    ready = true;
    delivery.Service(send);
    delivery.Service(send);
    EXPECT_EQ(off, 2u);
    EXPECT_TRUE(delivery.Send(Protocol::MSG_NOTE_ON, Note(61), send, Comm::NoteSource::UsbDevice));
    delivery.Send(Protocol::MSG_NOTE_OFF, Note(), send, Comm::NoteSource::Midi);
    EXPECT_EQ(off, 3u);
}
TEST(NoteDelivery, MoreThan128SequentialAuditionsBalanceOriginalAddresses) {
    Comm::NoteDelivery delivery;
    unsigned on = 0, off = 0;
    auto send = [&](uint8_t type, const Protocol::NoteMessage& m) {
        EXPECT_TRUE((m.channel & Protocol::NOTE_ADDR_TRACK) != 0);
        if (type == Protocol::MSG_NOTE_ON)
            ++on;
        else
            ++off;
        return true;
    };
    for (unsigned i = 0; i < 256; ++i) {
        const auto m = Note(i % 128, Protocol::NoteChannelForTrack(i / 128));
        ASSERT_TRUE(delivery.Audition(m, Comm::NoteSource::PadMap, i * 200, send));
        delivery.Service(send, i * 200 + 180);
    }
    EXPECT_EQ(on, 256u);
    EXPECT_EQ(off, 256u);
}
TEST(NoteDelivery, TimedAuditionRetainsReleaseAcrossBackpressureAndTickWrap) {
    Comm::NoteDelivery delivery;
    bool ready = true;
    unsigned off = 0;
    auto send = [&](uint8_t type, const Protocol::NoteMessage& m) {
        EXPECT_EQ(m.channel, Protocol::NoteChannelForTrack(15));
        if (!ready)
            return false;
        off += type == Protocol::MSG_NOTE_OFF;
        return true;
    };
    const auto m = Note(60, Protocol::NoteChannelForTrack(15));
    ASSERT_TRUE(delivery.Audition(m, Comm::NoteSource::PadSound, UINT32_MAX - 100, send));
    ready = false;
    delivery.Service(send, 100);
    EXPECT_FALSE(delivery.Audition(m, Comm::NoteSource::PadSound, 100, send));
    ready = true;
    delivery.Service(send, 101);
    EXPECT_EQ(off, 1u);
}
