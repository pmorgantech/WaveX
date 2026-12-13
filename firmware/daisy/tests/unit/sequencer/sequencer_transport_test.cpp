#include "sequencer/sequencer_transport.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <vector>

using WaveX::Sequencer::SequencerTransport;
using WaveX::Sequencer::StepScale;
using WaveX::Sequencer::SyncLockState;
using WaveX::Sequencer::TriggerEvent;
using namespace WaveX::Protocol;

namespace {

std::vector<TriggerEvent> RunTicks(SequencerTransport& t, int ticks) {
    std::vector<TriggerEvent> all;
    TriggerEvent buf[64];
    for (int i = 0; i < ticks; ++i) {
        size_t n = t.Tick(buf, 64);
        for (size_t j = 0; j < n; ++j)
            all.push_back(buf[j]);
    }
    return all;
}

// Feeds a clean MIDI clock stream (interval = one 24-PPQN tick at `bpm`) into
// the transport, ticking the control clock the right number of times between
// events. Mirrors the harness in tempo_follower_test.cpp but drives through
// the transport's OnMidiClock path.
void FeedMidiClocks(SequencerTransport& t, int count, double bpm) {
    const double period_us = 2.5e6 / bpm;
    double budget_us = 0.0;
    for (int i = 0; i < count; ++i) {
        budget_us += period_us;
        int ticks = static_cast<int>(budget_us / 1000.0);
        budget_us -= ticks * 1000.0;
        TriggerEvent buf[64];
        for (int k = 0; k < ticks; ++k)
            t.Tick(buf, 64);
        t.OnMidiClock(MidiClockEventMessage(
            MIDI_CLK_TICK, 0, static_cast<uint16_t>(i), static_cast<uint32_t>(period_us + 0.5), 0));
    }
}

// Every Track row is a kit unless a test says otherwise (the engine sets this
// mask from the bound Voices).
struct TestTransport : SequencerTransport {
    TestTransport() {
        Init(48000, 48);
        SetDrumTracks(0xffff);
    }
};
TestTransport MakeTransport() {
    return TestTransport{};
}

}  // namespace

// ---- Pattern edits ----

TEST(SequencerTransportTest, StepRowHeaderAndRecordedEditsComposeAtOneBoundary) {
    auto t = MakeTransport();
    t.pattern().tracks[15].steps[63].SetPad(5, 99);
    t.SetDrumTracks(0xfffe);  // Track 1 records note lanes, the others are kits
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 1, 12000, 0});
    RunTicks(t, 10);
    t.RecordInput(0, 65, 1, 101, 1);
    ASSERT_TRUE(t.RecordControl({PARAM_PAN, 0, 12345}, t.PatternEpoch()));
    // One recorded row, several individual steps (both mask halves), another
    // row and the global timing header all publish together after this step.
    t.ApplyPatternOp({SEQ_OP_SET_PAD, 2, 3, 9, 71, 0});
    t.ApplyPatternOp({SEQ_OP_SET_PARAM_LOCK, 2, 3, PARAM_PAN, 23456, 0});
    t.ApplyPatternOp({SEQ_OP_SET_NOTE_LANE, 2, 63, 2, uint16_t(75 | (90 << 8)), 48});
    t.ApplyPatternOp({SEQ_OP_TRACK_MUTE, 5, 0, 0, 0, 0});
    t.ApplyPatternOp({SEQ_OP_PATTERN_LENGTH, 0, 0, 0, 64, 0});
    EXPECT_EQ(t.PlaybackPattern().tracks[2].steps[3].pad_mask, 0);
    EXPECT_TRUE(t.PlaybackPattern().tracks[5].enabled);
    EXPECT_EQ(t.PlaybackPattern().length, 16);
    RunTicks(t, 116);
    const auto& playing = t.PlaybackPattern();
    EXPECT_EQ(playing.length, 64);
    EXPECT_EQ(playing.tracks[0].steps[0].notes[0].note, 65);
    EXPECT_EQ(playing.tracks[0].steps[0].param_locks[0].value, 12345);
    EXPECT_EQ(playing.tracks[2].steps[3].PadVelocity(9), 71);
    EXPECT_EQ(playing.tracks[2].steps[3].param_locks[0].value, 23456);
    EXPECT_EQ(playing.tracks[2].steps[63].notes[2].gate_ticks, 48);
    EXPECT_FALSE(playing.tracks[5].enabled);
    EXPECT_EQ(playing.tracks[15].steps[63].PadVelocity(5), 99);
    // The held recording's later release still patches the committed row.
    t.RecordInput(0, 65, 1, 0, 0);
    auto pending = std::make_unique<WaveX::Sequencer::Pattern>();
    t.CopyPatternRow(*pending, 0);
    const auto gate = pending->tracks[0].steps[0].notes[0].gate_ticks;
    RunTicks(t, 126);
    EXPECT_EQ(t.PlaybackPattern().tracks[0].steps[0].notes[0].gate_ticks, gate);
}

TEST(SequencerTransportTest, RepeatedTransportBarriersRetainEditsAndRestartOrder) {
    auto t = MakeTransport();
    const SeqTransportMessage play{SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 0};
    t.ApplyPatternOp({SEQ_OP_SET_STEP, 0, 0, 1, 100, 0});
    t.ApplyTransport(play);
    const auto epoch = t.scheduler().RunEpoch();
    // Model the bounded command drain: each Play remains a musical restart.
    for (uint8_t i = 0; i < 16; ++i) {
        t.ApplyPatternOp({SEQ_OP_SET_PAD, 0, 0, i, 100, 0});
        t.ApplyTransport(play);
    }
    EXPECT_EQ(t.scheduler().RunEpoch(), epoch + 16);
    const auto events = RunTicks(t, 1);
    ASSERT_EQ(events.size(), 16u);
    for (uint8_t pad = 0; pad < 16; ++pad) {
        EXPECT_EQ(events[pad].note, VOICE_PAD_FIRST_NOTE + pad);
        EXPECT_EQ(events[pad].frame, 0u);
    }
    t.ApplyTransport({SEQ_TRANSPORT_STOP, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 0});
    EXPECT_TRUE(RunTicks(t, 1).empty());
}

TEST(SequencerTransportTest, InvalidEditorCommandsDoNotInvalidateSnapshots) {
    auto t = MakeTransport();
    const auto revision = t.PatternRevision();
    for (const auto& invalid: {
             SeqPatternOpMessage{SEQ_OP_SET_STEP, 16, 0, 1, 100, 0},
             SeqPatternOpMessage{SEQ_OP_SET_PAD, 0, 64, 1, 60, 0},
             SeqPatternOpMessage{SEQ_OP_SET_PAD, 0, 0, 16, 60, 0},
             SeqPatternOpMessage{SEQ_OP_SET_PAD, 0, 0, 1, 128, 0},
             SeqPatternOpMessage{15, 0, 0, 1, 0, 0},  // SET_MELODIC is retired
             SeqPatternOpMessage{SEQ_OP_PATTERN_SCALE, 0, 0, 255, 0, 0},
             SeqPatternOpMessage{255, 0, 0, 0, 0, 0},
         })
        t.ApplyPatternOp(invalid);
    EXPECT_EQ(t.PatternRevision(), revision);
}

TEST(SequencerTransportTest, NarrowPublicationMatchesFullCopyEventStream) {
    auto narrow = MakeTransport();
    auto full = MakeTransport();
    for (auto* t: {&narrow, &full}) {
        auto& pattern = t->pattern();
        for (uint8_t track = 0; track < 4; ++track)
            for (uint8_t step = 0; step < 16; ++step) {
                auto& s = pattern.tracks[track].steps[step];
                s.on = step % 2 == 0;
                s.SetPad(track, 100);
                s.probability = 75;
                s.micro_offset = static_cast<int16_t>(step % 3 - 1);
                s.retrig_count = 2;
                s.retrig_rate_ticks = 4;
            }
        t->ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 0});
    }
    uint32_t random = 1234567;
    for (unsigned block = 0; block < 7000; ++block) {
        SCOPED_TRACE(block);
        if (block % 37 == 0) {
            random = random * 1664525u + 1013904223u;
            const auto track = static_cast<uint8_t>((random >> 8) % 4);
            const auto step = static_cast<uint8_t>((random >> 16) % 16);
            SeqPatternOpMessage edit;
            switch ((block / 37) % 8) {
                case 0:
                    edit = {SEQ_OP_SET_PAD,
                            track,
                            step,
                            uint8_t(random % 16),
                            uint16_t(1 + random % 127),
                            0};
                    break;
                case 1:
                    edit = {SEQ_OP_SET_STEP_MICRO, track, step, 2, 4, int16_t(int(random % 7) - 3)};
                    break;
                case 2:
                    edit = {SEQ_OP_SET_PARAM_LOCK, track, step, PARAM_PAN, uint16_t(random), 0};
                    break;
                case 3:
                    edit = {SEQ_OP_PATTERN_SWING, 0, 0, uint8_t(50 + random % 26), 0, 0};
                    break;
                case 4:
                    edit = {SEQ_OP_TRACK_MUTE, track, 0, uint8_t(random & 1), 0, 0};
                    break;
                case 5:
                    edit = {SEQ_OP_PATTERN_LENGTH, 0, 0, 0, uint16_t(8 + random % 9), 0};
                    break;
                case 6:
                    edit = {SEQ_OP_CLEAR_TRACK, track, 0, 0, 0, 0};
                    break;
                default:
                    edit = {SEQ_OP_TOGGLE_STEP, track, step, 0, 0, 0};
                    break;
            }
            narrow.ApplyPatternOp(edit);
            full.ApplyPatternOp(edit);
            // Mutable setup access marks the entire reference Pattern dirty,
            // reproducing the previous copy + all-row rescheduling policy.
            (void)full.pattern();
        }
        if (block == 2000 || block == 4000) {
            for (auto* t: {&narrow, &full}) {
                t->ApplyTransport({SEQ_TRANSPORT_STOP, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 0});
                t->ApplyTransport({SEQ_TRANSPORT_CONTINUE, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 3});
            }
        }
        TriggerEvent a[64], b[64];
        const auto count = narrow.Tick(a, 64);
        ASSERT_EQ(count, full.Tick(b, 64));
        for (size_t i = 0; i < count; ++i) {
            ASSERT_EQ(a[i].frame, b[i].frame);
            ASSERT_EQ(a[i].tick, b[i].tick);
            ASSERT_EQ(a[i].track, b[i].track);
            ASSERT_EQ(a[i].step, b[i].step);
            ASSERT_EQ(a[i].note, b[i].note);
            ASSERT_EQ(a[i].velocity, b[i].velocity);
            ASSERT_EQ(a[i].is_retrig, b[i].is_retrig);
            ASSERT_EQ(a[i].param_lock_count, b[i].param_lock_count);
            for (uint8_t lock = 0; lock < a[i].param_lock_count; ++lock) {
                ASSERT_EQ(a[i].param_locks[lock].param_id, b[i].param_locks[lock].param_id);
                ASSERT_EQ(a[i].param_locks[lock].value, b[i].param_locks[lock].value);
            }
        }
    }
}

