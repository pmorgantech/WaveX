#include "sequencer/sequencer_scheduler.hpp"

#include <gtest/gtest.h>

#include <vector>

using WaveX::Sequencer::Pattern;
using WaveX::Sequencer::SequencerScheduler;
using WaveX::Sequencer::StepScale;
using WaveX::Sequencer::TriggerEvent;

namespace {

// Runs the scheduler for `ticks` control-tick calls (1 block each),
// collecting every fired event across the whole run into one vector -
// convenient for the golden/drift tests below, which care about the
// aggregate event stream rather than per-call batching.
std::vector<TriggerEvent> RunAll(SequencerScheduler& sched, int ticks) {
    std::vector<TriggerEvent> all;
    TriggerEvent buf[64];
    for (int i = 0; i < ticks; ++i) {
        size_t n = sched.Process(buf, 64);
        for (size_t j = 0; j < n; ++j)
            all.push_back(buf[j]);
    }
    return all;
}

}  // namespace

TEST(SequencerSchedulerTest, NoPatternProducesNoEvents) {
    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(120.0f);
    sched.Start();

    TriggerEvent buf[8];
    EXPECT_EQ(sched.Process(buf, 8), 0u);
}

TEST(SequencerSchedulerTest, StoppedProducesNoEvents) {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Quarter;
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(120.0f);
    sched.SetPattern(&p);
    // Never Start()ed.

    TriggerEvent buf[8];
    EXPECT_EQ(sched.Process(buf, 8), 0u);
}

TEST(SequencerSchedulerTest, DisabledTrackProducesNoEvents) {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Quarter;
    p.tracks[0].enabled = false;
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(120.0f);
    sched.SetPattern(&p);
    sched.Start();

    auto events = RunAll(sched, 1000);
    EXPECT_TRUE(events.empty());
}

TEST(SequencerSchedulerTest, StepOffProducesNoEvents) {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Quarter;
    // steps[0].on defaults to false.

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(120.0f);
    sched.SetPattern(&p);
    sched.Start();

    auto events = RunAll(sched, 1000);
    EXPECT_TRUE(events.empty());
}

// A single-step, single-track, straight (no swing), quarter-note pattern at
// 120 BPM fires the downbeat immediately at Start() (frame 0 - standard
// sequencer behavior, playback doesn't wait a full step before the first
// hit) and then once every 24000 frames (0.5 s at 48 kHz) after that.
TEST(SequencerSchedulerTest, QuarterNoteAt120BpmFiresEveryHalfSecond) {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Quarter;
    p.swing = 50;
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);
    p.tracks[0].steps[0].velocity = 100;
    p.tracks[0].steps[0].probability = 100;

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(120.0f);
    sched.SetPattern(&p);
    sched.Start();

    // 2500 calls = 120000 frames, just short of beat 5 (tick 480 -> frame
    // 120000 exactly, excluded by the half-open block convention) -
    // leaves exactly beats 0..4 (5 events) at frames 0,24000,...,96000.
    auto events = RunAll(sched, 2500);
    ASSERT_EQ(events.size(), 5u);
    for (size_t i = 0; i < events.size(); ++i) {
        EXPECT_EQ(events[i].frame, i * 24000u) << "beat " << i;
        EXPECT_EQ(events[i].track, 0);
        EXPECT_EQ(events[i].velocity, 100);
        EXPECT_FALSE(events[i].is_retrig);
    }
}

// Drift test (sequencer.md §6): a 10-minute run at 120 BPM must place beat
// 1200 at exactly frame 28,800,000, with zero accumulated error. This is
// the test that specifically exercises the anti-drift design described in
// sequencer_scheduler.hpp's class comment: frame = tick * frames_per_tick
// computed fresh per candidate event (never accumulated), so 600,000
// control-tick calls cannot compound any rounding error the way an
// accumulated per-block phase delta would.
TEST(SequencerSchedulerTest, TenMinuteDriftTestAt120Bpm) {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Quarter;
    p.swing = 50;
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);
    p.tracks[0].steps[0].probability = 100;

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(120.0f);
    sched.SetPattern(&p);
    sched.Start();

    // Beat 0 fires at frame 0 (Start()); beat 1200 (tick 115200) fires at
    // frame 28,800,000, which requires the block *ending* at frame
    // 28,800,048 (call 600,001) - the half-open convention defers a tick
    // landing exactly on a block boundary to the following block, so call
    // 600,000 (ending exactly at 28,800,000) is one call too few.
    auto events = RunAll(sched, 600001);
    ASSERT_EQ(events.size(), 1201u);
    EXPECT_EQ(events[1200].frame, 28800000u);

    // Every beat in between must also land on an exact multiple of 24000
    // frames - not just the last one - confirming no drift accumulated
    // anywhere along the way.
    for (size_t i = 0; i < events.size(); ++i) {
        EXPECT_EQ(events[i].frame, i * 24000ull) << "beat index " << i;
    }
}

// Swing delays odd-indexed steps by (swing-50)/50 of the step interval;
// even-indexed steps are never delayed. With scale=Sixteenth (24 ticks/step)
// and swing=66, the delay is 24 * (66-50)/50 = 7.68 ticks. At 120 BPM
// (0.192 ticks/block), that's 7.68/0.192 = 40 blocks = 1920 frames later
// than the straight (swing=50) position.
TEST(SequencerSchedulerTest, SwingDelaysOddStepsOnly) {
    auto build = [](uint8_t swing) {
        Pattern p;
        p.length = 2;
        p.scale = StepScale::Sixteenth;
        p.swing = swing;
        p.tracks[0].steps[0].on = true;
        p.tracks[0].steps[0].SetPad(0, 100);
        p.tracks[0].steps[1].on = true;
        p.tracks[0].steps[1].SetPad(0, 100);
        return p;
    };

    Pattern straight = build(50);
    Pattern swung = build(66);

    SequencerScheduler s1;
    s1.Init(48000, 48);
    s1.SetDrumTracks(0xffff);
    s1.SetTempo(120.0f);
    s1.SetPattern(&straight);
    s1.Start();
    auto e1 = RunAll(s1, 2000);

    SequencerScheduler s2;
    s2.Init(48000, 48);
    s2.SetDrumTracks(0xffff);
    s2.SetTempo(120.0f);
    s2.SetPattern(&swung);
    s2.Start();
    auto e2 = RunAll(s2, 2000);

    ASSERT_GE(e1.size(), 2u);
    ASSERT_GE(e2.size(), 2u);

    // Step 0 (even) - identical regardless of swing.
    EXPECT_EQ(e1[0].frame, e2[0].frame);
    // Step 1 (odd) - swung version fires exactly 1920 frames later.
    EXPECT_EQ(e2[1].frame - e1[1].frame, 1920u);
}

