#include <gtest/gtest.h>

#include "sequencer/pattern_exchange.hpp"
#include "sequencer/sequencer_command_queue.hpp"
#include <memory>
#include <vector>
using namespace WaveX::Sequencer;
using namespace WaveX::Protocol;
namespace {
class SongPlaybackTest : public ::testing::Test {
   protected:
    std::unique_ptr<Project> project = std::make_unique<Project>();
    SequencerTransport transport;
    PatternExchange exchange;
    void SetUp() override {
        transport.Init(48000, 48);
        for (uint8_t i = 0; i < 2; ++i) {
            auto& slot = project->patterns[i];
            slot.used = true;
            slot.pattern.length = 1;
            auto& step = slot.pattern.tracks[0].steps[0];
            step.on = true;
            step.SetPad(i, 100);  // note 36 + i
        }
        transport.SetDrumTracks(1);
        auto& song = project->songs[0];
        song.used = true;
        song.length = 2;
        song.entries[0] = {0, 2};
        song.entries[1] = {1, 3};
        song.tempo_bpm_x100 = 12300;
    }
    void Start(bool loop = false, uint8_t entry = 0) {
        ASSERT_TRUE(exchange.PlaySong(project.get(), 0, entry, loop));
        ASSERT_TRUE(exchange.Process(transport));
        ASSERT_TRUE(transport.SongActive());
    }
    void Block(std::vector<TriggerEvent>& events, bool foreground = true) {
        if (foreground)
            exchange.PrepareSongExit();
        TriggerEvent block[32];
        auto n = transport.Tick(block, 32);
        for (size_t i = 0; i < n; ++i)
            events.push_back(block[i]);
        exchange.Process(transport);
    }
};
}  // namespace
TEST_F(SongPlaybackTest, RepeatsSwitchAndStopInsideBlocksWithoutForegroundService) {
    Start();
    std::vector<TriggerEvent> events;
    for (int i = 0; i < 1000 && transport.SongActive(); ++i)
        Block(events, false);
    ASSERT_EQ(events.size(), 5u);
    for (int i = 0; i < 5; ++i) {
        EXPECT_EQ(events[i].note, i < 2 ? 36 : 37);
        EXPECT_EQ(events[i].frame, static_cast<uint64_t>(i * (48000.0 * 60 / 123 / 4) + 0.5));
    }
    EXPECT_FALSE(transport.IsPlaying());
    EXPECT_TRUE(transport.SongExitPending());
    EXPECT_EQ(exchange.state(), PatternExchange::State::SongPreparing);
    exchange.Retire();  // cannot return the immutable Project loan early
    EXPECT_EQ(exchange.state(), PatternExchange::State::SongPreparing);
    exchange.PrepareSongExit();
    exchange.Process(transport);
    EXPECT_EQ(exchange.state(), PatternExchange::State::SongEnded);
    EXPECT_EQ(transport.BuildPlayhead().pattern, 1);
    EXPECT_TRUE(transport.pattern().tracks[0].steps[0].PadOn(1));
    exchange.Retire();
    EXPECT_EQ(exchange.state(), PatternExchange::State::Idle);
}
TEST_F(SongPlaybackTest, PlaybackRowsFollowSongSectionsInsteadOfWorkingPattern) {
    transport.pattern().tracks[0].enabled = false;
    project->patterns[0].pattern.tracks[0].steps[0].velocity = 91;
    project->patterns[1].pattern.tracks[1].steps[0].velocity = 92;
    Start();
    EXPECT_FALSE(transport.pattern().tracks[0].enabled);
    EXPECT_TRUE(transport.PlaybackPattern().tracks[0].enabled);
    EXPECT_EQ(transport.PlaybackPattern().tracks[0].steps[0].velocity, 91);
    std::vector<TriggerEvent> events;
    for (int i = 0; i < 1000 && transport.BuildPlayhead().pattern == 0; ++i)
        Block(events);
    ASSERT_EQ(transport.BuildPlayhead().pattern, 1);
    EXPECT_EQ(transport.PlaybackPattern().tracks[0].steps[0].velocity, 100);
    EXPECT_EQ(transport.PlaybackPattern().tracks[1].steps[0].velocity, 92);
    exchange.StopSong();
    Block(events);
    EXPECT_FALSE(transport.SongActive());
    EXPECT_EQ(transport.PlaybackPattern().tracks[1].steps[0].velocity, 92);
}
TEST_F(SongPlaybackTest, ReleasedProjectStorageCannotChangeWorkingPatternOrLaterEdits) {
    project->patterns[1].pattern.tracks[15].steps[63].SetPad(15, 117);
    Start(false, 1);
    exchange.StopSong();
    std::vector<TriggerEvent> events;
    Block(events);
    ASSERT_EQ(exchange.state(), PatternExchange::State::SongEnded);
    EXPECT_NE(&transport.PlaybackPattern(), &project->patterns[1].pattern);
    exchange.Retire();
    project->patterns[1].pattern = Pattern{};
    transport.ApplyPatternOp({SEQ_OP_SET_PAD, 15, 0, 2, 88, 0});
    transport.ApplyPatternOp({SEQ_OP_TRACK_MUTE, 15, 0, 0, 0, 0});
    Block(events);
    EXPECT_FALSE(transport.PlaybackPattern().tracks[15].enabled);
    EXPECT_EQ(transport.PlaybackPattern().tracks[15].steps[0].PadVelocity(2), 88);
    EXPECT_EQ(transport.PlaybackPattern().tracks[15].steps[63].PadVelocity(15), 117);
}
TEST_F(SongPlaybackTest, LoopSeekAndPatternEditsHaveExplicitLifetimes) {
    Start(true, 1);
    std::vector<TriggerEvent> events;
    transport.ApplyPatternOp({SEQ_OP_SET_PAD, 0, 0, 5, 99, 0});
    for (int i = 0; i < 740; ++i)
        Block(events);
    ASSERT_GE(events.size(), 6u);
    EXPECT_EQ(events[0].note, 37);
    EXPECT_EQ(events[2].note, 37);
    EXPECT_EQ(events[3].note, 36);
    EXPECT_EQ(events[4].note, 36);
    EXPECT_EQ(events[5].note, 37);
    exchange.StopSong();
    Block(events);
    EXPECT_FALSE(transport.SongActive());
    EXPECT_FALSE(transport.IsPlaying());
    EXPECT_EQ(exchange.state(), PatternExchange::State::SongEnded);
    transport.ApplyPatternOp({SEQ_OP_SET_PAD, 0, 0, 5, 99, 0});
    EXPECT_EQ(transport.pattern().tracks[0].steps[0].PadVelocity(5), 99);
    EXPECT_TRUE(project->patterns[1].pattern.tracks[0].steps[0].PadOn(1));
}
TEST_F(SongPlaybackTest, MidiStopPausesAndLocalStopReturnsOwnership) {
    transport.ApplyTransport(
        {SEQ_TRANSPORT_CONFIGURE, SEQ_CLOCK_MIDI, SEQ_INPUT_PLAY, 0, 12000, 0});
    Start();
    std::vector<TriggerEvent> events;
    for (int i = 0; i < 10; ++i)
        Block(events);
    EXPECT_TRUE(transport.IsArmed());
    EXPECT_TRUE(events.empty());
    MidiClockEventMessage clock;
    clock.event = MIDI_CLK_START;
    transport.OnMidiClock(clock);
    Block(events);
    EXPECT_TRUE(events.empty());
    clock.event = MIDI_CLK_TICK;
    clock.tick_seq = 1;
    transport.OnMidiClock(clock);
    Block(events);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].frame, 0u);
    clock.event = MIDI_CLK_STOP;
    transport.OnMidiClock(clock);
    Block(events);
    EXPECT_TRUE(transport.SongActive());
    EXPECT_TRUE(transport.IsArmed());
    exchange.StopSong();
    Block(events);
    EXPECT_FALSE(transport.SongActive());
    EXPECT_FALSE(transport.IsArmed());
    EXPECT_EQ(exchange.state(), PatternExchange::State::SongEnded);
}
TEST_F(SongPlaybackTest, LastSectionOfFullArrangementAndMaximumRepeatAreBounded) {
    auto& song = project->songs[0];
    song.length = 128;
    song.tempo_bpm_x100 = 30000;
    for (uint16_t i = 0; i < song.length; ++i)
        song.entries[i] = {static_cast<uint8_t>(i % 2), 1};
    song.entries[127].repeats = 255;
    project->patterns[0].pattern.scale = project->patterns[1].pattern.scale =
        StepScale::ThirtySecond;
    Start(false, 126);
    std::vector<TriggerEvent> events;
    for (int i = 0; i < 10000 && transport.SongActive(); ++i)
        Block(events);
    ASSERT_EQ(events.size(), 256u);
    EXPECT_EQ(events.front().note, 36);
    EXPECT_EQ(events.back().note, 37);
    EXPECT_FALSE(transport.SongActive());
    EXPECT_EQ((exchange.SongPosition() >> 8) & 0x7f, 127u);
}