// A clear skips the row mirror and zero-fills at commit; step edits after it
// in the same window still land, and a mute commits only the enabled flag.
TEST(SequencerTransportTest, ClearThenPadEditAndMuteCommitTogether) {
    auto t = MakeTransport();
    auto& pattern = t.pattern();
    for (uint8_t track = 0; track < 2; ++track)
        for (uint8_t step = 0; step < 16; ++step) {
            auto& s = pattern.tracks[track].steps[step];
            s.on = true;
            s.SetPad(0, 100);
        }
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 0});
    RunTicks(t, 1);
    t.ApplyPatternOp({SEQ_OP_CLEAR_TRACK, 0, 0, 0, 0, 0});
    t.ApplyPatternOp({SEQ_OP_SET_PAD, 0, 4, 0, 90, 0});
    t.ApplyPatternOp({SEQ_OP_TRACK_MUTE, 1, 0, 0, 0, 0});
    int step4 = 0;
    for (const auto& ev: RunTicks(t, 1900)) {
        if (ev.step < 2)
            continue;  // the boundary that publishes the edits
        EXPECT_NE(ev.track, 1) << "muted Track fired at step " << int(ev.step);
        if (ev.track == 0) {
            EXPECT_EQ(ev.step, 4) << "cleared step fired";
            ++step4;
        }
    }
    EXPECT_GE(step4, 1);
}

TEST(SequencerTransportTest, EditsPreserveFiredRetriggersAndRespectNewBoundaries) {
    for (int edit = 0; edit < 4; ++edit) {
        auto t = MakeTransport();
        auto& step = t.pattern().tracks[0].steps[0];
        step.on = true;
        step.SetPad(0, 100);
        step.retrig_count = 2;
        step.retrig_rate_ticks = 4;
        t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 0});
        if (edit == 0)
            t.ApplyPatternOp({SEQ_OP_SET_PAD, 1, 4, 3, 65, 0});
        else if (edit == 1)
            t.ApplyPatternOp({SEQ_OP_SET_STEP_MICRO, 0, 1, 0, 0, -18});
        else if (edit == 2)
            t.ApplyPatternOp({SEQ_OP_TRACK_MUTE, 0, 0, 0, 0, 0});
        else
            t.SetDrumTracks(0xfffe);  // the Track is rebound to a keyboard Voice
        const auto events = RunTicks(t, 60);
        std::vector<uint64_t> retrigger_frames;
        for (const auto& event: events)
            if (event.track == 0 && event.is_retrig)
                retrigger_frames.push_back(event.frame);
        const std::vector<uint64_t> expected = edit == 0   ? std::vector<uint64_t>{1000, 2000}
                                               : edit == 1 ? std::vector<uint64_t>{1000}
                                                           : std::vector<uint64_t>{};
        EXPECT_EQ(retrigger_frames, expected) << "edit " << edit;
    }
}

TEST(SequencerTransportTest, LaunchedPatternKeepsItsStepZeroRatchets) {
    auto t = MakeTransport();
    static WaveX::Sequencer::Pattern next{};
    next = {};
    auto& step = next.tracks[0].steps[0];
    step.on = true;
    step.SetPad(0, 100);
    step.retrig_count = 2;
    step.retrig_rate_ticks = 4;
    WaveX::Sequencer::Pattern* buffer = &next;
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 0});
    ASSERT_TRUE(t.LaunchPattern(buffer, 1));
    // 16 sixteenths at 120 BPM: the launch lands at frame 96000.
    const auto events = RunTicks(t, 2100);
    std::vector<uint64_t> retrigger_frames;
    for (const auto& event: events)
        if (event.track == 0 && event.is_retrig)
            retrigger_frames.push_back(event.frame);
    EXPECT_EQ(retrigger_frames, (std::vector<uint64_t>{97000, 98000}));
}

TEST(SequencerTransportTest, MicroOffsetIsClampedWithinOneStep) {
    auto t = MakeTransport();
    t.ApplyPatternOp({SEQ_OP_SET_STEP_MICRO, 0, 1, 0, 0, 30000});
    t.ApplyPatternOp({SEQ_OP_SET_STEP_MICRO, 0, 2, 0, 0, -30000});
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 0});
    RunTicks(t, 1);
    EXPECT_EQ(t.PlaybackPattern().tracks[0].steps[1].micro_offset, 23);
    EXPECT_EQ(t.PlaybackPattern().tracks[0].steps[2].micro_offset, -23);
}

TEST(SequencerTransportTest, PlaybackRowsIgnoreUncommittedEditorChanges) {
    auto t = MakeTransport();
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 0});
    t.ApplyPatternOp({SEQ_OP_TRACK_MUTE, 0, 0, 0, 0, 0});
    EXPECT_FALSE(t.pattern().tracks[0].enabled);
    EXPECT_TRUE(t.PlaybackPattern().tracks[0].enabled);
    RunTicks(t, 1);
    EXPECT_FALSE(t.PlaybackPattern().tracks[0].enabled);
}

TEST(SequencerTransportTest, SetStepOpEnablesStepWithVelocity) {
    auto t = MakeTransport();
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_SET_STEP, 2, 5, 1, 99, 0));

    const auto& step = t.pattern().tracks[2].steps[5];
    EXPECT_TRUE(step.on);
    EXPECT_EQ(step.velocity, 99);
}

TEST(SequencerTransportTest, ToggleStepFlipsOnOff) {
    auto t = MakeTransport();
    EXPECT_FALSE(t.pattern().tracks[0].steps[0].on);
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_TOGGLE_STEP, 0, 0, 0, 0, 0));
    EXPECT_TRUE(t.pattern().tracks[0].steps[0].on);
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_TOGGLE_STEP, 0, 0, 0, 0, 0));
    EXPECT_FALSE(t.pattern().tracks[0].steps[0].on);
}

TEST(SequencerTransportTest, VelocityAndProbabilityAreClamped) {
    auto t = MakeTransport();
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_SET_STEP, 0, 0, 1, 500 /*vel*/, 0));
    EXPECT_EQ(t.pattern().tracks[0].steps[0].velocity, 127);
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_SET_STEP_PROB, 0, 0, 200 /*prob*/, 0, 0));
    EXPECT_EQ(t.pattern().tracks[0].steps[0].probability, 100);
}

TEST(SequencerTransportTest, MicroOffsetAndRetrigOpAppliesSignedOffset) {
    auto t = MakeTransport();
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_SET_STEP_MICRO, 1, 3, 2 /*count*/, 8 /*rate*/, -5));
    const auto& s = t.pattern().tracks[1].steps[3];
    EXPECT_EQ(s.retrig_count, 2);
    EXPECT_EQ(s.retrig_rate_ticks, 8);
    EXPECT_EQ(s.micro_offset, -5);
}

TEST(SequencerTransportTest, PatternScopedOpsAreClamped) {
    auto t = MakeTransport();
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_PATTERN_LENGTH, 0, 0, 0, 999, 0));
    EXPECT_EQ(t.pattern().length, WaveX::Sequencer::kMaxSteps);
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_PATTERN_SWING, 0, 0, 200, 0, 0));
    EXPECT_EQ(t.pattern().swing, 75);
    t.ApplyPatternOp(SeqPatternOpMessage(
        SEQ_OP_PATTERN_SCALE, 0, 0, static_cast<uint8_t>(StepScale::EighthTriplet), 0, 0));
    EXPECT_EQ(t.pattern().scale, StepScale::EighthTriplet);
}

TEST(SequencerTransportTest, TrackMuteOpTogglesEnabled) {
    auto t = MakeTransport();
    EXPECT_TRUE(t.pattern().tracks[4].enabled);
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_TRACK_MUTE, 4, 0, 0 /*disable*/, 0, 0));
    EXPECT_FALSE(t.pattern().tracks[4].enabled);
}

TEST(SequencerTransportTest, OutOfRangeEditsAreSilentNoOps) {
    auto t = MakeTransport();
    // track 99 / step 99 are out of range - must not crash or corrupt.
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_SET_STEP, 99, 99, 1, 100, 0));
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_TRACK_MUTE, 200, 0, 0, 0, 0));
    // Nothing enabled anywhere.
    for (uint8_t tr = 0; tr < WaveX::Sequencer::kMaxTracks; ++tr)
        for (uint8_t st = 0; st < WaveX::Sequencer::kMaxSteps; ++st)
            EXPECT_FALSE(t.pattern().tracks[tr].steps[st].on);
}