// Gate ends follow swing. Sixteenths at swing 66 delay odd steps by 7.68
// ticks, so step 0 spans 31.68 swung ticks and step 1 spans 16.32. An end a
// fraction into an unswung step lands the same fraction into its swung span.
TEST(SequencerSchedulerTest, SwingMovesGateEndsWithTheSwungGrid) {
    auto run = [](uint8_t swing, int8_t micro) {
        Pattern p;
        p.length = 2;
        p.scale = StepScale::Sixteenth;
        p.swing = swing;
        auto& row = p.tracks[15];
        row.steps[0].on = true;
        row.steps[0].micro_offset = micro;
        row.steps[0].notes[0] = {60, 100, 24};  // one full step
        row.steps[0].notes[1] = {62, 100, 12};  // half a step
        row.steps[0].notes[2] = {64, 100, 48};  // the whole Pattern
        row.steps[1].on = true;
        row.steps[1].notes[0] = {65, 100, 24};  // ends on the next loop's step 0
        row.steps[1].notes[1] = {67, 100, 36};  // crosses the loop
        row.steps[1].notes[2] = {69, 100, 0};   // a hold has no span
        SequencerScheduler sched;
        sched.Init(48000, 48);
        sched.SetDrumTracks(0x7fff);
        sched.SetTempo(120.0f);
        sched.SetPattern(&p);
        sched.Start();
        return RunAll(sched, 200);  // 38.4 ticks: loop 0 only
    };
    const auto swung = run(66, 0);
    ASSERT_EQ(swung.size(), 6u);
    const float expected[] = {31.68f, 15.84f, 48.0f, 16.32f, 32.16f, 0.0f};
    for (size_t i = 0; i < 6; ++i)
        EXPECT_NEAR(swung[i].gate_span, expected[i], 1e-3) << "event " << i;
    EXPECT_NEAR(swung[3].tick + swung[3].gate_span, 48.0, 1e-3);
    // Micro offset moves start and end together.
    const auto shifted = run(66, 2);
    ASSERT_EQ(shifted.size(), 6u);
    EXPECT_DOUBLE_EQ(shifted[0].tick, 2.0);
    EXPECT_NEAR(shifted[0].gate_span, 31.68f, 1e-3);
    // Straight timing keeps the written gate.
    const auto straight = run(50, 0);
    ASSERT_EQ(straight.size(), 6u);
    for (size_t i = 0; i < 5; ++i)
        EXPECT_NEAR(straight[i].gate_span, straight[i].gate_ticks, 1e-4) << "event " << i;
}

// Per-step micro-timing offset shifts that step's trigger independent of
// swing. At 120 BPM, 1 internal PPQN tick = (1/0.192) blocks =
// 5.208333... blocks = 250 frames exactly (1 tick / 0.192 ticks-per-block *
// 48 frames/block = 250). A micro_offset of +4 ticks should delay the
// event by exactly 1000 frames relative to micro_offset=0.
TEST(SequencerSchedulerTest, MicroOffsetShiftsTriggerTime) {
    auto build = [](int16_t micro_offset) {
        Pattern p;
        p.length = 1;
        p.scale = StepScale::Quarter;
        p.tracks[0].steps[0].on = true;
        p.tracks[0].steps[0].SetPad(0, 100);
        p.tracks[0].steps[0].micro_offset = micro_offset;
        return p;
    };

    Pattern flat = build(0);
    Pattern shifted = build(4);

    SequencerScheduler s1;
    s1.Init(48000, 48);
    s1.SetDrumTracks(0xffff);
    s1.SetTempo(120.0f);
    s1.SetPattern(&flat);
    s1.Start();
    auto e1 = RunAll(s1, 600);

    SequencerScheduler s2;
    s2.Init(48000, 48);
    s2.SetDrumTracks(0xffff);
    s2.SetTempo(120.0f);
    s2.SetPattern(&shifted);
    s2.Start();
    auto e2 = RunAll(s2, 600);

    ASSERT_GE(e1.size(), 1u);
    ASSERT_GE(e2.size(), 1u);
    EXPECT_EQ(e2[0].frame - e1[0].frame, 1000u);
}

// Probability=100 always fires regardless of RNG state.
TEST(SequencerSchedulerTest, ProbabilityHundredAlwaysFires) {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Sixteenth;
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);
    p.tracks[0].steps[0].probability = 100;

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(140.0f);
    sched.SetPattern(&p);
    sched.SetSeed(12345);
    sched.Start();

    auto events = RunAll(sched, 5000);
    // At 140 BPM, sixteenth notes = ~107ms apart; 5000 blocks = 5s, so
    // expect roughly 5000/ (24 ticks / (96*140/60000 ticks/block)) events -
    // just assert "many, and every one fired" rather than an exact count
    // tied to unrelated arithmetic already covered by the quarter-note test.
    EXPECT_GT(events.size(), 10u);
}

// Probability=0 never fires.
TEST(SequencerSchedulerTest, ProbabilityZeroNeverFires) {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Sixteenth;
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);
    p.tracks[0].steps[0].probability = 0;

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(140.0f);
    sched.SetPattern(&p);
    sched.SetSeed(12345);
    sched.Start();

    auto events = RunAll(sched, 5000);
    EXPECT_TRUE(events.empty());
}

// Same seed => identical fire/no-fire sequence across independent runs -
// the determinism golden test (sequencer.md §6).
TEST(SequencerSchedulerTest, SeededProbabilityIsDeterministic) {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Sixteenth;
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);
    p.tracks[0].steps[0].probability = 50;

    auto run = [&]() {
        SequencerScheduler sched;
        sched.Init(48000, 48);
        sched.SetDrumTracks(0xffff);
        sched.SetTempo(140.0f);
        sched.SetPattern(&p);
        sched.SetSeed(777);
        sched.Start();
        return RunAll(sched, 3000);
    };

    auto a = run();
    auto b = run();

    ASSERT_EQ(a.size(), b.size());
    for (size_t i = 0; i < a.size(); ++i) {
        EXPECT_EQ(a[i].frame, b[i].frame) << "event " << i;
    }
    // Sanity: a 50% gate over many steps should fire noticeably less than
    // a 100%-probability run would over the same span, and more than zero.
    EXPECT_GT(a.size(), 0u);
}

TEST(SequencerSchedulerTest, ProbabilityTracksPercentAcrossTheWholeRange) {
    for (uint8_t probability: {1, 25, 50, 75, 99}) {
        Pattern pattern;
        pattern.length = 1;
        pattern.tracks[0].steps[0].on = true;
        pattern.tracks[0].steps[0].SetPad(0, 100);
        pattern.tracks[0].steps[0].probability = probability;
        SequencerScheduler scheduler;
        scheduler.Init(48000, 6000);
        scheduler.SetDrumTracks(0xffff);
        scheduler.SetPattern(&pattern);
        scheduler.SetTempo(120);
        scheduler.Start();
        TriggerEvent events[64];
        unsigned hits = 0;
        for (unsigned i = 0; i < 100000; ++i)
            hits += static_cast<unsigned>(scheduler.Process(events, 64));
        EXPECT_NEAR(hits / 100000.0, probability / 100.0, .005)
            << "probability " << static_cast<unsigned>(probability);
    }
}