TEST_F(SongPlaybackTest, SppLocatesSectionAndRemainingRepeats) {
    transport.ApplyTransport({SEQ_TRANSPORT_CONFIGURE, SEQ_CLOCK_MIDI, 0, 0, 12300, 0});
    Start();
    transport.OnMidiClock({MIDI_CLK_SPP, 0, 0, 0, 3});  // second repeat of section 2
    transport.OnMidiClock({MIDI_CLK_CONTINUE, 0, 0, 0, 0});
    transport.OnMidiClock({MIDI_CLK_TICK, 0, 1, 0, 0});
    std::vector<TriggerEvent> events;
    for (int i = 0; i < 1000 && transport.SongActive(); ++i)
        Block(events);
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ(events[0].note, 37);
    EXPECT_EQ(events[1].note, 37);
    EXPECT_FALSE(transport.SongActive());
}

TEST_F(SongPlaybackTest, SppAtEndStopsFiniteSongAndWrapsLoopingSong) {
    transport.ApplyTransport({SEQ_TRANSPORT_CONFIGURE, SEQ_CLOCK_MIDI, 0, 0, 12300, 0});
    Start(true);
    transport.OnMidiClock({MIDI_CLK_SPP, 0, 0, 0, 8});  // length 5: section 2 repeat 2
    transport.OnMidiClock({MIDI_CLK_CONTINUE, 0, 0, 0, 0});
    transport.OnMidiClock({MIDI_CLK_TICK, 0, 1, 0, 0});
    std::vector<TriggerEvent> events;
    Block(events);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].note, 37);
    EXPECT_EQ((transport.SongPosition() >> 16) & 255, 2u);
    exchange.StopSong();
    Block(events);
    exchange.Retire();
    Start();
    transport.OnMidiClock({MIDI_CLK_SPP, 0, 1, 0, 5});
    transport.OnMidiClock({MIDI_CLK_CONTINUE, 0, 1, 0, 0});
    transport.OnMidiClock({MIDI_CLK_TICK, 0, 2, 0, 0});
    exchange.Process(transport);
    EXPECT_FALSE(transport.SongActive());
    EXPECT_FALSE(transport.IsPlaying());
}