TEST(SequencerTransportTest, PatternLengthAndSwingClampAtTheLowEndToo) {
    auto t = MakeTransport();
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_PATTERN_LENGTH, 0, 0, 0, 0 /*len*/, 0));
    EXPECT_EQ(t.pattern().length, 1) << "length 0 must clamp to 1, not disable the pattern";
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_PATTERN_SWING, 0, 0, 10 /*swing*/, 0, 0));
    EXPECT_EQ(t.pattern().swing, 50) << "swing below straight must clamp to 50";
}

TEST(SequencerTransportTest, InvalidScaleValueIsIgnored) {
    auto t = MakeTransport();
    const StepScale before = t.pattern().scale;
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_PATTERN_SCALE, 0, 0, 200 /*bogus*/, 0, 0));
    EXPECT_EQ(t.pattern().scale, before) << "an unknown scale byte from the wire must not land";
}

TEST(SequencerTransportTest, RetrigCountIsClampedToMax) {
    auto t = MakeTransport();
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_SET_STEP_MICRO, 0, 0, 200 /*count*/, 8, 0));
    EXPECT_EQ(t.pattern().tracks[0].steps[0].retrig_count, WaveX::Sequencer::kMaxRetrigCount);
}

TEST(SequencerTransportTest, ParamLockSetOverwriteAndClear) {
    auto t = MakeTransport();
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_SET_PARAM_LOCK, 0, 0, 5 /*param*/, 200, 0));
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_SET_PARAM_LOCK, 0, 0, 5 /*param*/, 300, 0));
    // Same param id overwrites in place, not a second slot.
    const auto& s = t.pattern().tracks[0].steps[0];
    EXPECT_EQ(s.param_locks[0].param_id, 5);
    EXPECT_EQ(s.param_locks[0].value, 300);
    EXPECT_EQ(s.param_locks[1].param_id, 0);

    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_CLEAR_PARAM_LOCKS, 0, 0, 0, 0, 0));
    EXPECT_EQ(t.pattern().tracks[0].steps[0].param_locks[0].param_id, 0);
}

TEST(SequencerTransportTest, ParamLockIdZeroIsRejected) {
    auto t = MakeTransport();
    // param_id 0 marks a free slot; accepting it from the wire would create
    // an "unused" lock carrying a value.
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_SET_PARAM_LOCK, 0, 0, 0 /*param*/, 123, 0));
    EXPECT_EQ(t.pattern().tracks[0].steps[0].param_locks[0].param_id, 0);
    EXPECT_EQ(t.pattern().tracks[0].steps[0].param_locks[0].value, 0);
}

// A 5th distinct lock on a 4-slot step evicts the OLDEST (slot 0 shifts
// out), per param-locks-and-modulation.md §2 - not the newest, and not a
// silent drop.
TEST(SequencerTransportTest, FifthParamLockEvictsTheOldest) {
    auto t = MakeTransport();
    for (uint8_t id = 2; id <= 5; ++id)
        t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_SET_PARAM_LOCK, 0, 0, id, id * 100, 0));
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_SET_PARAM_LOCK, 0, 0, 6, 600, 0));

    const auto& s = t.pattern().tracks[0].steps[0];
    // Locks 3..6 survive, in shifted order; lock 2 is gone.
    EXPECT_EQ(s.param_locks[0].param_id, 3);
    EXPECT_EQ(s.param_locks[1].param_id, 4);
    EXPECT_EQ(s.param_locks[2].param_id, 5);
    EXPECT_EQ(s.param_locks[3].param_id, 6);
    EXPECT_EQ(s.param_locks[3].value, 600);
}

// ---- Internal-clock transport ----

TEST(SequencerTransportTest, InternalPlayStartsSchedulerImmediately) {
    auto t = MakeTransport();
    t.pattern().length = 1;
    t.pattern().scale = StepScale::Quarter;
    t.pattern().tracks[0].steps[0].on = true;
    t.pattern().tracks[0].steps[0].SetPad(0, 100);

    // 120 BPM, internal.
    t.ApplyTransport(
        SeqTransportMessage(SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12000, 0));
    EXPECT_TRUE(t.IsPlaying());
    EXPECT_FALSE(t.UsingMidiSync());

    auto events = RunTicks(t, 2500);  // ~5 beats worth
    ASSERT_GE(events.size(), 4u);
    // First hit at frame 0 (downbeat fires immediately).
    EXPECT_EQ(events[0].frame, 0u);
    EXPECT_EQ(events[1].frame, 24000u);  // one beat = 24000 frames @120bpm/48k
}

TEST(SequencerTransportTest, RuntimePatternEditTakesEffectAfterTheCurrentStepBoundary) {
    auto t = MakeTransport();
    t.pattern().length = 2;
    t.pattern().tracks[0].steps[0].on = true;
    t.pattern().tracks[0].steps[0].SetPad(0, 100);

    t.ApplyTransport(
        SeqTransportMessage(SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12000, 0));
    ASSERT_EQ(RunTicks(t, 1).size(), 1u);  // step 0 at frame 0

    // This edit arrives during step 0. Its step-1 hit must not appear at the
    // boundary that completes the step currently being scheduled.
    t.ApplyPatternOp(SeqPatternOpMessage(SEQ_OP_SET_PAD, 0, 1, 0, 100, 0));
    EXPECT_TRUE(RunTicks(t, 124).empty());
    EXPECT_TRUE(RunTicks(t, 1).empty()) << "the just-crossed step uses active Pattern";

    // The pending copy committed immediately after that crossing, so the
    // following loop observes it without a partial Pattern read.
    const auto later = RunTicks(t, 250);
    ASSERT_EQ(later.size(), 2u);
    EXPECT_EQ(later[0].step, 0);
    EXPECT_EQ(later[1].step, 1);
}

TEST(SequencerTransportTest, StopHaltsPlayback) {
    auto t = MakeTransport();
    t.pattern().length = 1;
    t.pattern().scale = StepScale::Quarter;
    t.pattern().tracks[0].steps[0].on = true;
    t.pattern().tracks[0].steps[0].SetPad(0, 100);

    t.ApplyTransport(
        SeqTransportMessage(SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12000, 0));
    RunTicks(t, 100);
    t.ApplyTransport(
        SeqTransportMessage(SEQ_TRANSPORT_STOP, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12000, 0));
    EXPECT_FALSE(t.IsPlaying());
    auto events = RunTicks(t, 2000);
    EXPECT_TRUE(events.empty());
}

TEST(SequencerTransportTest, StopIgnoresStaleFrontendSettings) {
    auto t = MakeTransport();
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_MIDI, SEQ_INPUT_LIVE_RECORD, 2, 15300, 0});
    const auto before = t.SessionSettings();
    t.ApplyTransport(SeqTransportMessage{});
    EXPECT_FALSE(t.IsPlaying());
    const auto after = t.SessionSettings();
    EXPECT_EQ(after.clock_source, before.clock_source);
    EXPECT_EQ(after.input_mode, before.input_mode);
    EXPECT_EQ(after.quantize, before.quantize);
    EXPECT_EQ(after.tempo_bpm_x100, before.tempo_bpm_x100);
    EXPECT_TRUE(RunTicks(t, 100).empty());
}

TEST(SequencerTransportTest, TempoFromTransportMessageDrivesTiming) {
    auto t = MakeTransport();
    t.pattern().length = 1;
    t.pattern().scale = StepScale::Quarter;
    t.pattern().tracks[0].steps[0].on = true;
    t.pattern().tracks[0].steps[0].SetPad(0, 100);

    // 60 BPM => one beat = 48000 frames.
    t.ApplyTransport(
        SeqTransportMessage(SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 6000, 0));
    EXPECT_DOUBLE_EQ(t.TempoBpm(), 60.0);
    auto events = RunTicks(t, 3000);
    ASSERT_GE(events.size(), 2u);
    EXPECT_EQ(events[0].frame, 0u);
    EXPECT_EQ(events[1].frame, 48000u);
}

TEST(SequencerTransportTest, TempoIsClampedToOneBpmMinimum) {
    auto t = MakeTransport();
    t.ApplyTransport(
        SeqTransportMessage(SEQ_TRANSPORT_CONFIGURE, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 0, 0));
    EXPECT_DOUBLE_EQ(t.TempoBpm(), 1.0) << "tempo_bpm_x100 = 0 must clamp, not stop time";
}

// SPP is measured in sixteenths, independently of the Pattern scale.
TEST(SequencerTransportTest, InternalContinueLocatesRequestedPosition) {
    auto t = MakeTransport();
    t.pattern().length = 4;
    t.pattern().scale = StepScale::Quarter;
    t.pattern().tracks[0].steps[0].on = true;
    t.pattern().tracks[0].steps[0].SetPad(0, 100);
    t.pattern().tracks[0].steps[2].on = true;
    t.pattern().tracks[0].steps[2].SetPad(0, 100);

    t.ApplyTransport(
        SeqTransportMessage(SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12000, 0));
    RunTicks(t, 300);  // partway into the pattern
    t.ApplyTransport(
        SeqTransportMessage(SEQ_TRANSPORT_STOP, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12000, 0));
    ASSERT_FALSE(t.IsPlaying());

    t.ApplyTransport(SeqTransportMessage(
        SEQ_TRANSPORT_CONTINUE, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12000, 8));
    EXPECT_TRUE(t.IsPlaying());
    auto events = RunTicks(t, 10);
    ASSERT_FALSE(events.empty());
    EXPECT_EQ(events[0].step, 2) << "SPP 8 is quarter-note step 2";
    EXPECT_EQ(events[0].frame, 0u) << "and the downbeat fires immediately";
}