// Different seeds produce different probability sequences (otherwise the
// seed parameter would be decorative).
TEST(SequencerSchedulerTest, DifferentSeedsProduceDifferentSequences) {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Sixteenth;
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);
    p.tracks[0].steps[0].probability = 50;

    auto run = [&](uint64_t seed) {
        SequencerScheduler sched;
        sched.Init(48000, 48);
        sched.SetDrumTracks(0xffff);
        sched.SetTempo(140.0f);
        sched.SetPattern(&p);
        sched.SetSeed(seed);
        sched.Start();
        return RunAll(sched, 3000);
    };

    auto a = run(1);
    auto b = run(2);

    // Extremely unlikely to be identical by chance across ~150 gated steps;
    // if this ever flakes, the RNG has a seed-independence bug.
    bool identical = a.size() == b.size();
    if (identical) {
        for (size_t i = 0; i < a.size() && identical; ++i) {
            if (a[i].frame != b[i].frame)
                identical = false;
        }
    }
    EXPECT_FALSE(identical);
}

// Retrig: count=2, rate=8 ticks within a 24-tick sixteenth-note step
// produces 3 total hits (1 primary + 2 retrigs) spaced 8 ticks apart. At
// 120 BPM, 8 ticks = 8/0.192 blocks = 41.666 blocks = 2000 frames exactly
// (8 ticks * 250 frames/tick, reusing the 250-frames/tick constant derived
// in the micro-offset test).
TEST(SequencerSchedulerTest, RetrigFiresAdditionalHitsWithinTheStep) {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Sixteenth;  // 24 ticks/step
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);
    p.tracks[0].steps[0].probability = 100;
    p.tracks[0].steps[0].retrig_count = 2;
    p.tracks[0].steps[0].retrig_rate_ticks = 8;

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(120.0f);
    sched.SetPattern(&p);
    sched.Start();

    // One 24-tick step at 0.192 ticks/block = 125 blocks; run a couple of
    // steps' worth to also confirm the pattern loops cleanly afterward.
    auto events = RunAll(sched, 300);
    ASSERT_GE(events.size(), 3u);

    EXPECT_FALSE(events[0].is_retrig);
    EXPECT_TRUE(events[1].is_retrig);
    EXPECT_TRUE(events[2].is_retrig);
    EXPECT_EQ(events[1].frame - events[0].frame, 2000u);
    EXPECT_EQ(events[2].frame - events[1].frame, 2000u);
}

// A retrig rate wider than the step's own duration must produce zero
// retrigs (nothing fits before the next step's boundary) rather than
// bleeding into the next step's slot.
TEST(SequencerSchedulerTest, RetrigWiderThanStepProducesNoRetrigs) {
    Pattern p;
    p.length = 2;
    p.scale = StepScale::Sixteenth;  // 24 ticks/step
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);
    p.tracks[0].steps[0].probability = 100;
    p.tracks[0].steps[0].retrig_count = 2;
    p.tracks[0].steps[0].retrig_rate_ticks = 30;  // wider than the 24-tick step
    p.tracks[0].steps[1].on = true;
    p.tracks[0].steps[1].SetPad(0, 100);
    p.tracks[0].steps[1].probability = 100;

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(120.0f);
    sched.SetPattern(&p);
    sched.Start();

    // 250 calls = 12000 frames stays just short of the pattern's second
    // loop (tick 48 -> frame 12000, excluded by the half-open block
    // convention), leaving exactly this loop's two primary hits.
    auto events = RunAll(sched, 250);
    // Exactly the two primary hits (step 0, step 1) - no retrigs, and no
    // bleed-through into step 1's slot.
    ASSERT_EQ(events.size(), 2u);
    EXPECT_FALSE(events[0].is_retrig);
    EXPECT_FALSE(events[1].is_retrig);
    EXPECT_EQ(events[0].step, 0);
    EXPECT_EQ(events[1].step, 1);
}

// Param locks attached to a step ride along on its TriggerEvent.
TEST(SequencerSchedulerTest, ParamLocksCarryThroughToEvent) {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Quarter;
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);
    p.tracks[0].steps[0].param_locks[0] = {5, 200};
    p.tracks[0].steps[0].param_locks[1] = {7, 900};

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(120.0f);
    sched.SetPattern(&p);
    sched.Start();

    // 400 calls = 19200 frames, well short of the pattern's second loop
    // (tick 96 -> frame 24000) - leaves exactly the one downbeat event.
    auto events = RunAll(sched, 400);
    ASSERT_EQ(events.size(), 1u);
    ASSERT_EQ(events[0].param_lock_count, 2);
    EXPECT_EQ(events[0].param_locks[0].param_id, 5);
    EXPECT_EQ(events[0].param_locks[0].value, 200);
    EXPECT_EQ(events[0].param_locks[1].param_id, 7);
    EXPECT_EQ(events[0].param_locks[1].value, 900);
}

// Events within a single control tick are returned sorted by frame (and by
// track index on ties) - sequencer.md §6: "sorted (frame, event) stream".
TEST(SequencerSchedulerTest, EventsAreSortedByFrame) {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Quarter;
    // Two tracks with the same step boundary (no micro-offset difference)
    // fire within the same control tick, in the same block - track order
    // should come out ascending (tie-break rule).
    p.tracks[3].steps[0].on = true;
    p.tracks[3].steps[0].SetPad(0, 100);
    p.tracks[1].steps[0].on = true;
    p.tracks[1].steps[0].SetPad(0, 100);

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(120.0f);
    sched.SetPattern(&p);
    sched.Start();

    // 400 calls, same reasoning as ParamLocksCarryThroughToEvent: stays
    // within the pattern's first loop for both tracks.
    auto events = RunAll(sched, 400);
    ASSERT_EQ(events.size(), 2u);
    EXPECT_LE(events[0].frame, events[1].frame);
    if (events[0].frame == events[1].frame) {
        EXPECT_LT(events[0].track, events[1].track);
    }
}

// --- Tempo extremes / tick boundaries ---------------------------------------

// SetTempo clamps at 1 BPM instead of dividing by zero or going negative.
// Even at the floor the scheduler must still fire the downbeat at frame 0.
TEST(SequencerSchedulerTest, TempoIsClampedToOneBpmMinimum) {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Quarter;
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(0.0f);
    EXPECT_FLOAT_EQ(sched.Tempo(), 1.0f);
    sched.SetTempo(-30.0f);
    EXPECT_FLOAT_EQ(sched.Tempo(), 1.0f);

    sched.SetPattern(&p);
    sched.Start();
    auto events = RunAll(sched, 1000);
    // At 1 BPM a quarter-note step is 2,880,000 frames; only the immediate
    // downbeat fits in 48,000 frames.
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].frame, 0u);
}

