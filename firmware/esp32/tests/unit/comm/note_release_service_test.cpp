#include <gtest/gtest.h>

#include "comm/note_delivery.h"
using namespace WaveX;
TEST(NoteReleaseService, TxRecoveryWithoutUiRetainsOriginalAddress) {
    Comm::NoteDelivery owner;
    Protocol::NoteMessage press;
    press.note = 48;
    press.channel = Protocol::NoteChannelForTrack(7);
    press.velocity = 100;
    bool ready = true;
    unsigned released = 0;
    auto transport = [&](uint8_t type, const Protocol::NoteMessage& m) {
        if (!ready)
            return false;
        if (type == Protocol::MSG_NOTE_OFF) {
            EXPECT_EQ(m.note, 48);
            EXPECT_EQ(m.channel, Protocol::NoteChannelForTrack(7));
            ++released;
        }
        return true;
    };
    ASSERT_TRUE(owner.Send(Protocol::MSG_NOTE_ON, press, transport));
    ready = false;
    ASSERT_TRUE(owner.Send(Protocol::MSG_NOTE_OFF, press, transport));
    // A transport pass requires no display objects, page state or input loop.
    owner.Service(transport, 10);
    EXPECT_EQ(released, 0u);
    ready = true;
    owner.Service(transport, 20);
    EXPECT_EQ(released, 1u);
}
TEST(NoteReleaseService, TimedAuditionExpiresWithoutAnyLcdStartup) {
    Comm::NoteDelivery owner;
    Protocol::NoteMessage press;
    press.note = 60;
    press.channel = Protocol::NoteChannelForTrack(2);
    press.velocity = 100;
    unsigned releases = 0;
    auto transport = [&](uint8_t type, const Protocol::NoteMessage&) {
        releases += type == Protocol::MSG_NOTE_OFF;
        return true;
    };
    ASSERT_TRUE(owner.Audition(press, Comm::NoteSource::PadMap, 0, transport));
    for (uint32_t now = 10; now <= 190; now += 10)
        owner.Service(transport, now);
    EXPECT_EQ(releases, 1u);
}