// CONTINUE in MIDI mode arms (like PLAY) and starts on the master's
// MIDI CONTINUE, not by itself.
TEST(SequencerTransportTest, MidiContinueWaitsForFirstClockAtSpp) {
    auto t = MakeTransport();
    t.pattern().length = 1;
    t.pattern().scale = StepScale::Quarter;
    t.pattern().tracks[0].steps[0].on = true;
    t.pattern().tracks[0].steps[0].SetPad(0, 100);

    t.ApplyTransport(
        SeqTransportMessage(SEQ_TRANSPORT_CONTINUE, SEQ_CLOCK_MIDI, SEQ_INPUT_PLAY, 0, 12000, 0));
    EXPECT_TRUE(t.IsArmed());
    EXPECT_FALSE(t.IsPlaying());

    // MIDI CONTINUE with SPP 8 (sixteenths) = 8 * 24 internal ticks.
    t.OnMidiClock(MidiClockEventMessage(MIDI_CLK_SPP, 0, 0, 0, 8));
    t.OnMidiClock(MidiClockEventMessage(MIDI_CLK_CONTINUE, 0, 0, 0, 0));
    EXPECT_FALSE(t.IsPlaying());
    t.OnMidiClock(MidiClockEventMessage(MIDI_CLK_TICK, 0, 1, 0, 0));
    EXPECT_TRUE(t.IsPlaying());
    EXPECT_FALSE(t.IsArmed());
    EXPECT_DOUBLE_EQ(t.follower().PhaseTicks(), 8.0 * 24.0);
}

// A standalone SPP message repositions the follower without touching the
// scheduler's armed/playing state.
TEST(SequencerTransportTest, SppRepositionsFollowerPhase) {
    auto t = MakeTransport();
    t.ApplyTransport(
        SeqTransportMessage(SEQ_TRANSPORT_CONFIGURE, SEQ_CLOCK_MIDI, SEQ_INPUT_PLAY, 0, 12000, 0));
    ASSERT_FALSE(t.IsPlaying());

    t.OnMidiClock(MidiClockEventMessage(MIDI_CLK_SPP, 0, 0, 0, /*spp_beats16=*/32));
    EXPECT_DOUBLE_EQ(t.follower().PhaseTicks(), 32.0 * 24.0);
    EXPECT_FALSE(t.IsPlaying()) << "SPP alone must not start the scheduler";
}

// MIDI START while NOT armed (no PLAY from the UI) must not start playback -
// the user's transport intent gates the master's.
TEST(SequencerTransportTest, UnarmedMidiStartDoesNotStartScheduler) {
    auto t = MakeTransport();
    t.pattern().tracks[0].steps[0].on = true;
    t.pattern().tracks[0].steps[0].SetPad(0, 100);
    t.ApplyTransport(
        SeqTransportMessage(SEQ_TRANSPORT_STOP, SEQ_CLOCK_MIDI, SEQ_INPUT_PLAY, 0, 12000, 0));

    t.OnMidiClock(MidiClockEventMessage(MIDI_CLK_START, 0, 0, 0, 0));
    EXPECT_FALSE(t.IsPlaying());
}

// ---- Playhead feedback ----

TEST(SequencerTransportTest, PlayheadReportsStepAndBpm) {
    auto t = MakeTransport();
    t.pattern().length = 4;
    t.pattern().scale = StepScale::Sixteenth;
    for (int i = 0; i < 4; ++i) {
        t.pattern().tracks[0].steps[i].on = true;
        t.pattern().tracks[0].steps[i].SetPad(0, 100);
    }

    t.ApplyTransport(
        SeqTransportMessage(SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12000, 0));

    SeqPlayheadMessage ph0 = t.BuildPlayhead();
    EXPECT_EQ(ph0.playing, 1);
    EXPECT_EQ(ph0.sync_state, 0);  // internal
    EXPECT_EQ(ph0.measured_bpm_x100, 12000);

    // Advance ~2.5 sixteenth-notes (each = 24 ticks = 125 blocks @120/48k).
    RunTicks(t, 300);
    SeqPlayheadMessage ph = t.BuildPlayhead();
    EXPECT_EQ(ph.playing, 1);
    // Somewhere within the 4-step pattern.
    EXPECT_LT(ph.step, 4);
}

// ---- MIDI-slave transport ----

TEST(SequencerTransportTest, MidiPlayWaitsForClockAfterStart) {
    auto t = MakeTransport();
    t.pattern().length = 1;
    t.pattern().scale = StepScale::Quarter;
    t.pattern().tracks[0].steps[0].on = true;
    t.pattern().tracks[0].steps[0].SetPad(0, 100);

    t.ApplyTransport(
        SeqTransportMessage(SEQ_TRANSPORT_PLAY, SEQ_CLOCK_MIDI, SEQ_INPUT_PLAY, 0, 12000, 0));
    EXPECT_TRUE(t.UsingMidiSync());
    EXPECT_TRUE(t.IsArmed());
    EXPECT_FALSE(t.IsPlaying());  // not started until MIDI START

    // A few ticks with no clock: still not playing.
    RunTicks(t, 10);
    EXPECT_FALSE(t.IsPlaying());

    // MIDI START prepares playback; the next clock is the downbeat.
    t.OnMidiClock(MidiClockEventMessage(MIDI_CLK_START, 0, 0, 0, 0));
    EXPECT_FALSE(t.IsPlaying());
    t.OnMidiClock(MidiClockEventMessage(MIDI_CLK_TICK, 0, 1, 0, 0));
    EXPECT_TRUE(t.IsPlaying());
    EXPECT_FALSE(t.IsArmed());
}

TEST(SequencerTransportTest, MidiClockLocksAndTracksTempo) {
    auto t = MakeTransport();
    t.pattern().length = 1;
    t.pattern().scale = StepScale::Sixteenth;
    t.pattern().tracks[0].steps[0].on = true;
    t.pattern().tracks[0].steps[0].SetPad(0, 100);

    t.ApplyTransport(
        SeqTransportMessage(SEQ_TRANSPORT_PLAY, SEQ_CLOCK_MIDI, SEQ_INPUT_PLAY, 0, 12000, 0));
    t.OnMidiClock(MidiClockEventMessage(MIDI_CLK_START, 0, 0, 0, 0));

    // Feed a clean 140 BPM clock; follower should lock and report ~140.
    FeedMidiClocks(t, 24, 140.0);

    EXPECT_EQ(t.SyncState(), SyncLockState::Locked);
    SeqPlayheadMessage ph = t.BuildPlayhead();
    EXPECT_EQ(ph.sync_state, 2);  // locked
    EXPECT_NEAR(ph.measured_bpm_x100 / 100.0, 140.0, 1.0);
}

TEST(SequencerTransportTest, MidiStopHaltsScheduler) {
    auto t = MakeTransport();
    t.pattern().length = 1;
    t.pattern().scale = StepScale::Sixteenth;
    t.pattern().tracks[0].steps[0].on = true;
    t.pattern().tracks[0].steps[0].SetPad(0, 100);

    t.ApplyTransport(
        SeqTransportMessage(SEQ_TRANSPORT_PLAY, SEQ_CLOCK_MIDI, SEQ_INPUT_PLAY, 0, 12000, 0));
    t.OnMidiClock(MidiClockEventMessage(MIDI_CLK_START, 0, 0, 0, 0));
    FeedMidiClocks(t, 8, 120.0);
    EXPECT_TRUE(t.IsPlaying());

    t.OnMidiClock(MidiClockEventMessage(MIDI_CLK_STOP, 0, 0, 0, 0));
    EXPECT_FALSE(t.IsPlaying());
}

// ---- Mode fields ----

TEST(SequencerTransportTest, InputModeStoredFromTransport) {
    auto t = MakeTransport();
    t.ApplyTransport(SeqTransportMessage(
        SEQ_TRANSPORT_CONFIGURE, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 1, 12000, 0));
    EXPECT_EQ(t.InputMode(), SEQ_INPUT_LIVE_RECORD);
}

TEST(SequencerTransportTest, InternalClockHas24PpqnAndStopWinsOverBacklog) {
    for (uint16_t bpm: {2000, 12000, 30000}) {
        auto t = MakeTransport();
        t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 0, 0, bpm, 0});
        unsigned ticks = 0, starts = 0;
        TriggerEvent events[32];
        SeqClockOutMessage out;
        for (unsigned ms = 0; ms < 60000; ++ms) {
            t.Tick(events, 32);
            while (t.PopClockOut(out)) {
                ticks += out.event == MIDI_CLK_TICK;
                starts += out.event == MIDI_CLK_START;
            }
        }
        EXPECT_EQ(starts, 1u);
        EXPECT_NEAR(ticks, bpm * 24.0 / 100, 1.0);
        RunTicks(t, 10000);  // foreground blocked: clocks fill the ring
        EXPECT_GT(t.ClockOutputDrops(), 0u);
        t.ApplyTransport({SEQ_TRANSPORT_STOP, SEQ_CLOCK_INTERNAL, 0, 0, bpm, 0});
        t.Tick(events, 32);
        ASSERT_TRUE(t.PopClockOut(out));
        EXPECT_EQ(out.event, MIDI_CLK_STOP);
        EXPECT_FALSE(t.PopClockOut(out));
    }
}

