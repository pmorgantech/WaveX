#include "sequencer/pattern_exchange.hpp"

#include <gtest/gtest.h>
using namespace WaveX::Sequencer;
using namespace WaveX::Protocol;
TEST(PatternExchangeTest, RevisionChangeRestartsCaptureBeforePublishing) {
    SequencerTransport transport;
    transport.Init(48000, 48);
    PatternExchange exchange;
    ASSERT_TRUE(exchange.Capture());
    for (int i = 0; i < 10; ++i)
        exchange.Process(transport);
    EXPECT_EQ(exchange.state(), PatternExchange::State::Capture);
    transport.ApplyPatternOp({SEQ_OP_PATTERN_SWING, 0, 0, 75, 0, 0});
    transport.ApplyPatternOp({SEQ_OP_SET_PAD, 0, 0, 3, 75, 0});
    for (int i = 0; i < 15; ++i)
        exchange.Process(transport);
    EXPECT_EQ(exchange.state(), PatternExchange::State::Capture);
    exchange.Process(transport);
    ASSERT_EQ(exchange.state(), PatternExchange::State::Captured);
    EXPECT_EQ(exchange.foreground().swing, 75);
    EXPECT_EQ(exchange.foreground().tracks[0].steps[0].PadVelocity(3), 75);
    transport.ApplyPatternOp({SEQ_OP_SET_PAD, 0, 0, 3, 90, 0});
    EXPECT_EQ(exchange.foreground().tracks[0].steps[0].PadVelocity(3), 75);
    exchange.Retire();
    EXPECT_EQ(exchange.state(), PatternExchange::State::Idle);
}
TEST(PatternExchangeTest, CaptureTimeoutReturnsOwnershipWithoutBlockingAudio) {
    SequencerTransport transport;
    transport.Init(48000, 48);
    PatternExchange exchange;
    exchange.Capture();
    for (int i = 0; i < 501; ++i) {
        transport.ApplyPatternOp({SEQ_OP_PATTERN_SWING, 0, 0, 50, 0, 0});
        exchange.Process(transport);
    }
    EXPECT_EQ(exchange.state(), PatternExchange::State::Failed);
    exchange.Retire();
    EXPECT_TRUE(exchange.Capture());
}
TEST(PatternExchangeTest, InstallStopsWithoutChangingTempoAndRequiresOwnershipReturn) {
    SequencerTransport transport;
    transport.Init(48000, 48);
    transport.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 14300, 0});
    ASSERT_TRUE(transport.IsPlaying());
    PatternExchange exchange;
    exchange.foreground().length = 64;
    exchange.foreground().tracks[15].steps[63].SetPad(15, 127);
    exchange.foreground().tracks[15].steps[63].on = true;
    ASSERT_TRUE(exchange.Install());
    EXPECT_FALSE(exchange.Capture());
    exchange.Retire();  // cannot cancel callback ownership
    EXPECT_EQ(exchange.state(), PatternExchange::State::Install);
    exchange.Process(transport);
    EXPECT_EQ(exchange.state(), PatternExchange::State::Installed);
    EXPECT_FALSE(transport.IsPlaying());
    EXPECT_FALSE(transport.IsArmed());
    EXPECT_DOUBLE_EQ(transport.TempoBpm(), 143.0);
    TriggerEvent events[128];
    EXPECT_EQ(transport.Tick(events, 128), 0u);
    EXPECT_EQ(transport.pattern().length, 64);
    EXPECT_EQ(transport.pattern().tracks[15].steps[63].PadVelocity(15), 127);
    exchange.Retire();
    EXPECT_TRUE(exchange.Capture());
}

TEST(PatternExchangeTest, CaptureDefersRowsOnTriggerBlocksButInstallDoesNotWait) {
    SequencerTransport transport;
    transport.Init(48000, 48);
    PatternExchange exchange;
    ASSERT_TRUE(exchange.Capture());
    for (int i = 0; i < 16; ++i)
        EXPECT_FALSE(exchange.Process(transport, false));
    EXPECT_EQ(exchange.state(), PatternExchange::State::Capture);
    for (int i = 0; i < 16; ++i)
        EXPECT_FALSE(exchange.Process(transport, true));
    EXPECT_EQ(exchange.state(), PatternExchange::State::Captured);
    exchange.Retire();
    ASSERT_TRUE(exchange.Install());
    EXPECT_TRUE(exchange.Process(transport, false));
    EXPECT_EQ(exchange.state(), PatternExchange::State::Installed);
}