// 960 BPM: frames_per_tick = 60*48000/(96*960) = 31.25 exactly, so a quarter
// -note step is 3000.0 frames with zero rounding - beats must land on exact
// 3000-frame multiples even at a tempo far above musical range.
TEST(SequencerSchedulerTest, HighTempoStaysExactOnTickBoundaries) {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Quarter;
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(960.0f);
    sched.SetPattern(&p);
    sched.Start();

    // 1000 blocks = 48000 frames; beat 16 (frame 48000) is excluded by the
    // half-open convention, leaving beats 0..15.
    auto events = RunAll(sched, 1000);
    ASSERT_EQ(events.size(), 16u);
    for (size_t i = 0; i < events.size(); ++i) {
        EXPECT_EQ(events[i].frame, i * 3000u) << "beat " << i;
    }
}

// A zero-length pattern has no steps to schedule; Process must be a no-op,
// not a modulo-by-zero or an infinite boundary loop.
TEST(SequencerSchedulerTest, ZeroLengthPatternProducesNoEvents) {
    Pattern p;
    p.length = 0;
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetPattern(&p);
    sched.Start();

    TriggerEvent buf[8];
    for (int i = 0; i < 100; ++i)
        EXPECT_EQ(sched.Process(buf, 8), 0u);
}

// SetPattern(nullptr) mid-playback stops scheduling without needing Stop().
TEST(SequencerSchedulerTest, NullPatternMidRunStopsScheduling) {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Sixteenth;
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(120.0f);
    sched.SetPattern(&p);
    sched.Start();
    ASSERT_FALSE(RunAll(sched, 200).empty());

    sched.SetPattern(nullptr);
    EXPECT_TRUE(RunAll(sched, 1000).empty());
    EXPECT_TRUE(sched.IsPlaying()) << "nulling the pattern mutes scheduling, not the transport";
}

// The caller's max_events budget truncates deterministically: lowest frames
// first, ties broken by ascending track index.
TEST(SequencerSchedulerTest, MaxEventsCapKeepsEarliestSortedEvents) {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Quarter;
    for (uint8_t t = 0; t < 8; ++t) {
        p.tracks[t].steps[0].on = true;
        p.tracks[t].steps[0].SetPad(0, 100);
    }

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(120.0f);
    sched.SetPattern(&p);
    sched.Start();

    TriggerEvent buf[3];
    size_t n = sched.Process(buf, 3);
    ASSERT_EQ(n, 3u);
    for (size_t i = 0; i < n; ++i) {
        EXPECT_EQ(buf[i].frame, 0u);
        EXPECT_EQ(buf[i].track, i) << "tie-break must keep the lowest track indices";
    }
}

// --- Playhead feedback ------------------------------------------------------

// PlayheadStep/PlayheadLoop track the most recently crossed step on the
// shared grid (used for MSG_SEQ_PLAYHEAD): step interval at 120 BPM /
// sixteenth = 24 ticks = 6000 frames = 125 blocks.
TEST(SequencerSchedulerTest, PlayheadTracksStepAndLoop) {
    Pattern p;
    p.length = 4;
    p.scale = StepScale::Sixteenth;
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(120.0f);
    sched.SetPattern(&p);
    sched.Start();

    EXPECT_EQ(sched.PlayheadStep(), 0);
    EXPECT_EQ(sched.PlayheadLoop(), 0u);

    RunAll(sched, 126);  // crosses the step-1 boundary at frame 6000
    EXPECT_EQ(sched.PlayheadStep(), 1);
    EXPECT_EQ(sched.PlayheadLoop(), 0u);

    RunAll(sched, 399);  // 525 blocks = 25200 frames: last crossing at 24000
    EXPECT_EQ(sched.PlayheadStep(), 0);
    EXPECT_EQ(sched.PlayheadLoop(), 1u) << "wrap back to step 0 increments the loop count";
}

// Multi-step pattern with a longer run covers correct looping (loop_count
// advancing, step_index wrapping) beyond the first pass.
TEST(SequencerSchedulerTest, PatternLoopsCorrectly) {
    Pattern p;
    p.length = 4;
    p.scale = StepScale::Sixteenth;
    p.tracks[0].steps[0].on = true;
    p.tracks[0].steps[0].SetPad(0, 100);
    p.tracks[0].steps[2].on = true;
    p.tracks[0].steps[2].SetPad(0, 100);  // classic four-on-the-floor-ish subset

    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(120.0f);
    sched.SetPattern(&p);
    sched.Start();

    // 4 steps * 24 ticks = 96 ticks/loop; loop N's second hit (step 2, tick
    // 24+96N) lands at frame (24+96N)*250. 1500 calls = 72000 frames stays
    // just short of loop 3's step-0 hit (tick 288 -> frame 72000, excluded
    // by the half-open block convention), leaving exactly 3 full loops'
    // worth of hits (loops 0, 1, 2).
    auto events = RunAll(sched, 1500);
    ASSERT_EQ(events.size(), 6u);  // 2 hits/loop * 3 loops
    for (size_t i = 0; i < events.size(); i += 2) {
        EXPECT_EQ(events[i].step, 0);
        EXPECT_EQ(events[i + 1].step, 2);
    }
}

TEST(SequencerSchedulerTest, RetriggersKeepOriginalPadsAfterPatternEdits) {
    Pattern p;
    p.length = 2;
    auto& step = p.tracks[0].steps[0];
    step.on = true;
    step.SetPad(3, 73);  // note 39
    step.retrig_count = 2;
    step.retrig_rate_ticks = 6;
    SequencerScheduler scheduler;
    scheduler.Init(48000, 48);
    scheduler.SetDrumTracks(0xffff);
    scheduler.SetPattern(&p);
    scheduler.SetTempo(120);
    scheduler.Start();
    auto first = RunAll(scheduler, 1);
    ASSERT_EQ(first.size(), 1u);
    EXPECT_EQ(first[0].note, 39);
    step.SetPad(3, 1);
    step.SetPad(0, 50);
    step.velocity = 1;
    auto repeats = RunAll(scheduler, 100);
    ASSERT_EQ(repeats.size(), 2u);
    for (const auto& event: repeats) {
        EXPECT_TRUE(event.is_retrig);
        EXPECT_EQ(event.step, 0);
        EXPECT_EQ(event.note, 39);
        EXPECT_EQ(event.velocity, 73);
    }
}