TEST(SequencerTransportTest, ContinuePublishesSppBeforeContinueAndClock) {
    auto t = MakeTransport();
    t.ApplyTransport({SEQ_TRANSPORT_CONTINUE, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 16383});
    RunTicks(t, 1);
    SeqClockOutMessage out;
    ASSERT_TRUE(t.PopClockOut(out));
    EXPECT_EQ(out.event, MIDI_CLK_SPP);
    EXPECT_EQ(out.spp_beats16, 16383);
    ASSERT_TRUE(t.PopClockOut(out));
    EXPECT_EQ(out.event, MIDI_CLK_CONTINUE);
    ASSERT_TRUE(t.PopClockOut(out));
    EXPECT_EQ(out.event, MIDI_CLK_TICK);
    EXPECT_FALSE(t.PopClockOut(out));
}

TEST(SequencerTransportTest, ExpiredClockTicksAreCountedAsDrops) {
    auto t = MakeTransport();
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 0});
    RunTicks(t, 1000);  // 48 ticks queued, all but the last few over 50 ms old
    SeqClockOutMessage out;
    unsigned sent = 0;
    while (t.PopClockOut(out))
        sent += out.event == MIDI_CLK_TICK;
    EXPECT_GT(t.ClockOutputDrops(), 30u);
    EXPECT_EQ(sent, 48u - t.ClockOutputDrops() + t.ClockOutputRecovered());
}

TEST(SequencerTransportTest, DroppedClockTicksAreRepaidAtMostOnePerFreshTick) {
    auto t = MakeTransport();
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 0});
    RunTicks(t, 1000);  // a one-second main-loop stall
    SeqClockOutMessage out;
    unsigned sent = 0, fresh = 0, extra = 0, last_seq = 0;
    bool doubled = false;
    for (int block = 0; block < 4000; ++block) {
        RunTicks(t, 1);
        while (t.PopClockOut(out)) {
            if (out.event != MIDI_CLK_TICK)
                continue;
            ++sent;
            if (out.tick_seq == last_seq) {
                doubled |= ++extra > 1;  // more than one repaid tick per fresh one
            } else {
                last_seq = out.tick_seq;
                extra = 0;
                ++fresh;
            }
        }
    }
    const uint32_t drops = t.ClockOutputDrops();
    EXPECT_GT(drops, 30u);
    EXPECT_FALSE(doubled);
    EXPECT_EQ(t.ClockOutputRecovered(), drops);
    EXPECT_EQ(sent, last_seq);  // the slave has seen every tick
    t.ApplyTransport({SEQ_TRANSPORT_STOP, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 0});
    RunTicks(t, 1);
    while (t.PopClockOut(out))
        EXPECT_NE(out.event, MIDI_CLK_TICK);
}

TEST(SequencerTransportTest, MidiSourceIsPinnedAndProjectStopDisarms) {
    auto t = MakeTransport();
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_MIDI, 0, 0, 12000, 0});
    t.OnMidiClock({MIDI_CLK_START, 1, 0, 0, 0});
    t.OnMidiClock({MIDI_CLK_TICK, 0, 1, 20833, 0});
    EXPECT_FALSE(t.IsPlaying());
    t.OnMidiClock({MIDI_CLK_TICK, 1, 1, 0, 0});
    EXPECT_TRUE(t.IsPlaying());
    t.OnMidiClock({MIDI_CLK_STOP, 0, 1, 0, 0});
    EXPECT_TRUE(t.IsPlaying());
    RunTicks(t, 50);
    SeqClockOutMessage out;
    EXPECT_FALSE(t.PopClockOut(out));  // never echo the master
    t.StopForProject();
    t.OnMidiClock({MIDI_CLK_START, 1, 1, 0, 0});
    t.OnMidiClock({MIDI_CLK_TICK, 1, 2, 0, 0});
    EXPECT_FALSE(t.IsPlaying());
}

TEST(SequencerTransportTest, SppContinueSkipsHistoryAndPreservesLocateAcrossDuplicateStop) {
    auto t = MakeTransport();
    t.pattern().length = 16;
    for (auto& step: t.pattern().tracks[0].steps) {
        step.on = true;
        step.SetPad(0, 100);
    }
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_MIDI, 0, 0, 12000, 0});
    t.OnMidiClock({MIDI_CLK_SPP, 0, 0, 0, 16383});
    t.OnMidiClock({MIDI_CLK_STOP, 0, 0, 0, 0});
    t.OnMidiClock({MIDI_CLK_CONTINUE, 0, 0, 0, 0});
    EXPECT_TRUE(RunTicks(t, 10).empty());
    t.OnMidiClock({MIDI_CLK_TICK, 0, 1, 0, 0});
    const auto notes = RunTicks(t, 1);
    ASSERT_EQ(notes.size(), 1u);
    EXPECT_EQ(notes[0].step, 15);
    EXPECT_EQ(notes[0].frame, 0u);
    EXPECT_EQ(t.scheduler().PlayheadLoop(), 1023u);
}

TEST(SequencerTransportTest, ClockSequenceGapDoesNotDivideAdjacentInterval) {
    auto t = MakeTransport();
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_MIDI, 0, 0, 12000, 0});
    t.OnMidiClock({MIDI_CLK_START, 0, 0, 0, 0});
    FeedMidiClocks(t, 24, 120);
    RunTicks(t, 42);
    t.OnMidiClock({MIDI_CLK_TICK, 0, 25, 20833, 0});
    EXPECT_NEAR(t.follower().MeasuredBpm(), 120, 0.1);
    const auto phase = t.follower().PhaseErrorTicks();
    t.OnMidiClock({MIDI_CLK_TICK, 0, 25, 10000, 0});
    EXPECT_DOUBLE_EQ(t.follower().PhaseErrorTicks(), phase);
}

TEST(SequencerTransportTest, FailedTransportRetriesLatestStateAndContinuePair) {
    auto t = MakeTransport();
    SeqClockOutMessage out;
    t.ApplyTransport({SEQ_TRANSPORT_CONTINUE, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 99});
    RunTicks(t, 1);
    ASSERT_TRUE(t.PopClockOut(out));
    EXPECT_EQ(out.event, MIDI_CLK_SPP);
    ASSERT_TRUE(t.PopClockOut(out));
    EXPECT_EQ(out.event, MIDI_CLK_CONTINUE);
    t.ClockOutFailed(out);
    ASSERT_TRUE(t.PopClockOut(out));
    EXPECT_EQ(out.event, MIDI_CLK_SPP);
    EXPECT_EQ(out.spp_beats16, 99);
    t.ClockOutFailed(out);
    t.ApplyTransport({SEQ_TRANSPORT_STOP, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 0});
    RunTicks(t, 1);
    ASSERT_TRUE(t.PopClockOut(out));
    EXPECT_EQ(out.event, MIDI_CLK_STOP);
    t.ClockOutFailed(out);
    ASSERT_TRUE(t.PopClockOut(out));
    EXPECT_EQ(out.event, MIDI_CLK_STOP);
    EXPECT_FALSE(t.PopClockOut(out));
}

TEST(SequencerTransportTest, MidiStartPreservesEarlyFirstStepAtDownbeat) {
    auto t = MakeTransport();
    t.pattern().tracks[0].steps[0].on = true;
    t.pattern().tracks[0].steps[0].SetPad(0, 100);
    t.pattern().tracks[0].steps[0].micro_offset = -6;
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_MIDI, 0, 0, 12000, 0});
    t.OnMidiClock({MIDI_CLK_START, 0, 0, 0, 0});
    t.OnMidiClock({MIDI_CLK_TICK, 0, 1, 0, 0});
    const auto events = RunTicks(t, 1);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].step, 0);
    EXPECT_EQ(events[0].frame, 0u);
}

TEST(SequencerTransportTest, ExtremeInputTempoSaturatesWireReadback) {
    auto t = MakeTransport();
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_MIDI, 0, 0, 12000, 0});
    t.OnMidiClock({MIDI_CLK_START, 0, 0, 0, 0});
    for (uint16_t i = 1; i <= 10; ++i) {
        RunTicks(t, 4);
        t.OnMidiClock({MIDI_CLK_TICK, 0, i, 3800, 0});
    }
    EXPECT_EQ(t.BuildPlayhead().measured_bpm_x100, 65535);
}