TEST(PatternExchangeTest, ProjectPausePreservesSettingsAndSessionInstallRestoresThem) {
    SequencerTransport transport;
    transport.Init(48000, 48);
    transport.ApplyTransport(
        {SEQ_TRANSPORT_PLAY, SEQ_CLOCK_MIDI, SEQ_INPUT_STEP_RECORD, 1, 15725, 0});
    PatternExchange exchange;
    ASSERT_TRUE(exchange.Pause());
    EXPECT_TRUE(exchange.Process(transport));
    EXPECT_FALSE(transport.IsArmed());
    EXPECT_FALSE(transport.IsPlaying());
    EXPECT_DOUBLE_EQ(transport.TempoBpm(), 157.25);
    exchange.Retire();
    ASSERT_TRUE(exchange.Capture());
    for (int i = 0; i < 16; ++i)
        exchange.Process(transport);
    const auto saved = exchange.capturedSettings();
    EXPECT_EQ(saved.tempo_bpm_x100, 15725);
    EXPECT_EQ(saved.clock_source, SEQ_CLOCK_MIDI);
    EXPECT_EQ(saved.input_mode, SEQ_INPUT_STEP_RECORD);
    EXPECT_EQ(saved.quantize, 1);
    exchange.Retire();
    transport.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 10000, 0});
    exchange.foreground().length = 31;
    ASSERT_TRUE(exchange.InstallSession(saved));
    EXPECT_TRUE(exchange.Process(transport));
    EXPECT_DOUBLE_EQ(transport.TempoBpm(), 157.25);
    EXPECT_TRUE(transport.UsingMidiSync());
    EXPECT_EQ(transport.InputMode(), SEQ_INPUT_STEP_RECORD);
    EXPECT_FALSE(transport.IsPlaying());
    EXPECT_FALSE(transport.IsArmed());
}

TEST(PatternExchangeTest, StoppedCaptureRefusesPlayingArmedAndMidCaptureStarts) {
    SequencerTransport transport;
    transport.Init(48000, 48);
    PatternExchange exchange;
    for (uint8_t clock: {SEQ_CLOCK_INTERNAL, SEQ_CLOCK_MIDI}) {
        transport.ApplyTransport({SEQ_TRANSPORT_PLAY, clock, SEQ_INPUT_PLAY, 0, 12000, 0});
        ASSERT_TRUE(exchange.Capture(true));
        exchange.Process(transport);
        EXPECT_EQ(exchange.state(), PatternExchange::State::Running);
        EXPECT_TRUE(transport.IsPlaying() || transport.IsArmed());
        exchange.Retire();
    }
    transport.StopForProject();
    ASSERT_TRUE(exchange.Capture(true));
    for (int i = 0; i < 15; ++i)
        exchange.Process(transport);
    transport.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12000, 0});
    exchange.Process(transport);
    EXPECT_EQ(exchange.state(), PatternExchange::State::Running);
    EXPECT_TRUE(transport.IsPlaying());
}

TEST(PatternExchangeTest, QueuedLaunchReturnsLatestOutgoingEditsAtExactGridBoundary) {
    SequencerTransport transport;
    transport.Init(48000, 48);
    transport.pattern().length = 1;
    transport.pattern().tracks[0].steps[0].on = true;
    transport.pattern().tracks[0].steps[0].SetPad(4, 100);  // note 40
    transport.SetDrumTracks(1);
    transport.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12300, 0});
    PatternExchange exchange;
    exchange.foreground().length = 3;
    exchange.foreground().scale = StepScale::Eighth;
    exchange.foreground().tracks[0].steps[0].on = true;
    exchange.foreground().tracks[0].steps[0].SetPad(12, 100);  // note 48
    ASSERT_TRUE(exchange.Launch(127));
    TriggerEvent events[32];
    transport.Tick(events, 32);
    exchange.Process(transport);
    ASSERT_EQ(exchange.state(), PatternExchange::State::Launching);
    const auto boundary = transport.scheduler().QueuedBoundaryFrame();
    EXPECT_EQ(boundary, 5854u);  // non-block-aligned sixteenth at 123 BPM
    transport.ApplyPatternOp({SEQ_OP_SET_PAD, 15, 63, 5, 117, 0});
    bool destination = false;
    for (int i = 0; i < 200 && exchange.state() == PatternExchange::State::Launching; ++i) {
        const auto n = transport.Tick(events, 32);
        for (size_t j = 0; j < n; ++j) {
            if (events[j].note == 48) {
                destination = true;
                EXPECT_EQ(events[j].frame, boundary);
            }
            EXPECT_FALSE(events[j].note == 40 && events[j].frame >= boundary);
        }
        exchange.Process(transport);
    }
    ASSERT_TRUE(destination);
    ASSERT_EQ(exchange.state(), PatternExchange::State::Launched);
    EXPECT_EQ(exchange.foreground().tracks[15].steps[63].PadVelocity(5), 117);
    EXPECT_EQ(transport.pattern().length, 3);
    EXPECT_EQ(transport.BuildPlayhead().pattern, 127);
    EXPECT_TRUE(transport.IsPlaying());
    exchange.Retire();
    ASSERT_TRUE(exchange.Capture());
    for (int i = 0; i < 16; ++i)
        exchange.Process(transport);
    EXPECT_EQ(exchange.foreground().tracks[0].steps[0].PadVelocity(12), 100);
}
TEST(PatternExchangeTest, StopCancelsQueuedBufferWithoutInstallingItAndStoppedLaunchSwaps) {
    SequencerTransport transport;
    transport.Init(48000, 48);
    transport.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12000, 0});
    PatternExchange exchange;
    exchange.foreground().tracks[0].steps[0].SetPad(2, 99);
    ASSERT_TRUE(exchange.Launch(4));
    exchange.Process(transport);
    transport.StopForProject();
    TriggerEvent events[32];
    transport.Tick(events, 32);
    exchange.Process(transport);
    EXPECT_EQ(exchange.state(), PatternExchange::State::Cancelled);
    EXPECT_EQ(transport.pattern().tracks[0].steps[0].pad_mask, 0);
    exchange.Retire();
    ASSERT_TRUE(exchange.Launch(4));
    exchange.Process(transport);
    EXPECT_EQ(exchange.state(), PatternExchange::State::Launched);
    EXPECT_EQ(transport.pattern().tracks[0].steps[0].PadVelocity(2), 99);
    EXPECT_EQ(exchange.foreground().tracks[0].steps[0].pad_mask, 0);
    EXPECT_FALSE(transport.IsPlaying());
}