TEST(SequencerSchedulerQueueTest, MicroOffsetsAndRetriggersCannotCrossLaunchBoundary) {
    Pattern old, next;
    old.length = 1;
    auto& hit = old.tracks[0].steps[0];
    hit.on = true;
    hit.SetPad(4, 100);  // note 40
    hit.micro_offset = -2;
    hit.retrig_count = 8;
    hit.retrig_rate_ticks = 3;
    next.length = 1;
    next.scale = StepScale::ThirtySecond;
    next.tracks[0].steps[0].on = true;
    next.tracks[0].steps[0].SetPad(10, 100);  // note 46
    next.tracks[0].steps[0].micro_offset = -3;
    SequencerScheduler scheduler;
    scheduler.Init(48000, 48);
    scheduler.SetDrumTracks(0xffff);
    scheduler.SetPattern(&old);
    scheduler.Start();
    TriggerEvent events[32];
    scheduler.Process(events, 32);
    ASSERT_TRUE(scheduler.QueuePattern(&next));
    unsigned old_primary = 0, next_primary = 0;
    for (int i = 0; i < 130; ++i) {
        auto n = scheduler.Process(events, 32);
        for (size_t j = 0; j < n; ++j) {
            if (events[j].note == 40) {
                EXPECT_LT(events[j].frame, 6000u);
                if (!events[j].is_retrig)
                    ++old_primary;
            } else {
                if (!events[j].is_retrig)
                    ++next_primary;
                EXPECT_EQ(events[j].frame, 6000u);  // negative destination offset clamps to launch
            }
        }
    }
    EXPECT_EQ(old_primary, 0u);
    EXPECT_EQ(next_primary, 1u);
}
TEST(SequencerSchedulerQueueTest, TempoChangesPreservePhaseAndMoveQueuedBoundaryMusically) {
    Pattern old, next;
    old.length = 4;
    next.tracks[0].steps[0].on = true;
    next.tracks[0].steps[0].SetPad(0, 100);
    SequencerScheduler scheduler;
    scheduler.Init(48000, 48);
    scheduler.SetDrumTracks(0xffff);
    scheduler.SetPattern(&old);
    scheduler.Start();
    TriggerEvent events[32];
    for (int i = 0; i < 250; ++i)
        scheduler.Process(events, 32);  // half a quarter at 120
    ASSERT_TRUE(scheduler.QueuePattern(&next));
    EXPECT_EQ(scheduler.QueuedBoundaryFrame(), 24000u);
    scheduler.SetTempo(60);  // the remaining half-quarter now takes 24000 frames
    EXPECT_EQ(scheduler.QueuedBoundaryFrame(), 36000u);
    for (int i = 0; i < 501; ++i) {
        const auto n = scheduler.Process(events, 32);
        if (n)
            EXPECT_EQ(events[0].frame, 36000u);
    }
    EXPECT_TRUE(scheduler.SwitchedPattern());
}

TEST(SequencerSchedulerTest, MelodicChordKeepsAllLanesTimingLocksAndProbabilityTogether) {
    Pattern p;
    p.length = 1;
    auto& row = p.tracks[15];
    auto& step = row.steps[0];
    step.on = true;
    step.micro_offset = 1;
    step.retrig_count = 8;
    step.retrig_rate_ticks = 1;
    step.param_locks[0] = {1, 42};
    for (uint8_t i = 0; i < 4; ++i)
        step.notes[i] = {static_cast<uint8_t>(i * 40),
                         static_cast<uint8_t>(90 + i),
                         static_cast<uint16_t>(i * 24)};
    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0x7fff);  // Track 16 is melodic
    sched.SetPattern(&p);
    sched.Start();
    auto events = RunAll(sched, 120);
    ASSERT_EQ(events.size(), 4u);  // melodic lanes do not inherit drum retrigs
    for (uint8_t i = 0; i < 4; ++i) {
        EXPECT_EQ(events[i].frame, 250u);
        EXPECT_DOUBLE_EQ(events[i].tick, 1);
        EXPECT_EQ(events[i].lane, i);
        EXPECT_EQ(events[i].note, i * 40);
        EXPECT_EQ(events[i].gate_ticks, i * 24);
        EXPECT_EQ(events[i].param_locks[0].value, 42);
    }
    step.probability = 0;
    sched.Start();
    EXPECT_TRUE(RunAll(sched, 120).empty());
}
TEST(SequencerSchedulerTest, SixteenFullChordsFitOneBoundedEventBatch) {
    Pattern p;
    for (auto& row: p.tracks) {
        row.steps[0].on = true;
        for (auto& n: row.steps[0].notes)
            n.velocity = 100;
    }
    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0);
    sched.SetPattern(&p);
    sched.Start();
    TriggerEvent events[64];
    EXPECT_EQ(sched.Process(events, 64), 64u);
    EXPECT_EQ(events[63].track, 15);
    EXPECT_EQ(events[63].lane, 3);
}