TEST(SequencerTransportTest, StepRecordAdvancesAfterChordAndReplacementKeepsReleaseIdentity) {
    auto t = MakeTransport();
    t.SetDrumTracks(0);  // keyboard Voices: record note lanes
    t.ApplyTransport(
        {SEQ_TRANSPORT_CONFIGURE, SEQ_CLOCK_INTERNAL, SEQ_INPUT_STEP_RECORD, 1, 12000, 0});
    for (uint8_t i = 0; i < 5; ++i)
        t.RecordInput(0, static_cast<uint8_t>(60 + i), 1, 100, 1);
    EXPECT_EQ(t.pattern().tracks[0].steps[0].notes[0].note, 64);
    for (uint8_t i = 0; i < 5; ++i)
        t.RecordInput(0, static_cast<uint8_t>(60 + i), 1, 0, 0);
    t.RecordInput(0, 70, 1, 100, 1);
    EXPECT_EQ(t.pattern().tracks[0].steps[1].notes[0].note, 70);
    SeqNotesMessage reply;
    t.BuildNotes({1, 0, 0, 0}, reply);
    EXPECT_TRUE(IsValidSeqNotes(reply));
    EXPECT_EQ(reply.notes[0].note, 64);
}
TEST(SequencerTransportTest, LiveRecordQuantizationDurationAndSongSafeEpochs) {
    auto t = MakeTransport();
    t.SetDrumTracks(0);  // keyboard Voices: record note lanes
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 1, 12000, 0});
    RunTicks(t, 100);  // 19.2 ticks -> step 1 on nearest-step capture
    t.RecordInput(0, 0, 1, 127, 1);
    RunTicks(t, 250);
    t.RecordInput(0, 0, 1, 0, 0);
    const auto& step = t.pattern().tracks[0].steps[1];
    EXPECT_EQ(step.notes[0].note, 0);
    EXPECT_EQ(step.notes[0].velocity, 127);
    EXPECT_EQ(step.notes[0].gate_ticks, 48);
    EXPECT_EQ(step.micro_offset, 0);
    t.ApplyTransport(
        {SEQ_TRANSPORT_CONFIGURE, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 0, 12000, 0});
    t.RecordInput(0, 72, 1, 110, 1);  // 67.2 ticks -> step 2 + 19 ticks
    EXPECT_EQ(t.pattern().tracks[0].steps[2].micro_offset, 19);
    auto replacement = std::make_unique<WaveX::Sequencer::Pattern>();
    auto* replacement_buffer = replacement.get();
    t.ReplacePattern(replacement_buffer);
    t.RecordInput(0, 72, 1, 0, 0);
    EXPECT_EQ(t.pattern().tracks[0].steps[2].notes[0].velocity, 0);
}
TEST(SequencerTransportTest, LiveEraseOnlyMatchingPitchOnArmedTrack) {
    auto t = MakeTransport();
    t.SetDrumTracks(0);  // keyboard Voices: record note lanes
    for (uint8_t track = 0; track < 2; ++track) {
        auto& row = t.pattern().tracks[track];
        row.steps[0].on = true;
        row.steps[0].notes[0] = {60, 100, 24};
        row.steps[0].notes[1] = {64, 100, 24};
    }
    t.ApplyPatternOp({SEQ_OP_PATTERN_LENGTH, 0, 0, 0, 16, 0});
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_ERASE, 1, 12000, 0});
    t.RecordInput(0, 60, 1, 100, 1);
    auto events = RunTicks(t, 1);
    ASSERT_EQ(events.size(), 3u);
    EXPECT_EQ(t.pattern().tracks[0].steps[0].notes[0].velocity, 0);
    EXPECT_EQ(t.pattern().tracks[1].steps[0].notes[0].velocity, 100);
}

TEST(SequencerTransportTest, ManualLaneReplacementInvalidatesHeldCaptureGate) {
    auto t = MakeTransport();
    t.SetDrumTracks(0);  // keyboard Voices: record note lanes
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 1, 12000, 0});
    t.RecordInput(0, 60, 1, 100, 1);
    RunTicks(t, 250);
    t.ApplyPatternOp({SEQ_OP_SET_NOTE_LANE, 0, 0, 0, 72 | (110 << 8), 96});
    t.RecordInput(0, 60, 1, 0, 0);
    const auto& lane = t.pattern().tracks[0].steps[0].notes[0];
    EXPECT_EQ(lane.note, 72);
    EXPECT_EQ(lane.velocity, 110);
    EXPECT_EQ(lane.gate_ticks, 96);
}

TEST(SequencerTransportTest, HalfStepRecordUsesSharedOffsetAndPreservesReleaseDuration) {
    auto t = MakeTransport();
    t.SetDrumTracks(0);  // keyboard Voices: record note lanes
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 2, 12000, 0});
    RunTicks(t, 62);  // 11.904 ticks -> half of a 24-tick step
    t.RecordInput(0, 60, 1, 100, 1);
    EXPECT_EQ(t.pattern().tracks[0].steps[0].micro_offset, 12);
    RunTicks(t, 250);
    t.RecordInput(0, 60, 1, 0, 0);
    EXPECT_EQ(t.pattern().tracks[0].steps[0].notes[0].gate_ticks, 48);
    SeqNotesMessage reply;
    t.BuildNotes({1, 0, 0, 0}, reply);
    EXPECT_EQ(reply.quantize, 2);
    EXPECT_TRUE(IsValidSeqNotes(reply));
}

TEST(SequencerTransportTest, LiveLocksCaptureContainingStepWithoutChangingNotes) {
    auto t = MakeTransport();
    t.ApplyPatternOp({SEQ_OP_RECORD_TARGET, 2, 7, 0, 0, 0});
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 1, 12000, 0});
    RunTicks(t, 100);  // 19.2 ticks: note quantization would choose step 1.
    const auto epoch = t.PatternEpoch();
    EXPECT_TRUE(t.RecordControl({PARAM_FILTER_CUTOFF, 2, 12000}, epoch));
    const auto& step = t.pattern().tracks[2].steps[0];
    EXPECT_EQ(step.param_locks[0].param_id, PARAM_FILTER_CUTOFF);
    EXPECT_EQ(step.param_locks[0].value, 12000);
    EXPECT_FALSE(step.on);  // motion alone never creates notes or pad hits
    EXPECT_EQ(step.pad_mask, 0);
    const auto revision = t.PatternRevision();
    EXPECT_FALSE(t.RecordControl({PARAM_FILTER_CUTOFF, 2, 12000}, epoch));
    EXPECT_EQ(t.PatternRevision(), revision);
    EXPECT_TRUE(t.RecordControl({PARAM_FILTER_CUTOFF, 2, 13000}, epoch));
    EXPECT_EQ(step.param_locks[0].value, 13000);
    EXPECT_EQ(step.param_locks[1].param_id, 0);
    RunTicks(t, 40);
    EXPECT_TRUE(t.RecordControl({PARAM_PAN, 2, 44000}, epoch));
    EXPECT_EQ(t.pattern().tracks[2].steps[1].param_locks[0].param_id, PARAM_PAN);
    // Wrap around a short Pattern; this is relative Pattern time, not song time.
    t.ApplyPatternOp({SEQ_OP_PATTERN_LENGTH, 0, 0, 0, 2, 0});
    RunTicks(t, 125);
    EXPECT_TRUE(t.RecordControl({PARAM_PAN, 2, 23000}, epoch));
    EXPECT_EQ(t.pattern().tracks[2].steps[0].param_locks[1].value, 23000);
}

TEST(SequencerTransportTest, LiveLocksRejectInactiveWrongTrackAndStalePattern) {
    auto t = MakeTransport();
    const ControlChangeMessage control{PARAM_PAN, 0, 12345};
    EXPECT_FALSE(t.RecordControl(control, t.PatternEpoch()));
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_STEP_RECORD, 1, 12000, 0});
    EXPECT_FALSE(t.RecordControl(control, t.PatternEpoch()));
    t.ApplyTransport(
        {SEQ_TRANSPORT_CONFIGURE, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 1, 12000, 0});
    EXPECT_FALSE(t.RecordControl({PARAM_PAN, 1, 12345}, t.PatternEpoch()));
    EXPECT_FALSE(t.RecordControl({PARAM_VOLUME, 0, 12345}, t.PatternEpoch()));
    EXPECT_FALSE(t.RecordControl(control, t.PatternEpoch() + 1));
    EXPECT_TRUE(t.RecordControl(control, t.PatternEpoch()));
    const auto epoch = t.PatternEpoch();
    auto replacement = std::make_unique<WaveX::Sequencer::Pattern>();
    auto* replacement_buffer = replacement.get();
    t.ReplacePattern(replacement_buffer);
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 1, 12000, 0});
    EXPECT_FALSE(t.RecordControl(control, epoch));
    t.StopForProject();
    EXPECT_FALSE(t.RecordControl(control, t.PatternEpoch()));
    EXPECT_EQ(t.pattern().tracks[0].steps[0].param_locks[0].param_id, 0);
}

TEST(SequencerTransportTest, LiveLocksReplaceOldestSlotAndRemainIsolatedFromSong) {
    auto t = MakeTransport();
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 0, 12000, 0});
    for (uint8_t param = PARAM_FILTER_CUTOFF; param <= PARAM_ENVELOPE_SUSTAIN; ++param)
        EXPECT_TRUE(t.RecordControl({param, 0, uint16_t(param * 100)}, t.PatternEpoch()));
    const auto& step = t.pattern().tracks[0].steps[0];
    EXPECT_EQ(step.param_locks[0].param_id, PARAM_FILTER_RESONANCE);
    EXPECT_EQ(step.param_locks[3].param_id, PARAM_ENVELOPE_SUSTAIN);
    t.StopForProject();
    auto project = std::make_unique<WaveX::Sequencer::Project>();
    project->patterns[0].used = true;
    project->songs[0].used = true;
    project->songs[0].length = 1;
    project->songs[0].entries[0] = {0, 1};
    ASSERT_TRUE(t.StartSong(project.get(), 0, 0, true));
    EXPECT_FALSE(t.RecordControl({PARAM_PAN, 0, 12345}, t.PatternEpoch()));
    EXPECT_EQ(project->patterns[0].pattern.tracks[0].steps[0].param_locks[0].param_id, 0);
}

TEST(SequencerTransportTest, EvictionNoticeIdentifiesOldestAndIgnoresUpdates) {
    auto t = MakeTransport();
    for (uint8_t param: {PARAM_FILTER_CUTOFF, PARAM_FILTER_RESONANCE, PARAM_PAN, PARAM_GAIN})
        t.ApplyPatternOp({SEQ_OP_SET_PARAM_LOCK, 2, 3, param, 100, 0});
    EXPECT_EQ(t.LockNotice().count, 0u);
    t.ApplyPatternOp({SEQ_OP_SET_PARAM_LOCK, 2, 3, PARAM_PITCH, 200, 0});
    EXPECT_EQ(t.LockNotice().count, 1u);
    EXPECT_EQ(t.LockNotice().removed, PARAM_FILTER_CUTOFF);
    EXPECT_EQ(t.LockNotice().added, PARAM_PITCH);
    EXPECT_EQ(t.LockNotice().track, 2);
    EXPECT_EQ(t.LockNotice().step, 3);
    t.ApplyPatternOp({SEQ_OP_SET_PARAM_LOCK, 2, 3, PARAM_PITCH, 300, 0});
    EXPECT_EQ(t.LockNotice().count, 1u);
}