TEST(PatternExchangeTest, ScopedEditsRejectOutgoingEpochIncludingReturnToSameSlot) {
    SequencerTransport transport;
    transport.Init(48000, 48);
    SeqPatternRequestMessage request;
    request.request_id = 1;
    SeqSlotPageMessage before;
    transport.BuildSlotPage(request, before);
    SeqSlotEditMessage edit;
    edit.pattern = before.pattern;
    edit.epoch = before.epoch;
    edit.edit = {SEQ_OP_SET_PAD, 0, 0, 2, 99, 0};
    EXPECT_TRUE(transport.ApplySlotEdit(edit));
    PatternExchange exchange;
    ASSERT_TRUE(exchange.Launch(1));
    exchange.Process(transport);
    exchange.Retire();
    ASSERT_TRUE(exchange.Launch(0));
    exchange.Process(transport);
    exchange.Retire();
    EXPECT_EQ(transport.BuildPlayhead().pattern, 0);
    EXPECT_FALSE(transport.ApplySlotEdit(edit));
    SeqSlotPageMessage after;
    transport.BuildSlotPage(request, after);
    EXPECT_NE(after.epoch, before.epoch);
    edit.epoch = after.epoch;
    EXPECT_TRUE(transport.ApplySlotEdit(edit));
    Pattern replacement;
    auto* replacement_buffer = &replacement;
    transport.ReplacePattern(replacement_buffer);
    EXPECT_FALSE(transport.ApplySlotEdit(edit));
}

TEST(PatternExchangeTest, LaunchAndInstallAdoptExactBuffersAndRetireCompleteOutgoingEdits) {
    SequencerTransport transport;
    transport.Init(48000, 48);
    PatternExchange exchange;
    TriggerEvent events[32];
    for (uint8_t generation = 1; generation <= 8; ++generation) {
        auto* incoming = &exchange.foreground();
        *incoming = Pattern{};
        incoming->length = generation;
        incoming->tracks[15].steps[63].SetPad(15, generation);
        const auto* outgoing = &transport.PlaybackPattern();
        transport.ApplyPatternOp({SEQ_OP_SET_PAD, 2, 33, 5, uint16_t(90 + generation), 0});
        transport.ApplyPatternOp({SEQ_OP_SET_PARAM_LOCK, 2, 33, PARAM_PAN, 12345, 0});
        transport.ApplyPatternOp({SEQ_OP_TRACK_MUTE, 3, 0, 0, 0, 0});
        transport.ApplyPatternOp({SEQ_OP_PATTERN_SWING, 0, 0, 65, 0, 0});
        ASSERT_TRUE(generation % 2 ? exchange.Launch(generation) : exchange.Install(generation));
        exchange.Process(transport);
        EXPECT_EQ(&transport.PlaybackPattern(), incoming);
        EXPECT_EQ(&exchange.foreground(), outgoing);
        EXPECT_EQ(exchange.foreground().tracks[2].steps[33].PadVelocity(5), 90 + generation);
        EXPECT_EQ(exchange.foreground().tracks[2].steps[33].param_locks[0].value, 12345);
        EXPECT_FALSE(exchange.foreground().tracks[3].enabled);
        EXPECT_EQ(exchange.foreground().swing, 65);
        exchange.Retire();
        // Foreground may immediately overwrite retired storage. Neither playback
        // nor stale edit-mirror reads may retain an alias to that Pattern.
        exchange.foreground() = Pattern{};
        EXPECT_EQ(transport.PlaybackPattern().length, generation);
        EXPECT_EQ(transport.PlaybackPattern().tracks[15].steps[63].PadVelocity(15), generation);
        transport.ApplyPatternOp({SEQ_OP_SET_PAD, 15, 0, 2, 101, 0});
        transport.Tick(events, 32);
        EXPECT_EQ(transport.PlaybackPattern().tracks[15].steps[0].PadVelocity(2), 101);
        EXPECT_EQ(transport.PlaybackPattern().tracks[15].steps[63].PadVelocity(15), generation);
    }
}