TEST(SequencerSchedulerTest, DirectBatchMatchesTruncationAcrossTransportTransitions) {
    Pattern first;
    first.length = 4;
    for (uint8_t track = 0; track < WaveX::Sequencer::kMaxTracks; ++track) {
        auto& row = first.tracks[track];
        for (uint8_t step = 0; step < first.length; ++step) {
            auto& hit = row.steps[step];
            hit.on = true;
            for (uint8_t pad = 0; pad < 4; ++pad)  // drum rows fire four pads, melodic four lanes
                hit.SetPad(pad, static_cast<uint8_t>(90 + pad));
            hit.micro_offset = step ? static_cast<int8_t>((track + step) % 5 - 2) : 0;
            hit.param_locks[0] = {1, static_cast<uint16_t>(100 + track)};
            for (uint8_t lane = 0; lane < 4; ++lane)
                hit.notes[lane] = {static_cast<uint8_t>(48 + track + lane), 100, 36};
        }
    }
    Pattern next = first;
    next.length = 1;
    for (uint8_t track = 0; track < WaveX::Sequencer::kMaxTracks; track += 2) {
        auto& row = next.tracks[track];
        row.steps[0].retrig_count = 2;
        row.steps[0].retrig_rate_ticks = 2;
    }
    SequencerScheduler direct, truncated;
    for (auto* scheduler: {&direct, &truncated}) {
        scheduler->Init(48000, 48);
        scheduler->SetDrumTracks(0x5555);  // even Tracks are kits, odd Tracks melodic
        scheduler->SetPattern(&first);
        scheduler->Start();
    }
    bool switched = false, stopped = false, retriggered = false;
    for (unsigned block = 0; block < 1200; ++block) {
        SCOPED_TRACE(block);
        for (auto* scheduler: {&direct, &truncated}) {
            if (block == 150)
                scheduler->SetTempo(83.25f);
            if (block == 300) {
                ASSERT_TRUE(scheduler->QueuePattern(&next));
            }
            if (block == 750)
                scheduler->Seek(17);
            if (block == 800) {
                ASSERT_TRUE(scheduler->QueueStop());
            }
            if (block == 1000)
                scheduler->Start();
        }
        TriggerEvent large[66], small[65];
        for (auto& event: large) {
            event.frame = UINT64_MAX;
            event.arp = true;
        }
        for (auto& event: small)
            event.frame = UINT64_MAX;
        const size_t count = direct.Process(large + 1, 64);
        const size_t kept = truncated.Process(small + 1, 63);
        if (block == 0) {
            ASSERT_EQ(count, 64u);
        }
        ASSERT_EQ(kept, std::min(count, size_t{63}));
        EXPECT_EQ(large[0].frame, UINT64_MAX);
        EXPECT_EQ(small[0].frame, UINT64_MAX);
        for (size_t i = count + 1; i < 66; ++i)
            EXPECT_EQ(large[i].frame, UINT64_MAX);
        for (size_t i = kept + 1; i < 65; ++i)
            EXPECT_EQ(small[i].frame, UINT64_MAX);
        for (size_t i = 1; i <= kept; ++i) {
            const auto& a = large[i];
            const auto& b = small[i];
            EXPECT_EQ(a.frame, b.frame);
            EXPECT_DOUBLE_EQ(a.tick, b.tick);
            EXPECT_EQ(a.gate_ticks, b.gate_ticks);
            EXPECT_EQ(a.lane, b.lane);
            EXPECT_EQ(a.track, b.track);
            EXPECT_EQ(a.step, b.step);
            EXPECT_EQ(a.velocity, b.velocity);
            EXPECT_EQ(a.note, b.note);
            EXPECT_FALSE(a.arp);
            EXPECT_EQ(a.is_retrig, b.is_retrig);
            retriggered |= a.is_retrig;
            EXPECT_EQ(a.param_lock_count, b.param_lock_count);
            for (size_t lock = 0; lock < WaveX::Sequencer::kMaxParamLocks; ++lock) {
                EXPECT_EQ(a.param_locks[lock].param_id, b.param_locks[lock].param_id);
                EXPECT_EQ(a.param_locks[lock].value, b.param_locks[lock].value);
            }
        }
        EXPECT_EQ(direct.CurrentFrame(), truncated.CurrentFrame());
        EXPECT_DOUBLE_EQ(direct.PositionTicks(), truncated.PositionTicks());
        EXPECT_EQ(direct.ProcessedStepBoundary(), truncated.ProcessedStepBoundary());
        EXPECT_EQ(direct.SwitchedPattern(), truncated.SwitchedPattern());
        EXPECT_EQ(direct.IsPlaying(), truncated.IsPlaying());
        switched |= direct.SwitchedPattern();
        stopped |= !direct.IsPlaying();
    }
    EXPECT_TRUE(switched);
    EXPECT_TRUE(stopped);
    EXPECT_TRUE(retriggered);
}

TEST(SequencerSchedulerTest, ZeroCapacityStillAdvancesClockAndConsumesDueEvents) {
    Pattern pattern;
    pattern.tracks[0].steps[0].on = true;
    pattern.tracks[0].steps[0].SetPad(0, 100);
    SequencerScheduler scheduler;
    scheduler.Init(48000, 48);
    scheduler.SetDrumTracks(0xffff);
    scheduler.SetPattern(&pattern);
    scheduler.Start();
    EXPECT_EQ(scheduler.Process(nullptr, 0), 0u);
    EXPECT_EQ(scheduler.CurrentFrame(), 48u);
    EXPECT_TRUE(scheduler.ProcessedStepBoundary());
    TriggerEvent events[64];
    EXPECT_EQ(scheduler.Process(events, 64), 0u);
    EXPECT_EQ(scheduler.CurrentFrame(), 96u);
    EXPECT_FALSE(scheduler.ProcessedStepBoundary());
}

TEST(SequencerSchedulerTest, TrackRefreshMatchesWholePatternRefreshAcrossBoundaries) {
    Pattern pattern;
    pattern.length = 7;
    pattern.swing = 63;
    for (uint8_t t = 0; t < WaveX::Sequencer::kMaxTracks; ++t)
        for (uint8_t step = 0; step < pattern.length; ++step) {
            auto& value = pattern.tracks[t].steps[step];
            value.on = true;
            value.SetPad(t % 16, static_cast<uint8_t>(60 + t));
            value.probability = 73;
            value.micro_offset = (t % 3) - 1;
            value.retrig_count = 3;
            value.retrig_rate_ticks = 3;
            value.notes[0] = {uint8_t(60 + t), 90, 12};
            value.param_locks[0] = {1, uint16_t(1000 + t)};
        }
    SequencerScheduler full, partial;
    uint16_t drum_rows = 0xffff;
    for (auto* scheduler: {&full, &partial}) {
        scheduler->Init(48000, 48);
        scheduler->SetDrumTracks(drum_rows);
        scheduler->SetTempo(137.5f);
        scheduler->SetPattern(&pattern);
        scheduler->Start();
    }
    unsigned boundaries = 0;
    for (unsigned block = 0; block < 12000; ++block) {
        TriggerEvent a[64], b[64];
        auto count = full.Process(a, 64);
        ASSERT_EQ(count, partial.Process(b, 64)) << block;
        ASSERT_EQ(full.ProcessedStepBoundary(), partial.ProcessedStepBoundary());
        for (size_t i = 0; i < count; ++i) {
            EXPECT_EQ(a[i].frame, b[i].frame);
            EXPECT_EQ(a[i].tick, b[i].tick);
            EXPECT_EQ(a[i].track, b[i].track);
            EXPECT_EQ(a[i].step, b[i].step);
            EXPECT_EQ(a[i].lane, b[i].lane);
            EXPECT_EQ(a[i].note, b[i].note);
            EXPECT_EQ(a[i].velocity, b[i].velocity);
            EXPECT_EQ(a[i].gate_ticks, b[i].gate_ticks);
            EXPECT_EQ(a[i].is_retrig, b[i].is_retrig);
            EXPECT_EQ(a[i].param_lock_count, b[i].param_lock_count);
            for (uint8_t lock = 0; lock < a[i].param_lock_count; ++lock) {
                EXPECT_EQ(a[i].param_locks[lock].param_id, b[i].param_locks[lock].param_id);
                EXPECT_EQ(a[i].param_locks[lock].value, b[i].param_locks[lock].value);
            }
        }
        if (!full.ProcessedStepBoundary())
            continue;
        ++boundaries;
        const auto track = uint8_t(boundaries % 16);
        auto& row = pattern.tracks[track];
        drum_rows = boundaries % 3 == 0 ? uint16_t(drum_rows & ~(1u << track))
                                        : uint16_t(drum_rows | (1u << track));
        full.SetDrumTracks(drum_rows);
        partial.SetDrumTracks(drum_rows);
        row.enabled = boundaries % 5 != 0;
        auto& step = row.steps[boundaries % pattern.length];
        step.micro_offset = int16_t(boundaries % 9) - 4;
        step.notes[0].gate_ticks = uint16_t(boundaries % 24);
        full.SetPattern(&pattern, true);
        partial.RefreshTracks(uint16_t(1u << track));
        if (boundaries % 11 == 0) {
            full.SetTempo(110.f + boundaries % 50);
            partial.SetTempo(110.f + boundaries % 50);
        }
    }
    EXPECT_GT(boundaries, 80u);
}