TEST(SequencerTransportTest, LiveLockPublicationReachesPlaybackAndComposesWithOtherEdits) {
    auto t = MakeTransport();
    t.ApplyPatternOp({SEQ_OP_PATTERN_LENGTH, 0, 0, 0, 2, 0});
    t.ApplyPatternOp({SEQ_OP_SET_PAD, 0, 0, 0, 100, 0});
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 0, 12000, 0});
    RunTicks(t, 10);
    ASSERT_TRUE(t.RecordControl({PARAM_PAN, 0, 12345}, t.PatternEpoch()));
    auto events = RunTicks(t, 250);
    ASSERT_EQ(events.size(), 1u);
    ASSERT_EQ(events[0].param_lock_count, 1);
    EXPECT_EQ(events[0].param_locks[0].value, 12345);
    ASSERT_TRUE(t.RecordControl({PARAM_PAN, 0, 23456}, t.PatternEpoch()));
    t.ApplyPatternOp({SEQ_OP_SET_PAD, 0, 0, 0, 70, 0});
    events = RunTicks(t, 250);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].note, VOICE_PAD_FIRST_NOTE);
    EXPECT_EQ(events[0].velocity, 70);
    EXPECT_EQ(events[0].param_locks[0].value, 23456);
}

TEST(SequencerTransportTest, RecordedTrackPublishesAtBoundaryIncludingLaterGateRelease) {
    auto t = MakeTransport();
    t.SetDrumTracks(0);  // keyboard Voices: record note lanes
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 1, 12000, 0});
    RunTicks(t, 10);
    t.RecordInput(0, 65, 1, 101, 1);
    EXPECT_EQ(t.PlaybackPattern().tracks[0].steps[0].notes[0].velocity, 0);
    RunTicks(t, 114);
    EXPECT_EQ(t.PlaybackPattern().tracks[0].steps[0].notes[0].velocity, 0);
    RunTicks(t, 2);
    EXPECT_EQ(t.PlaybackPattern().tracks[0].steps[0].notes[0].note, 65);
    EXPECT_EQ(t.PlaybackPattern().tracks[0].steps[0].notes[0].velocity, 101);
    const auto initial_gate = t.PlaybackPattern().tracks[0].steps[0].notes[0].gate_ticks;
    t.RecordInput(0, 65, 1, 0, 0);
    const auto recorded_gate = t.pattern().tracks[0].steps[0].notes[0].gate_ticks;
    ASSERT_NE(recorded_gate, initial_gate);
    EXPECT_EQ(t.PlaybackPattern().tracks[0].steps[0].notes[0].gate_ticks, initial_gate);
    RunTicks(t, 126);
    EXPECT_EQ(t.PlaybackPattern().tracks[0].steps[0].notes[0].gate_ticks, recorded_gate);
}

TEST(SequencerTransportTest, RecordingTargetChangesComposeDirtyTracksAndMotionAtOneBoundary) {
    auto t = MakeTransport();
    t.SetDrumTracks(0);  // keyboard Voices: record note lanes
    t.pattern().tracks[15].enabled = false;
    t.pattern().tracks[15].steps[63].SetPad(5, 99);
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 1, 12000, 0});
    RunTicks(t, 10);
    for (uint8_t track: {1, 3}) {
        t.ApplyPatternOp({SEQ_OP_RECORD_TARGET, track, 0, 0, 0, 0});
        t.RecordInput(0, static_cast<uint8_t>(60 + track), track, 100, 1u << track);
        ASSERT_TRUE(t.RecordControl({PARAM_PAN, track, uint16_t(10000 + track)}, t.PatternEpoch()));
        EXPECT_EQ(t.PlaybackPattern().tracks[track].steps[0].notes[0].velocity, 0);
    }
    RunTicks(t, 116);
    for (uint8_t track: {1, 3}) {
        const auto& row = t.PlaybackPattern().tracks[track];
        EXPECT_EQ(row.steps[0].notes[0].note, 60 + track);
        EXPECT_EQ(row.steps[0].param_locks[0].value, 10000 + track);
    }
    EXPECT_FALSE(t.PlaybackPattern().tracks[15].enabled);
    EXPECT_EQ(t.PlaybackPattern().tracks[15].steps[63].PadVelocity(5), 99);
}

TEST(SequencerTransportTest, RecordedTracksComposeWithFullEditsAndReplacement) {
    auto t = MakeTransport();
    t.SetDrumTracks(0);  // keyboard Voices: record note lanes
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 1, 12000, 0});
    RunTicks(t, 10);
    t.RecordInput(0, 65, 1, 100, 1);
    t.ApplyPatternOp({SEQ_OP_PATTERN_LENGTH, 0, 0, 0, 8, 0});
    RunTicks(t, 116);
    EXPECT_EQ(t.PlaybackPattern().length, 8);
    EXPECT_EQ(t.PlaybackPattern().tracks[0].steps[0].notes[0].note, 65);
    t.RecordInput(0, 67, 2, 90, 1);
    auto replacement = std::make_unique<WaveX::Sequencer::Pattern>();
    replacement->length = 4;
    replacement->tracks[0].steps[0].SetPad(1, 77);
    auto* replacement_buffer = replacement.get();
    t.ReplacePattern(replacement_buffer);
    RunTicks(t, 1);
    EXPECT_EQ(t.PlaybackPattern().length, 4);
    EXPECT_EQ(t.PlaybackPattern().tracks[0].steps[0].notes[0].velocity, 0);
    EXPECT_EQ(t.PlaybackPattern().tracks[0].steps[0].PadVelocity(1), 77);
    t.RecordInput(0, 67, 2, 0, 0);
    RunTicks(t, 1);
    EXPECT_EQ(t.PlaybackPattern().tracks[0].steps[0].notes[0].velocity, 0);
}

// ---- Kit recording (Voice/Preset roadmap Stage 4) ----

TEST(SequencerTransportTest, LiveRecordOnAKitSetsPadBitsAndVelocitiesOnTheQuantizedStep) {
    auto t = MakeTransport();  // every Track is a kit
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 1, 12000, 0});
    RunTicks(t, 100);  // 19.2 ticks -> step 1 on nearest-step capture
    t.RecordInput(0, VOICE_PAD_FIRST_NOTE + 2, 1, 90, 1);  // snare
    t.RecordInput(0, VOICE_PAD_FIRST_NOTE, 2, 50, 1);      // kick, softer
    t.RecordInput(0, 90, 3, 100, 1);                       // not a kit pad: nothing recorded
    const auto& step = t.pattern().tracks[0].steps[1];
    EXPECT_TRUE(step.on);
    EXPECT_EQ(step.pad_mask, 5);
    EXPECT_EQ(step.PadVelocity(2), 90);
    EXPECT_EQ(step.PadVelocity(0), 50);
    EXPECT_FALSE(step.HasNoteLanes());  // never writes the melodic representation
    // Releasing a kit hit leaves the step alone: there is no gate.
    t.RecordInput(0, VOICE_PAD_FIRST_NOTE + 2, 1, 0, 0);
    EXPECT_EQ(t.pattern().tracks[0].steps[1].pad_mask, 5);
    // A harder second hit of the same pad on the same step replaces its velocity.
    t.RecordInput(0, VOICE_PAD_FIRST_NOTE, 4, 120, 1);
    EXPECT_EQ(t.pattern().tracks[0].steps[1].PadVelocity(0), 120);
    EXPECT_EQ(t.pattern().tracks[0].steps[1].pad_mask, 5);
}

TEST(SequencerTransportTest, KitRecordingLeavesKeyboardTracksOnNoteLanes) {
    auto t = MakeTransport();
    t.SetDrumTracks(0xfffd);  // Track 2 is a keyboard Voice
    t.ApplyPatternOp({SEQ_OP_RECORD_TARGET, 1, 0, 0, 0, 0});
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 1, 12000, 0});
    t.RecordInput(0, 60, 1, 100, 1u << 1);
    const auto& step = t.pattern().tracks[1].steps[0];
    EXPECT_EQ(step.notes[0].note, 60);
    EXPECT_EQ(step.pad_mask, 0);
}

TEST(SequencerTransportTest, StepRecordOnAKitAdvancesAfterAllPadsLift) {
    auto t = MakeTransport();
    t.ApplyTransport(
        {SEQ_TRANSPORT_CONFIGURE, SEQ_CLOCK_INTERNAL, SEQ_INPUT_STEP_RECORD, 1, 12000, 0});
    t.RecordInput(0, VOICE_PAD_FIRST_NOTE + 1, 1, 70, 1);
    t.RecordInput(0, VOICE_PAD_FIRST_NOTE + 6, 2, 100, 1);
    EXPECT_EQ(t.pattern().tracks[0].steps[0].pad_mask, (1u << 1) | (1u << 6));
    t.RecordInput(0, VOICE_PAD_FIRST_NOTE + 1, 1, 0, 0);
    t.RecordInput(0, VOICE_PAD_FIRST_NOTE + 6, 2, 0, 0);
    t.RecordInput(0, VOICE_PAD_FIRST_NOTE + 15, 3, 33, 1);
    EXPECT_EQ(t.pattern().tracks[0].steps[1].PadVelocity(15), 33);
    EXPECT_EQ(t.pattern().tracks[0].steps[1].pad_mask, 1u << 15);
    SeqNotesMessage reply;
    t.BuildNotes({1, 0, 0, 0}, reply);
    EXPECT_EQ(reply.pad_mask, (1u << 1) | (1u << 6));
    EXPECT_EQ(reply.pad_velocity[6], 100);
    EXPECT_TRUE(IsValidSeqNotes(reply));
}