TEST(PatternExchangeTest, CaptureAndPageReadbackMergeStaleMirrorWithUnpublishedEdits) {
    SequencerTransport transport;
    transport.Init(48000, 48);
    PatternExchange exchange;
    auto& incoming = exchange.foreground();
    incoming.length = 64;
    incoming.tracks[15].enabled = false;
    incoming.tracks[15].steps[63].SetPad(15, 127);
    incoming.tracks[15].steps[63].notes[3] = {72, 95, 333};
    incoming.tracks[15].steps[63].param_locks[0] = {PARAM_PAN, 4567};
    ASSERT_TRUE(exchange.Install());
    exchange.Process(transport);
    exchange.Retire();
    transport.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 0});
    transport.ApplyPatternOp({SEQ_OP_SET_PAD, 15, 32, 2, 88, 0});
    transport.ApplyPatternOp({SEQ_OP_PATTERN_SWING, 0, 0, 70, 0, 0});
    EXPECT_EQ(transport.PlaybackPattern().tracks[15].steps[32].pad_mask, 0);
    ASSERT_TRUE(exchange.Capture());
    for (uint8_t row = 0; row < kMaxTracks; ++row)
        exchange.Process(transport);
    ASSERT_EQ(exchange.state(), PatternExchange::State::Captured);
    const auto& captured = exchange.foreground();
    EXPECT_EQ(captured.length, 64);
    EXPECT_EQ(captured.swing, 70);
    EXPECT_FALSE(captured.tracks[15].enabled);
    EXPECT_EQ(captured.tracks[15].steps[32].PadVelocity(2), 88);
    EXPECT_EQ(captured.tracks[15].steps[63].PadVelocity(15), 127);
    EXPECT_EQ(captured.tracks[15].steps[63].notes[3].gate_ticks, 333);
    EXPECT_EQ(captured.tracks[15].steps[63].param_locks[0].value, 4567);
    SeqPatternRequestMessage request;
    request.request_id = 1;
    request.track = 15;
    request.first_step = 48;
    SeqPatternSyncMessage page;
    transport.BuildPatternPage(request, page);
    EXPECT_TRUE(page.valid);
    EXPECT_FALSE(page.enabled);
    EXPECT_EQ(page.swing, 70);
    EXPECT_EQ(page.steps[15].pad_mask, 1u << 15);
    request.first_step = 63;
    SeqNotesMessage notes;
    transport.BuildNotes(request, notes);
    EXPECT_EQ(notes.notes[3].gate_ticks, 333);
    EXPECT_EQ(notes.pad_velocity[15], 127);
    // A later row edit must refresh only stale steps, retaining the earlier
    // pending step edit as well as untouched hidden content.
    transport.ApplyPatternOp({SEQ_OP_TRACK_MUTE, 15, 0, 1, 0, 0});
    TriggerEvent events[32];
    transport.Tick(events, 32);
    EXPECT_TRUE(transport.PlaybackPattern().tracks[15].enabled);
    EXPECT_EQ(transport.PlaybackPattern().tracks[15].steps[32].PadVelocity(2), 88);
    EXPECT_EQ(transport.PlaybackPattern().tracks[15].steps[63].notes[3].gate_ticks, 333);
}

TEST(PatternExchangeTest, ContinuousLockRecordDoesNotStarveCapture) {
    SequencerTransport transport;
    transport.Init(48000, 48);
    transport.ApplyPatternOp({SEQ_OP_RECORD_TARGET, 2, 0, 0, 0, 0});
    transport.ApplyTransport(
        {SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 1, 12000, 0});
    const auto epoch = transport.PatternEpoch();
    PatternExchange exchange;
    ASSERT_TRUE(exchange.Capture());
    uint16_t value = 10000;
    for (int i = 0; i < 64 && exchange.state() == PatternExchange::State::Capture; ++i) {
        ASSERT_TRUE(transport.RecordControl({PARAM_FILTER_CUTOFF, 2, ++value}, epoch));
        exchange.Process(transport);
    }
    ASSERT_EQ(exchange.state(), PatternExchange::State::Captured);
    EXPECT_EQ(exchange.foreground().tracks[2].steps[0].param_locks[0].value, value);
}