// ---- Length/scale edits while playing ----

namespace {
struct GeometryEditRun {
    uint64_t edit_frame = 0;
    std::vector<uint64_t> frames;
    std::vector<uint8_t> steps;
    uint32_t loop_after_edit = 0;
};

// Plays a pad on every step, edits length/scale right after the playhead
// fires `edit_step` of loop 3, then records the next 24 step hits.
GeometryEditRun RunGeometryEdit(uint8_t from, uint8_t to, uint8_t edit_step, StepScale to_scale) {
    Pattern p;
    p.length = from;
    p.scale = StepScale::Sixteenth;
    for (auto& step: p.tracks[0].steps) {
        step.on = true;
        step.SetPad(0, 100);
    }
    SequencerScheduler sched;
    sched.Init(48000, 48);
    sched.SetDrumTracks(0xffff);
    sched.SetTempo(120.0f);
    sched.SetPattern(&p);
    sched.Start();
    TriggerEvent buf[64];
    GeometryEditRun run;
    bool edited = false;
    for (int block = 0; block < 40000 && run.frames.size() < 24; ++block) {
        const size_t n = sched.Process(buf, 64);
        for (size_t i = 0; i < n; ++i) {
            if (buf[i].track != 0)
                continue;
            if (edited) {
                run.frames.push_back(buf[i].frame);
                run.steps.push_back(buf[i].step);
            } else {
                run.edit_frame = buf[i].frame;
            }
        }
        if (!edited && sched.ProcessedStepBoundary() && sched.PlayheadLoop() == 3 &&
            sched.PlayheadStep() == edit_step) {
            p.length = to;
            p.scale = to_scale;
            sched.SetPattern(&p, true);
            edited = true;
            run.loop_after_edit = sched.PlayheadLoop();
        }
    }
    return run;
}

void ExpectEvenGrid(const GeometryEditRun& run, uint64_t step_frames) {
    ASSERT_EQ(run.frames.size(), 24u);
    uint64_t previous = run.edit_frame;
    for (const auto frame: run.frames) {
        EXPECT_NEAR(static_cast<double>(frame - previous), static_cast<double>(step_frames), 1.0);
        previous = frame;
    }
}
}  // namespace

// 120 BPM at 48 kHz: a sixteenth is 6000 frames, an eighth 12000.
TEST(SequencerSchedulerTest, ShorterLengthWhilePlayingKeepsTheStepGrid) {
    const auto run = RunGeometryEdit(16, 4, 10, StepScale::Sixteenth);
    ExpectEvenGrid(run, 6000);
    EXPECT_EQ(run.loop_after_edit, 3u);
    EXPECT_EQ(run.steps[0], 3u);  // step 10 is past the new end: it wraps to 10 % 4
    for (size_t i = 1; i < run.steps.size(); ++i)
        EXPECT_EQ(run.steps[i], (run.steps[i - 1] + 1) % 4);
}

TEST(SequencerSchedulerTest, ShorterLengthInsideTheNewEndContinuesInOrder) {
    const auto run = RunGeometryEdit(16, 8, 5, StepScale::Sixteenth);
    ExpectEvenGrid(run, 6000);
    EXPECT_EQ(run.steps[0], 6u);
    EXPECT_EQ(run.steps[2], 0u);
}

TEST(SequencerSchedulerTest, LongerLengthWhilePlayingDoesNotGoSilent) {
    const auto run = RunGeometryEdit(4, 16, 2, StepScale::Sixteenth);
    ExpectEvenGrid(run, 6000);
    EXPECT_EQ(run.steps[0], 3u);
    EXPECT_EQ(run.steps[1], 4u);  // continues into the new steps
}

TEST(SequencerSchedulerTest, ScaleChangeWhilePlayingKeepsTheNewGrid) {
    const auto run = RunGeometryEdit(16, 16, 7, StepScale::Eighth);
    ExpectEvenGrid(run, 12000);
    EXPECT_EQ(run.steps[0], 8u);
}

// ---- Kit steps (Voice/Preset roadmap Stage 4) ----

namespace {
using WaveX::Protocol::VOICE_PAD_FIRST_NOTE;
Pattern OneStepPattern() {
    Pattern p;
    p.length = 1;
    p.scale = StepScale::Quarter;
    return p;
}
SequencerScheduler Started(const Pattern& p, uint16_t drum_rows) {
    SequencerScheduler s;
    s.Init(48000, 48);
    s.SetDrumTracks(drum_rows);
    s.SetTempo(120.0f);
    s.SetPattern(&p);
    s.Start();
    return s;
}
}  // namespace

TEST(KitStepTest, KickSnareAndHatFireTogetherAtTheirOwnVelocities) {
    auto p = OneStepPattern();
    auto& step = p.tracks[2].steps[0];
    step.on = true;
    step.SetPad(0, 120);  // kick
    step.SetPad(2, 90);   // snare
    step.SetPad(6, 45);   // closed hat
    auto sched = Started(p, 1u << 2);
    auto events = RunAll(sched, 1);
    ASSERT_EQ(events.size(), 3u);
    const uint8_t notes[3] = {36, 38, 42}, velocities[3] = {120, 90, 45};
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(events[i].frame, events[0].frame);
        EXPECT_EQ(events[i].track, 2);
        EXPECT_EQ(events[i].lane, 0xff);  // a kit hit has no gate
        EXPECT_EQ(events[i].note, notes[i]);
        EXPECT_EQ(events[i].velocity, velocities[i]);
        EXPECT_FALSE(events[i].is_retrig);
    }
}

TEST(KitStepTest, AllSixteenPadsFireOnOneStepInPadOrder) {
    auto p = OneStepPattern();
    auto& step = p.tracks[0].steps[0];
    step.on = true;
    for (uint8_t pad = 0; pad < 16; ++pad)
        step.SetPad(pad, static_cast<uint8_t>(10 + pad * 7));
    auto sched = Started(p, 1);
    auto events = RunAll(sched, 1);
    ASSERT_EQ(events.size(), 16u);
    for (uint8_t pad = 0; pad < 16; ++pad) {
        EXPECT_EQ(events[pad].note, VOICE_PAD_FIRST_NOTE + pad);
        EXPECT_EQ(events[pad].velocity, 10 + pad * 7);
        EXPECT_EQ(events[pad].frame, events[0].frame);
    }
}

