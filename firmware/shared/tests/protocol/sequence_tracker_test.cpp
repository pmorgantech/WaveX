#include "sequence_tracker.hpp"

#include <gtest/gtest.h>

using WaveX::Protocol::SequenceTracker;

TEST(SequenceTrackerTest, AcceptsSimpleIncreasingSequence) {
    SequenceTracker t;
    for (uint16_t seq = 1; seq <= 20; ++seq) {
        EXPECT_EQ(t.Evaluate(seq), SequenceTracker::Result::Accept) << "seq=" << seq;
    }
}

TEST(SequenceTrackerTest, RejectsSequenceZero) {
    SequenceTracker t;
    EXPECT_EQ(t.Evaluate(0), SequenceTracker::Result::OutOfOrder);
}

TEST(SequenceTrackerTest, RejectsExactDuplicate) {
    SequenceTracker t;
    ASSERT_EQ(t.Evaluate(5), SequenceTracker::Result::Accept);
    EXPECT_EQ(t.Evaluate(5), SequenceTracker::Result::Duplicate);
    EXPECT_EQ(t.DuplicateCount(), 1u);
}

TEST(SequenceTrackerTest, ToleratesMinorReordering) {
    SequenceTracker t;
    for (uint16_t seq = 1; seq <= 20; ++seq) {
        ASSERT_EQ(t.Evaluate(seq), SequenceTracker::Result::Accept);
    }
    // expected_seq_ is now 21; a packet up to kReorderTolerance (10) behind
    // is still accepted as ordinary reordering, not rejected.
    EXPECT_EQ(t.Evaluate(15), SequenceTracker::Result::Accept);
}

TEST(SequenceTrackerTest, PeerRebootEarlyInSessionResyncsToo) {
    SequenceTracker t;
    for (uint16_t seq = 1; seq <= 15; ++seq) {
        ASSERT_EQ(t.Evaluate(seq), SequenceTracker::Result::Accept);
    }
    // seq=3 is outside the reorder tolerance of expected=16. The links are
    // point-to-point serial with CRC'd frames, so this is a rebooted peer,
    // not reordering; the bench found the old "not before 100 frames" rule
    // dropping every request from a freshly reflashed ESP32 (2026-09-04).
    EXPECT_EQ(t.Evaluate(3), SequenceTracker::Result::ResyncAccept);
    EXPECT_EQ(t.ResyncCount(), 1u);
    EXPECT_EQ(t.ExpectedSeq(), 4);
    EXPECT_EQ(t.Evaluate(4), SequenceTracker::Result::Accept);
}

TEST(SequenceTrackerTest, SevereOutOfOrderThatIsNotFreshStaysDropped) {
    SequenceTracker t;
    for (uint16_t seq = 1; seq <= 60; ++seq) {
        ASSERT_EQ(t.Evaluate(seq), SequenceTracker::Result::Accept);
    }
    // 20 is far behind 61 and does not look like a fresh counter: dropped.
    EXPECT_EQ(t.Evaluate(20), SequenceTracker::Result::OutOfOrder);
    EXPECT_EQ(t.OutOfOrderCount(), 1u);
    EXPECT_EQ(t.ResyncCount(), 0u);
}

// This is the actual regression test for the bug roadmap item 7 asks for:
// a peer rebooting mid-session resets its sequence counter to 1 (0 is
// reserved - see protocol.h/uart_protocol.h), and the old duplicated
// is_duplicate_packet() logic in daisy_spi_link.cpp/esp_spi_link.cpp would
// have permanently classified every packet the rebooted peer ever sent
// again as "out-of-order" and dropped it - a wedge with no recovery path.
TEST(SequenceTrackerTest, PeerRebootMidSessionResyncsInsteadOfWedging) {
    SequenceTracker t;
    // Establish a long-running session.
    for (uint16_t seq = 1; seq <= 500; ++seq) {
        ASSERT_EQ(t.Evaluate(seq), SequenceTracker::Result::Accept) << "seq=" << seq;
    }
    ASSERT_EQ(t.ExpectedSeq(), 501);

    // Peer reboots; its next packet is seq=1 again.
    EXPECT_EQ(t.Evaluate(1), SequenceTracker::Result::ResyncAccept);
    EXPECT_EQ(t.ResyncCount(), 1u);
    EXPECT_EQ(t.ExpectedSeq(), 2);

    // Communication must continue normally after the resync, not stay wedged.
    EXPECT_EQ(t.Evaluate(2), SequenceTracker::Result::Accept);
    EXPECT_EQ(t.Evaluate(3), SequenceTracker::Result::Accept);
    for (uint16_t seq = 4; seq <= 50; ++seq) {
        EXPECT_EQ(t.Evaluate(seq), SequenceTracker::Result::Accept) << "seq=" << seq;
    }
}