TEST_F(SongPlaybackTest, PreparedExitTransfersBufferAndAllowsSameBlockPlayAndEdits) {
    auto* prepared = &exchange.foreground();
    project->patterns[1].pattern.tracks[15].steps[63].SetPad(15, 117);
    Start(true, 1);
    transport.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 0, 0, 13700, 0});
    ASSERT_TRUE(exchange.ReadyForCommands(transport));
    EXPECT_FALSE(transport.SongActive());
    EXPECT_EQ(exchange.state(), PatternExchange::State::SongEnded);
    EXPECT_EQ(&transport.PlaybackPattern(), prepared);  // pointer transfer, not a copy
    EXPECT_TRUE(transport.IsPlaying());
    EXPECT_DOUBLE_EQ(transport.TempoBpm(), 137.0);
    transport.ApplyPatternOp({SEQ_OP_SET_PAD, 15, 0, 2, 88, 0});
    transport.ApplyPatternOp({SEQ_OP_TRACK_MUTE, 15, 0, 0, 0, 0});
    exchange.Retire();
    project.reset();  // source lifetime ends before edits publish
    std::vector<TriggerEvent> events;
    Block(events);
    EXPECT_FALSE(transport.PlaybackPattern().tracks[15].enabled);
    EXPECT_EQ(transport.PlaybackPattern().tracks[15].steps[0].PadVelocity(2), 88);
    EXPECT_EQ(transport.PlaybackPattern().tracks[15].steps[63].PadVelocity(15), 117);
}

TEST_F(SongPlaybackTest, PreparationMissStopsImmediatelyAndPreservesQueuedEditSuffix) {
    Start(true);
    std::vector<TriggerEvent> events;
    for (int i = 0; i < 1000 && transport.BuildPlayhead().pattern == 0; ++i)
        Block(events, false);
    ASSERT_EQ(transport.BuildPlayhead().pattern, 1);
    ASSERT_EQ(exchange.state(), PatternExchange::State::SongPreparing);
    SequencerCommandQueue<4> queue;
    SequencerCommand command;
    command.transport = {SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 0, 0, 12300, 0};
    ASSERT_TRUE(queue.Push(command));
    command.type = SequencerCommandType::PatternOp;
    command.pattern_op = {SEQ_OP_SET_PAD, 15, 63, 2, 88, 0};
    ASSERT_TRUE(queue.Push(command));
    ASSERT_TRUE(exchange.ReadyForCommands(transport) && queue.Pop(command));
    transport.ApplyTransport(command.transport);
    EXPECT_FALSE(exchange.ReadyForCommands(transport));
    EXPECT_FALSE(transport.IsPlaying());
    EXPECT_TRUE(transport.SongActive());  // loan still held, including immutable readback
    EXPECT_FALSE(queue.Empty());
    const auto event_count = events.size();
    for (int i = 0; i < 200; ++i)
        Block(events, false);
    EXPECT_EQ(events.size(), event_count);
    EXPECT_FALSE(exchange.ReadyForCommands(transport));
    exchange.Retire();
    EXPECT_EQ(exchange.state(), PatternExchange::State::SongPreparing);
    exchange.PrepareSongExit();
    ASSERT_TRUE(exchange.ReadyForCommands(transport) && queue.Pop(command));
    ASSERT_EQ(command.type, SequencerCommandType::PatternOp);
    transport.ApplyPatternOp(command.pattern_op);
    EXPECT_TRUE(queue.Empty());
    EXPECT_TRUE(transport.IsPlaying());
    EXPECT_FALSE(transport.SongActive());
    EXPECT_EQ(transport.pattern().tracks[15].steps[63].PadVelocity(2), 88);
    EXPECT_EQ(project->patterns[1].pattern.tracks[15].steps[63].PadVelocity(2), 0);
}