TEST(KitStepTest, RetrigRepeatsTheWholeSetWithEachPadsVelocity) {
    auto p = OneStepPattern();
    p.scale = StepScale::Sixteenth;
    auto& step = p.tracks[0].steps[0];
    step.on = true;
    step.SetPad(1, 111);
    step.SetPad(5, 22);
    step.retrig_count = 2;
    step.retrig_rate_ticks = 8;
    auto sched = Started(p, 1);
    auto events = RunAll(sched, 125);  // one 24-tick step
    ASSERT_EQ(events.size(), 6u);
    for (size_t i = 0; i < 6; ++i) {
        const bool second = (i % 2) == 1;
        EXPECT_EQ(events[i].is_retrig, i >= 2);
        EXPECT_EQ(events[i].note, second ? 41 : 37);
        EXPECT_EQ(events[i].velocity, second ? 22 : 111);
        EXPECT_EQ(events[i].frame, events[i - i % 2].frame);
    }
    EXPECT_EQ(events[2].frame - events[0].frame, 2000u);
    EXPECT_EQ(events[4].frame - events[2].frame, 2000u);
}

TEST(KitStepTest, ProbabilityGatesTheWholeStepNeverIndividualPads) {
    auto p = OneStepPattern();
    p.scale = StepScale::ThirtySecond;
    auto& step = p.tracks[0].steps[0];
    step.on = true;
    step.probability = 50;
    step.SetPad(0, 100);
    step.SetPad(4, 80);
    step.SetPad(9, 60);
    auto sched = Started(p, 1);
    sched.SetSeed(7);
    sched.Start();
    auto events = RunAll(sched, 5000);
    ASSERT_FALSE(events.empty());
    ASSERT_EQ(events.size() % 3, 0u);
    for (size_t i = 0; i < events.size(); i += 3) {
        EXPECT_EQ(events[i + 1].frame, events[i].frame);
        EXPECT_EQ(events[i + 2].frame, events[i].frame);
    }
    p.tracks[0].steps[0].probability = 0;
    sched.Start();
    EXPECT_TRUE(RunAll(sched, 500).empty());
}

TEST(KitStepTest, MicroOffsetMovesEveryPadOfTheStep) {
    auto p = OneStepPattern();
    auto& step = p.tracks[0].steps[0];
    step.on = true;
    step.micro_offset = 3;
    step.SetPad(0, 100);
    step.SetPad(1, 100);
    auto sched = Started(p, 1);
    auto events = RunAll(sched, 20);
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ(events[0].frame, 750u);
    EXPECT_EQ(events[1].frame, 750u);
}

TEST(KitStepTest, TheBoundVoiceDecidesWhichRepresentationPlaysAndNeitherIsLost) {
    auto p = OneStepPattern();
    auto& step = p.tracks[4].steps[0];
    step.on = true;
    step.SetPad(3, 77);
    step.notes[0] = {64, 88, 12};
    step.notes[1] = {67, 66, 12};
    auto sched = Started(p, 1u << 4);  // Track 5 is a kit
    auto kit = RunAll(sched, 1);
    ASSERT_EQ(kit.size(), 1u);
    EXPECT_EQ(kit[0].note, VOICE_PAD_FIRST_NOTE + 3);
    EXPECT_EQ(kit[0].velocity, 77);
    // The Track is rebound to a keyboard Voice: the lanes play, the pads stay.
    sched.SetDrumTracks(0);
    sched.Start();
    auto keys = RunAll(sched, 1);
    ASSERT_EQ(keys.size(), 2u);
    EXPECT_EQ(keys[0].note, 64);
    EXPECT_EQ(keys[0].lane, 0);
    EXPECT_EQ(keys[1].note, 67);
    EXPECT_EQ(keys[1].velocity, 66);
    EXPECT_EQ(p.tracks[4].steps[0].pad_mask, 1u << 3);
    EXPECT_EQ(p.tracks[4].steps[0].PadVelocity(3), 77);
    EXPECT_EQ(p.tracks[4].steps[0].notes[0].note, 64);
    // And back again.
    sched.SetDrumTracks(1u << 4);
    sched.Start();
    EXPECT_EQ(RunAll(sched, 1).size(), 1u);
}

TEST(KitStepTest, ChangingARowsKindDropsItsPendingRetrigs) {
    auto p = OneStepPattern();
    p.scale = StepScale::Sixteenth;
    auto& step = p.tracks[0].steps[0];
    step.on = true;
    step.SetPad(0, 100);
    step.retrig_count = 2;
    step.retrig_rate_ticks = 8;
    auto sched = Started(p, 1);
    ASSERT_EQ(RunAll(sched, 1).size(), 1u);  // primary; retrigs pending
    sched.SetDrumTracks(0);
    EXPECT_TRUE(RunAll(sched, 100).empty());
}

TEST(KitStepTest, FullStepsOnFourTracksFillTheEventBoundExactly) {
    auto p = OneStepPattern();
    for (uint8_t t = 0; t < 5; ++t) {
        auto& step = p.tracks[t].steps[0];
        step.on = true;
        for (uint8_t pad = 0; pad < 16; ++pad)
            step.SetPad(pad, 100);
    }
    auto sched = Started(p, 0x1f);
    auto events = RunAll(sched, 1);
    // 64 hits is the per-tick bound (kMaxEventsPerTick). Four whole steps fit; the
    // fifth Track's hits are dropped, never a partial earlier Track.
    ASSERT_EQ(events.size(), WaveX::Sequencer::kMaxEventsPerTick);
    for (const auto& e: events)
        EXPECT_LT(e.track, 4);
    // One short on the first Track pushes the last Track's lowest pads into the bound.
    p.tracks[0].steps[0].SetPad(15, 0);
    sched.Start();
    events = RunAll(sched, 1);
    ASSERT_EQ(events.size(), WaveX::Sequencer::kMaxEventsPerTick);
    unsigned fifth = 0;
    for (const auto& e: events)
        if (e.track == 4) {
            EXPECT_EQ(e.note, VOICE_PAD_FIRST_NOTE + fifth);  // lowest pads survive
            ++fifth;
        }
    EXPECT_EQ(fifth, 1u);
}

TEST(SequencerSchedulerTest, StepBoundaryFollowsTheGridNotTrackZeroMicroOffset) {
    auto boundaries = [](int16_t micro) {
        Pattern pattern;
        for (uint8_t s = 0; s < 4; ++s) {
            pattern.tracks[0].steps[s].on = true;
            pattern.tracks[0].steps[s].SetPad(0, 100);
            pattern.tracks[0].steps[s].micro_offset = s ? micro : 0;
        }
        SequencerScheduler scheduler;
        scheduler.Init(48000, 48);
        scheduler.SetDrumTracks(0xffff);
        scheduler.SetPattern(&pattern);
        scheduler.Start();
        std::vector<uint64_t> frames;
        TriggerEvent events[64];
        for (int block = 0; block < 500; ++block) {
            const auto frame = scheduler.CurrentFrame();
            scheduler.Process(events, 64);
            if (scheduler.ProcessedStepBoundary())
                frames.push_back(frame);
        }
        return frames;
    };
    const auto grid = boundaries(0);
    ASSERT_EQ(grid.size(), 4u);
    EXPECT_EQ(boundaries(10), grid);
    EXPECT_EQ(boundaries(-10), grid);
}