TEST(SequenceTrackerTest, RebootResyncOnlyRecognizedForFreshLookingSequence) {
    SequenceTracker t;
    for (uint16_t seq = 1; seq <= 500; ++seq) {
        ASSERT_EQ(t.Evaluate(seq), SequenceTracker::Result::Accept);
    }
    // seq=50 is far below expectation (like a reboot-flavored drop would
    // be) but isn't "fresh" (> kFreshStartMax) - this is corruption or a
    // severe reorder, not a reboot signature, and must not resync.
    EXPECT_EQ(t.Evaluate(50), SequenceTracker::Result::OutOfOrder);
    EXPECT_EQ(t.ResyncCount(), 0u);
}

TEST(SequenceTrackerTest, Uint16WrapContinuesAccepting) {
    // Senders wrap 65535 -> 1 (0 is reserved and skipped at the generator -
    // see CreatePacket / the uart links' UartLinkSend). The tracker's
    // expected_seq_ wraps through 0 internally; the post-wrap seq=1 must be
    // accepted as normal forward progress, not misread as a reboot or
    // out-of-order.
    SequenceTracker t;
    // Jump the tracker near the top of the range (a forward jump is Accept).
    ASSERT_EQ(t.Evaluate(65530), SequenceTracker::Result::Accept);
    for (uint32_t seq = 65531; seq <= 65535; ++seq) {
        ASSERT_EQ(t.Evaluate(static_cast<uint16_t>(seq)), SequenceTracker::Result::Accept)
            << "seq=" << seq;
    }
    // expected_seq_ has wrapped to 0; the sender skips 0 and sends 1.
    EXPECT_EQ(t.Evaluate(1), SequenceTracker::Result::Accept);
    EXPECT_EQ(t.Evaluate(2), SequenceTracker::Result::Accept);
    EXPECT_EQ(t.ResyncCount(), 0u);
    EXPECT_EQ(t.OutOfOrderCount(), 0u);
}

TEST(SequenceTrackerTest, SequenceZeroStillRejectedAfterWrap) {
    // A legacy/buggy sender that does NOT skip 0 on wrap loses exactly that
    // one frame; the stream must recover on the next frame.
    SequenceTracker t;
    ASSERT_EQ(t.Evaluate(65535), SequenceTracker::Result::Accept);
    EXPECT_EQ(t.Evaluate(0), SequenceTracker::Result::OutOfOrder);
    EXPECT_EQ(t.Evaluate(1), SequenceTracker::Result::Accept);
}

// HIL bug 1 (2026-10-10): a peer that restarted while this side's receiver was
// deaf (the UART RX restart after the reset's line glitch) delivers its first
// frame at seq 9, not 1..5. That is not fresh-looking, so the old rule dropped
// every request until the peer's counter climbed back into tolerance.
TEST(SequenceTrackerTest, RestartedPeerWhoseFirstFramesWereLostResyncsOnAscendingRun) {
    SequenceTracker t;
    for (uint16_t seq = 1; seq <= 500; ++seq) {
        ASSERT_EQ(t.Evaluate(seq), SequenceTracker::Result::Accept);
    }
    EXPECT_EQ(t.Evaluate(9), SequenceTracker::Result::OutOfOrder);
    EXPECT_EQ(t.Evaluate(10), SequenceTracker::Result::OutOfOrder);
    EXPECT_EQ(t.Evaluate(11), SequenceTracker::Result::ResyncAccept);
    EXPECT_EQ(t.ResyncCount(), 1u);
    EXPECT_EQ(t.ExpectedSeq(), 12);
    EXPECT_EQ(t.Evaluate(12), SequenceTracker::Result::Accept);
}

TEST(SequenceTrackerTest, ScatteredStragglersDoNotResync) {
    SequenceTracker t;
    for (uint16_t seq = 1; seq <= 500; ++seq) {
        ASSERT_EQ(t.Evaluate(seq), SequenceTracker::Result::Accept);
    }
    // Not an ascending run: corruption or reordering, never a restart.
    EXPECT_EQ(t.Evaluate(50), SequenceTracker::Result::OutOfOrder);
    EXPECT_EQ(t.Evaluate(52), SequenceTracker::Result::OutOfOrder);
    EXPECT_EQ(t.Evaluate(50 + 100), SequenceTracker::Result::OutOfOrder);
    EXPECT_EQ(t.Evaluate(60), SequenceTracker::Result::OutOfOrder);
    EXPECT_EQ(t.ResyncCount(), 0u);
}

TEST(SequenceTrackerTest, InterleavedLiveFrameBreaksTheStragglerRun) {
    SequenceTracker t;
    for (uint16_t seq = 1; seq <= 500; ++seq) {
        ASSERT_EQ(t.Evaluate(seq), SequenceTracker::Result::Accept);
    }
    EXPECT_EQ(t.Evaluate(50), SequenceTracker::Result::OutOfOrder);
    EXPECT_EQ(t.Evaluate(51), SequenceTracker::Result::OutOfOrder);
    EXPECT_EQ(t.Evaluate(501), SequenceTracker::Result::Accept);     // the live stream
    EXPECT_EQ(t.Evaluate(52), SequenceTracker::Result::OutOfOrder);  // run restarts
    EXPECT_EQ(t.ResyncCount(), 0u);
}