TEST_F(SongPlaybackTest, StalePreparedSlotCannotBeAdoptedAfterAnotherSectionBoundary) {
    Start(true);
    std::vector<TriggerEvent> events;
    for (int i = 0; i < 1000 && transport.BuildPlayhead().pattern == 0; ++i)
        Block(events, false);
    ASSERT_EQ(transport.BuildPlayhead().pattern, 1);
    ASSERT_EQ(exchange.state(), PatternExchange::State::SongPreparing);
    // Foreground is paused across a second boundary. It still owns the request
    // for slot 1; callback must neither overwrite that request nor adopt its data.
    for (int i = 0; i < 1000 && transport.BuildPlayhead().pattern == 1; ++i)
        Block(events, false);
    ASSERT_EQ(transport.BuildPlayhead().pattern, 0);
    transport.StopForProject();
    exchange.PrepareSongExit();  // completes the stale slot-1 request
    EXPECT_FALSE(exchange.ReadyForCommands(transport));
    EXPECT_TRUE(transport.SongActive());
    EXPECT_EQ(exchange.state(), PatternExchange::State::SongPreparing);
    exchange.PrepareSongExit();  // correct frozen slot 0
    ASSERT_TRUE(exchange.ReadyForCommands(transport));
    EXPECT_EQ(transport.BuildPlayhead().pattern, 0);
    EXPECT_TRUE(transport.PlaybackPattern().tracks[0].steps[0].PadOn(0));
    EXPECT_FALSE(transport.PlaybackPattern().tracks[0].steps[0].PadOn(1));
}

TEST_F(SongPlaybackTest, RepeatedSongAndPatternExchangesRetainIndependentStorage) {
    std::vector<TriggerEvent> events;
    for (uint8_t run = 0; run < 10; ++run) {
        const uint8_t slot = run % 2;
        const uint8_t value = 90 + run;
        project->patterns[slot].pattern.tracks[15].steps[63].SetPad(15, value);
        Start(true, slot);
        exchange.StopSong();
        Block(events);
        ASSERT_EQ(exchange.state(), PatternExchange::State::SongEnded);
        exchange.Retire();
        project->patterns[slot].pattern.tracks[15].steps[63].SetPad(15, 0);
        EXPECT_EQ(transport.PlaybackPattern().tracks[15].steps[63].PadVelocity(15), value);
        exchange.foreground() = Pattern{};
        ASSERT_TRUE(exchange.Install());
        ASSERT_TRUE(exchange.Process(transport));
        exchange.Retire();
    }
}

TEST_F(SongPlaybackTest, ContinueAndClockSourceChangeApplyOnlyAfterOwnershipTransfer) {
    Start(true);
    transport.ApplyTransport({SEQ_TRANSPORT_CONTINUE, SEQ_CLOCK_INTERNAL, 0, 0, 12300, 7});
    ASSERT_TRUE(exchange.ReadyForCommands(transport));
    EXPECT_TRUE(transport.IsPlaying());
    EXPECT_DOUBLE_EQ(transport.scheduler().PositionTicks(), 7 * 24);
    exchange.Retire();
    transport.StopForProject();
    Start(true);
    transport.ApplyTransport({SEQ_TRANSPORT_CONFIGURE, SEQ_CLOCK_MIDI, 0, 0, 13000, 0});
    ASSERT_TRUE(exchange.ReadyForCommands(transport));
    EXPECT_FALSE(transport.SongActive());
    EXPECT_FALSE(transport.IsPlaying());
    EXPECT_TRUE(transport.UsingMidiSync());
    EXPECT_DOUBLE_EQ(transport.TempoBpm(), 130.0);
}