TEST(SequencerTransportTest, SparseLockSlotsReachBothPadAndNoteTriggers) {
    auto t = MakeTransport();
    t.SetDrumTracks(1);
    t.ApplyPatternOp({SEQ_OP_SET_PAD, 0, 0, 2, 99, 0});
    t.ApplyPatternOp({SEQ_OP_SET_NOTE_LANE, 1, 0, 0, 72 | (110 << 8), 96});
    for (uint8_t track = 0; track < 2; ++track) {
        t.ApplyPatternOp({SEQ_OP_SET_PARAM_LOCK_SLOT, track, 0, PARAM_FILTER_RESONANCE, 123, 0});
        t.ApplyPatternOp({SEQ_OP_SET_PARAM_LOCK_SLOT, track, 0, PARAM_PAN, 23456, 2});
        t.ApplyPatternOp({SEQ_OP_SET_PARAM_LOCK_SLOT, track, 0, PARAM_FILTER_CUTOFF, 9999, 3});
        t.ApplyPatternOp({SEQ_OP_CLEAR_PARAM_LOCK, track, 0, PARAM_FILTER_RESONANCE, 0, 0});
    }
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 0, 0, 12000, 0});
    const auto events = RunTicks(t, 1);
    ASSERT_EQ(events.size(), 2u);
    for (const auto& event: events) {
        ASSERT_EQ(event.param_lock_count, 2);
        EXPECT_EQ(event.param_locks[0].param_id, PARAM_PAN);
        EXPECT_EQ(event.param_locks[0].value, 23456);
        EXPECT_EQ(event.param_locks[1].param_id, PARAM_FILTER_CUTOFF);
        EXPECT_EQ(event.param_locks[1].value, 9999);
        SeqPatternSyncMessage page;
        t.BuildPatternPage({1, event.track, 0, 0}, page);
        EXPECT_EQ(page.steps[0].locks[0].parameter, 0);
        EXPECT_EQ(page.steps[0].locks[2].parameter, PARAM_PAN);
    }
}

TEST(SequencerTransportTest, LiveEraseCatchesBothStepsFiringAtTheSameFrame) {
    auto t = MakeTransport();
    for (uint8_t i = 0; i < 2; ++i) {
        t.ApplyPatternOp({SEQ_OP_SET_PAD, 0, i, 2, 99, 0});
        t.ApplyPatternOp({SEQ_OP_SET_STEP_MICRO, 0, i, 0, 0, static_cast<int16_t>(i ? -12 : 12)});
    }
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_ERASE, 0, 12000, 0});
    t.RecordInput(0, VOICE_PAD_FIRST_NOTE + 2, 1, 100, 1);
    EXPECT_TRUE(RunTicks(t, 65).empty());  // both primary hits at frame 3000
    for (uint8_t i = 0; i < 2; ++i) {
        EXPECT_EQ(t.PlaybackPattern().tracks[0].steps[i].pad_mask, 0);
        EXPECT_EQ(t.pattern().tracks[0].steps[i].pad_mask, 0);
    }
}

TEST(SequencerTransportTest, LiveEraseStopsAtTheQueuedPatternBoundary) {
    auto t = MakeTransport();
    WaveX::Sequencer::Pattern next{};
    auto& step = next.tracks[0].steps[0];
    step.on = true;
    step.SetPad(2, 100);
    auto* buffer = &next;
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_ERASE, 0, 12000, 0});
    t.RecordInput(0, VOICE_PAD_FIRST_NOTE + 2, 1, 100, 1);
    ASSERT_TRUE(t.LaunchPattern(buffer, 1));
    const auto events = RunTicks(t, 2001);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events.front().frame, 96000u);
    EXPECT_TRUE(t.PlaybackPattern().tracks[0].steps[0].PadOn(2));
}

TEST(SequencerTransportTest, LiveEraseOnAKitClearsOnlyTheHeldPad) {
    auto t = MakeTransport();
    auto& step = t.pattern().tracks[0].steps[0];
    step.on = true;
    step.SetPad(0, 100);
    step.SetPad(2, 100);
    t.ApplyPatternOp({SEQ_OP_PATTERN_LENGTH, 0, 0, 0, 16, 0});
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_ERASE, 1, 12000, 0});
    t.RecordInput(0, VOICE_PAD_FIRST_NOTE + 2, 1, 100, 1);
    RunTicks(t, 1);
    EXPECT_EQ(t.pattern().tracks[0].steps[0].pad_mask, 1);
    EXPECT_TRUE(t.pattern().tracks[0].steps[0].on);
}

TEST(SequencerTransportTest, LiveEraseCatchesAStepPulledEarlyByItsMicroOffset) {
    auto t = MakeTransport();
    t.SetDrumTracks(0);
    auto& step = t.pattern().tracks[0].steps[1];
    step.on = true;
    step.notes[0] = {60, 100, 24};
    step.micro_offset = -12;  // fires at tick 12, inside nominal step 0
    t.ApplyPatternOp({SEQ_OP_PATTERN_LENGTH, 0, 0, 0, 16, 0});
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_ERASE, 1, 12000, 0});
    t.RecordInput(0, 60, 1, 100, 1);
    RunTicks(t, 64);  // 12.29 ticks: step 1 has fired, nominal step 1 not reached
    EXPECT_EQ(t.pattern().tracks[0].steps[1].notes[0].velocity, 0);
}

TEST(SequencerTransportTest, HalfStepQuantizeKeepsSwungOddStepOnItsSwungTime) {
    auto t = MakeTransport();
    t.SetDrumTracks(0);
    t.ApplyPatternOp({SEQ_OP_PATTERN_SWING, 0, 0, 75, 0, 0});  // odd steps +12 ticks
    t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 2, 12000, 0});
    RunTicks(t, 187);  // 35.9 ticks, quantized to 36: step 1 as swing plays it
    t.RecordInput(0, 60, 1, 100, 1);
    EXPECT_EQ(t.pattern().tracks[0].steps[1].micro_offset, 0);
}

// ---- Sequencer-context lookahead (roadmap 2.S S3) ----

TEST(SequencerTransportTest, LookaheadSendsEachClockOutWhenTheAudioReachesIt) {
    // Without lookahead a block's clocks go out right after its tick. A
    // transport one block ahead ticks that block one period earlier, so its
    // clocks must go out one tick later: in the same audio period.
    const auto sent_per_tick = [](uint8_t lead) {
        auto t = MakeTransport();
        t.SetLeadBlocks(lead);
        t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 0, 0, 13300, 0});
        std::vector<unsigned> sent;
        TriggerEvent events[32];
        SeqClockOutMessage out;
        for (unsigned ms = 0; ms < 3000; ++ms) {
            t.Tick(events, 32);
            unsigned ticks = 0;
            while (t.PopClockOut(out))
                ticks += out.event == MIDI_CLK_TICK;
            sent.push_back(ticks);
        }
        return sent;
    };
    const auto now = sent_per_tick(0);
    const auto ahead = sent_per_tick(1);
    EXPECT_EQ(ahead[0], 0u);
    unsigned total = 0;
    for (size_t i = 0; i + 1 < now.size(); ++i) {
        EXPECT_EQ(ahead[i + 1], now[i]) << i;
        total += now[i];
    }
    EXPECT_GT(total, 100u);
    EXPECT_EQ(sent_per_tick(1).size(), 3000u);
}

TEST(SequencerTransportTest, LookaheadKeepsTheAudioOnTheIncomingMidiClock) {
    // A transport one block ahead hears each clock one block later in its
    // own phase. Compensated, the block it prepares for a given audio frame
    // carries the same musical position as without lookahead.
    struct Feed {
        double budget_us = 0;
        uint16_t seq = 0;
        // `count` clean 123 BPM clocks, ticking the control clock between them.
        void operator()(SequencerTransport& t, int count) {
            constexpr double kPeriodUs = 2.5e6 / 123.0;
            for (int i = 0; i < count; ++i) {
                budget_us += kPeriodUs;
                const int ticks = static_cast<int>(budget_us / 1000.0);
                budget_us -= ticks * 1000.0;
                RunTicks(t, ticks);
                t.OnMidiClock(MidiClockEventMessage(
                    MIDI_CLK_TICK, 0, seq++, static_cast<uint32_t>(kPeriodUs + 0.5), 0));
            }
        }
    };
    const auto start = [](SequencerTransport& t) {
        t.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_MIDI, 0, 0, 12000, 0});
        t.OnMidiClock({MIDI_CLK_START, 0, 0, 0, 0});
    };
    // The transport ahead ticks one block more than the clocks it has heard.
    const auto ahead = [&](uint8_t lead) {
        auto t = std::make_unique<TestTransport>();
        t->SetLeadBlocks(lead);
        start(*t);
        Feed feed;
        feed(*t, 48);  // start and lock
        RunTicks(*t, 1);
        feed(*t, 24 * 120);
        return t->scheduler().PositionTicks();
    };
    // Reference: no lookahead, measured one block later, at the same audio
    // frame as the block the transport ahead has prepared.
    auto t = std::make_unique<TestTransport>();
    start(*t);
    Feed feed;
    feed(*t, 48);
    feed(*t, 24 * 120);
    RunTicks(*t, 1);
    const double reference = t->scheduler().PositionTicks();
    const double block_ticks = 96.0 * 123.0 / 60.0 * 48.0 / 48000.0;  // 0.1968
    // Uncompensated, the servo pulls the prepared block back onto the clock:
    // the audio would play a block late.
    EXPECT_NEAR(ahead(0), reference - block_ticks, block_ticks * 0.25);
    // Compensated, it stays a block ahead: the audio is on the clock.
    EXPECT_NEAR(ahead(1), reference, block_ticks * 0.25);
}
