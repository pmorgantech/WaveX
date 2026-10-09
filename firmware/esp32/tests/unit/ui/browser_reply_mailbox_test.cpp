#include "ui/browser_reply_mailbox.h"

#include <gtest/gtest.h>

#include "spi_protocol/protocol.h"

using namespace WaveX::Protocol;
using wavex_ui::BrowserReplyMailbox;

TEST(BrowserReplyMailbox, ProgressBurstCannotDisplaceCompletion) {
    BrowserReplyMailbox<SampleLoadReply> inbox;
    inbox.Expect(42);
    SampleLoadReply reply;
    reply.request_id = 42;
    reply.status.state = SAMPLE_STATUS_LOAD_PROGRESS;
    for (uint32_t i = 0; i < 1000; ++i) {
        reply.status.frames_played = i;
        ASSERT_TRUE(inbox.Publish(42, reply, false));
    }
    reply.status.sample_id = 91;
    reply.status.state = SAMPLE_STATUS_LOAD_COMPLETE;
    ASSERT_TRUE(inbox.Publish(42, reply, true));
    reply.status.state = SAMPLE_STATUS_LOAD_PROGRESS;
    EXPECT_FALSE(inbox.Publish(42, reply, false));
    SampleLoadReply received;
    ASSERT_TRUE(inbox.Take(received));
    EXPECT_EQ(received.status.state, SAMPLE_STATUS_LOAD_COMPLETE);
    EXPECT_EQ(received.status.sample_id, 91);
    EXPECT_FALSE(inbox.Take(received));
    EXPECT_FALSE(inbox.Publish(42, reply, false));
}

TEST(BrowserReplyMailbox, FailureRemainsTerminalUntilANewRequest) {
    BrowserReplyMailbox<VoiceStatusMessage> inbox;
    inbox.Expect(7);
    VoiceStatusMessage reply;
    reply.state = VOICE_STATUS_FAILED;
    ASSERT_TRUE(inbox.Publish(7, reply, true));
    reply.state = VOICE_STATUS_LOAD_COMPLETE;
    EXPECT_FALSE(inbox.Publish(7, reply, true));
    VoiceStatusMessage received;
    ASSERT_TRUE(inbox.Take(received));
    EXPECT_EQ(received.state, VOICE_STATUS_FAILED);
    EXPECT_FALSE(inbox.Publish(7, reply, true));
    inbox.Expect(8);
    EXPECT_FALSE(inbox.Publish(7, reply, true));
    ASSERT_TRUE(inbox.Publish(8, reply, true));
    ASSERT_TRUE(inbox.Take(received));
    EXPECT_EQ(received.state, VOICE_STATUS_LOAD_COMPLETE);
}

TEST(BrowserReplyMailbox, NavigationDropsPendingAndRejectsLateReplies) {
    BrowserReplyMailbox<SampleLoadReply> inbox;
    SampleLoadReply reply;
    inbox.Expect(1);
    ASSERT_TRUE(inbox.Publish(1, reply, true));
    inbox.Expect(0);
    EXPECT_FALSE(inbox.Take(reply));
    EXPECT_FALSE(inbox.Publish(0, reply, true));
    EXPECT_FALSE(inbox.Publish(1, reply, true));
    inbox.Expect(2);
    EXPECT_FALSE(inbox.Publish(1, reply, false));
    ASSERT_TRUE(inbox.Publish(2, reply, false));
    ASSERT_TRUE(inbox.Take(reply));
}

TEST(BrowserReplyMailbox, LatestProgressAndAuditionAreIndependentOfLoad) {
    BrowserReplyMailbox<SampleLoadReply> load, audition;
    load.Expect(42);
    audition.Expect(1);
    SampleLoadReply reply;
    reply.status.state = SAMPLE_STATUS_LOAD_COMPLETE;
    ASSERT_TRUE(load.Publish(42, reply, true));
    for (uint32_t i = 0; i < 1000; ++i) {
        reply.status.state = SAMPLE_STATUS_PLAYING;
        reply.status.frames_played = i;
        ASSERT_TRUE(audition.Publish(1, reply, false));
    }
    ASSERT_TRUE(audition.Take(reply));
    EXPECT_EQ(reply.status.frames_played, 999u);
    reply.status.state = SAMPLE_STATUS_STOPPED;
    ASSERT_TRUE(audition.Publish(1, reply, false));
    ASSERT_TRUE(audition.Take(reply));
    EXPECT_EQ(reply.status.state, SAMPLE_STATUS_STOPPED);
    ASSERT_TRUE(load.Take(reply));
    EXPECT_EQ(reply.status.state, SAMPLE_STATUS_LOAD_COMPLETE);
}

TEST(BrowserReplyMailbox, ReplacingProbeDoesNotConsumeVoiceLoadResult) {
    BrowserReplyMailbox<VoiceStatusMessage> probe, load;
    probe.Expect(1);
    load.Expect(2);
    VoiceStatusMessage reply;
    reply.state = VOICE_STATUS_LOAD_COMPLETE;
    ASSERT_TRUE(load.Publish(2, reply, true));
    probe.Expect(3);
    EXPECT_FALSE(probe.Publish(1, reply, true));
    reply.state = VOICE_STATUS_PROBE_COMPLETE;
    ASSERT_TRUE(probe.Publish(3, reply, true));
    ASSERT_TRUE(probe.Take(reply));
    EXPECT_EQ(reply.state, VOICE_STATUS_PROBE_COMPLETE);
    ASSERT_TRUE(load.Take(reply));
    EXPECT_EQ(reply.state, VOICE_STATUS_LOAD_COMPLETE);
}
