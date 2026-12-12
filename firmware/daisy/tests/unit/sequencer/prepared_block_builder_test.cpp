// Roadmap 2.S S3 differential test: the prepared-block builder against the
// derivation the audio callback used before the sequencer context
// (drain_sequencer up to 2026-12-12). Two transports run the same scripted
// workload; every block's triggers (frame, note, velocity, lane, locks, gate
// end, cleanup release), cleanup cuts, mute mask, and the timing inputs of
// the arp, global LFO and voice tempo must match exactly.

#include "sequencer/prepared_block_builder.hpp"

#include <gtest/gtest.h>

#include "sequencer/sequencer_transport.hpp"
#include <cstring>
#include <memory>
#include <vector>

using namespace WaveX::Sequencer;
using namespace WaveX::Protocol;

namespace {

constexpr uint16_t kBlock = 48;

struct Cut {
    uint16_t offset;
    bool holds_only;
    bool operator==(const Cut& o) const { return offset == o.offset && holds_only == o.holds_only; }
};

struct Trigger {
    uint16_t offset;
    uint8_t track, note, velocity, lane, lock_count;
    bool retrig;
    ParamLock locks[kMaxParamLocks];
    uint16_t release_offset;
    double gate_tick;
};

struct Block {
    std::vector<Cut> cuts;
    uint16_t mute = 0;
    std::vector<Trigger> triggers;
    uint64_t sequencer_frame = 0;
    double start_tick = 0;
    uint32_t arp_epoch = 0, run_epoch = 0;
    float tempo = 0;
    bool playing = false, fired = false, recall = false;
};

// drain_sequencer's derivation, verbatim apart from recording instead of
// calling the voice manager.
struct Legacy {
    uint32_t run_epoch = 0, pattern_epoch = 0;
    TriggerEvent events[kMaxEventsPerTick];

    Block Run(SequencerTransport& t, bool recall) {
        Block b;
        b.recall = recall;
        auto& sch = t.scheduler();
        const uint64_t block_start_frame = sch.CurrentFrame();
        b.sequencer_frame = block_start_frame;
        const auto current_run = sch.RunEpoch();
        const bool run_changed = run_epoch != current_run || !t.IsPlaying();
        if (run_changed || pattern_epoch != t.PatternEpoch()) {
            b.cuts.push_back({0, !run_changed});
            run_epoch = current_run;
            pattern_epoch = t.PatternEpoch();
        }
        uint16_t muted = 0;
        const auto& playing_pattern = t.PlaybackPattern();
        const uint16_t drum_rows = t.DrumTracks();
        for (uint8_t i = 0; i < 16; ++i)
            if (!playing_pattern.tracks[i].enabled || RowIsDrum(drum_rows, i))
                muted |= static_cast<uint16_t>(1u << i);
        b.mute = muted;
        const double arp_start_tick = sch.PositionTicks();
        const auto boundary_frame =
            sch.HasQueuedPattern() ? sch.QueuedBoundaryFrame() : block_start_frame;
        uint16_t cleanup_offset = UINT16_MAX;
        bool cleanup_holds_only = false;
        size_t event_count = t.Tick(events, kMaxEventsPerTick);
        if (pattern_epoch != t.PatternEpoch() || run_epoch != sch.RunEpoch()) {
            cleanup_offset = static_cast<uint16_t>(
                boundary_frame > block_start_frame && boundary_frame < block_start_frame + kBlock
                    ? boundary_frame - block_start_frame
                    : 0);
            cleanup_holds_only = run_epoch == sch.RunEpoch();
            b.cuts.push_back({cleanup_offset, cleanup_holds_only});
            pattern_epoch = t.PatternEpoch();
            run_epoch = sch.RunEpoch();
        }
        b.tempo = sch.Tempo();
        b.start_tick = arp_start_tick;
        b.arp_epoch = current_run;
        b.playing = t.IsPlaying();
        b.run_epoch = sch.RunEpoch();
        b.fired = event_count != 0;
        for (size_t i = 0; i < event_count; ++i) {
            const auto& event = events[i];
            const uint64_t frame = event.frame;
            if (!(frame >= block_start_frame && frame - block_start_frame < kBlock))
                continue;
            const auto offset = static_cast<uint16_t>(frame - block_start_frame);
            Trigger tr{};
            tr.offset = offset;
            tr.track = event.track;
            tr.note = event.note;
            tr.velocity = event.velocity;
            tr.lane = event.lane;
            tr.retrig = event.is_retrig;
            tr.lock_count = event.param_lock_count;
            std::memcpy(tr.locks, event.param_locks, sizeof(tr.locks));
            tr.release_offset = UINT16_MAX;
            if (!event.arp && cleanup_offset != UINT16_MAX && offset < cleanup_offset &&
                (!cleanup_holds_only || !event.gate_ticks))
                tr.release_offset = static_cast<uint16_t>(cleanup_offset - offset);
            tr.gate_tick =
                !event.arp && event.gate_ticks
                    ? event.tick + (event.gate_span > 0 ? event.gate_span : event.gate_ticks)
                    : 0;
            b.triggers.push_back(tr);
        }
        return b;
    }
};

Block FromPrepared(const PreparedBlock& slot) {
    Block b;
    const auto& h = slot.header;
    for (uint16_t i = 0; i < h.control_count; ++i) {
        const auto& c = slot.controls[i];
        if (c.type == PreparedControlType::Cut) {
            EXPECT_EQ(c.value, 0xffff);
            b.cuts.push_back({c.offset, (c.flags & 1) != 0});
        } else if (c.type == PreparedControlType::MixerRecall) {
            b.recall = true;
        } else {
            ADD_FAILURE() << "S3 emits only Cut and MixerRecall controls";
        }
    }
    b.mute = h.mute_mask;
    for (uint16_t i = 0; i < h.trigger_count; ++i) {
        const auto& p = slot.triggers[i];
        Trigger tr{};
        tr.offset = p.offset;
        tr.track = p.track;
        tr.note = p.note;
        tr.velocity = p.velocity;
        tr.lane = p.lane;
        tr.retrig = (p.flags & PreparedTrigger::kRetrig) != 0;
        tr.lock_count = p.lock_count;
        std::memcpy(tr.locks, p.locks, sizeof(tr.locks));
        tr.release_offset = p.release_offset;
        tr.gate_tick = p.gate_tick;
        EXPECT_EQ(p.flags & PreparedTrigger::kArp, 0);
        EXPECT_EQ(p.handle, kNoHandle);
        b.triggers.push_back(tr);
    }
    b.sequencer_frame = h.sequencer_frame;
    b.start_tick = h.start_tick;
    b.arp_epoch = h.arp_epoch;
    b.run_epoch = h.run_epoch;
    b.tempo = h.tempo;
    b.playing = h.playing != 0;
    b.fired = h.fired != 0;
    return b;
}

void ExpectSame(const Block& a, const Block& b, int block) {
    SCOPED_TRACE(block);
    ASSERT_EQ(a.cuts.size(), b.cuts.size());
    for (size_t i = 0; i < a.cuts.size(); ++i)
        EXPECT_TRUE(a.cuts[i] == b.cuts[i]) << "cut " << i;
    EXPECT_EQ(a.mute, b.mute);
    EXPECT_EQ(a.sequencer_frame, b.sequencer_frame);
    // Bit-identical doubles: the same expression on the same inputs.
    EXPECT_EQ(std::memcmp(&a.start_tick, &b.start_tick, sizeof(double)), 0);
    EXPECT_EQ(a.arp_epoch, b.arp_epoch);
    EXPECT_EQ(a.run_epoch, b.run_epoch);
    EXPECT_EQ(a.tempo, b.tempo);
    EXPECT_EQ(a.playing, b.playing);
    EXPECT_EQ(a.fired, b.fired);
    EXPECT_EQ(a.recall, b.recall);
    ASSERT_EQ(a.triggers.size(), b.triggers.size());
    for (size_t i = 0; i < a.triggers.size(); ++i) {
        const auto& x = a.triggers[i];
        const auto& y = b.triggers[i];
        SCOPED_TRACE(i);
        EXPECT_EQ(x.offset, y.offset);
        EXPECT_EQ(x.track, y.track);
        EXPECT_EQ(x.note, y.note);
        EXPECT_EQ(x.velocity, y.velocity);
        EXPECT_EQ(x.lane, y.lane);
        EXPECT_EQ(x.retrig, y.retrig);
        EXPECT_EQ(x.lock_count, y.lock_count);
        EXPECT_EQ(std::memcmp(x.locks, y.locks, sizeof(x.locks)), 0);
        EXPECT_EQ(x.release_offset, y.release_offset);
        EXPECT_EQ(std::memcmp(&x.gate_tick, &y.gate_tick, sizeof(double)), 0);
    }
}

// Melodic rows with short, long (overlapping) and held gates, swing, micro
// offsets, retrigs and locks; kit rows with several pads.
void Program(SequencerTransport& t) {
    auto& p = t.pattern();
    p.length = 16;
    p.swing = 62;
    for (uint8_t s = 0; s < 16; ++s) {
        auto& melodic = p.tracks[0].steps[s];
        melodic.on = p.tracks[3].steps[s].on = p.tracks[1].steps[s].on = true;
        if (s % 2 == 0) {
            melodic.notes[0] = {static_cast<uint8_t>(48 + s), 100, 24};
            melodic.notes[1] = {static_cast<uint8_t>(55 + s), 90, 120};  // spans five steps
        }
        if (s % 4 == 1) {
            melodic.notes[2] = {64, 80, 0};  // hold until the lane retriggers
            melodic.micro_offset = static_cast<int16_t>(s % 8 == 1 ? 5 : -4);
        }
        if (s == 6) {
            melodic.retrig_count = 3;
            melodic.retrig_rate_ticks = 6;
            melodic.param_locks[0] = {static_cast<uint8_t>(PARAM_PAN), 12000};
            melodic.param_locks[1] = {static_cast<uint8_t>(PARAM_PAN + 1), 400};
        }
        auto& lead = p.tracks[3].steps[s];
        if (s % 3 == 0)
            lead.notes[0] = {static_cast<uint8_t>(70 - s), 70, 30};
        auto& kit = p.tracks[1].steps[s];
        if (s % 4 == 0) {
            kit.SetPad(0, 120);
            kit.SetPad(3, 64);
        }
        if (s % 8 == 4) {
            kit.SetPad(9, 33);
            kit.retrig_count = 2;
            kit.retrig_rate_ticks = 12;
        }
    }
}

// The MIDI clock source each transport hears.
struct ClockSource {
    double next_clock = 0;
    uint16_t seq = 0;
};

void Script(SequencerTransport& t, int block, ClockSource& source) {
    const auto play = [&](uint8_t command, uint8_t clock, uint16_t tempo, uint16_t position) {
        t.ApplyTransport({command, clock, SEQ_INPUT_PLAY, 0, tempo, position});
    };
    switch (block) {
        case 5:
            play(SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 12000, 0);
            break;
        case 900:
            play(SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 13750, 0);  // tempo change
            break;
        case 1300:
            t.ApplyPatternOp({SEQ_OP_SET_NOTE_LANE, 0, 3, 0, uint16_t(61 | (99 << 8)), 200});
            break;
        case 1700:
            t.ApplyPatternOp({SEQ_OP_TRACK_MUTE, 3, 0, 0, 0, 0});
            break;
        case 2100:
            play(SEQ_TRANSPORT_STOP, SEQ_CLOCK_INTERNAL, 13750, 0);
            break;
        case 2200:
            play(SEQ_TRANSPORT_CONTINUE, SEQ_CLOCK_INTERNAL, 13750, 3);  // seek
            break;
        case 2600:
            play(SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, 9100, 0);  // restart, slower
            break;
        case 3000:
            t.ApplyPatternOp({SEQ_OP_TRACK_MUTE, 3, 0, 0, 1, 0});
            break;
        case 3400:
            play(SEQ_TRANSPORT_PLAY, SEQ_CLOCK_MIDI, 12000, 0);  // armed for MIDI Start
            break;
        case 3420:
            t.OnMidiClock(MidiClockEventMessage(MIDI_CLK_START, 0, 0, 0, 0));
            break;
        default:
            break;
    }
    // From block 3420, a 123 BPM MIDI clock with a little jitter: the
    // follower's servo changes the tempo nearly every block.
    if (block >= 3421) {
        static constexpr double kPeriodUs = 2.5e6 / 123.0;
        const int n = block - 3421;
        const double due = n * 1000.0;
        while (source.next_clock <= due) {
            const auto jitter = static_cast<uint32_t>((source.seq * 37) % 300);
            t.OnMidiClock(MidiClockEventMessage(
                MIDI_CLK_TICK, 0, source.seq, static_cast<uint32_t>(kPeriodUs) - 150 + jitter, 0));
            ++source.seq;
            source.next_clock += kPeriodUs;
        }
    }
}

struct Transport : SequencerTransport {
    Transport() {
        Init(48000, kBlock);
        SetDrumTracks(0x0002);  // Track 2 is a kit
        Program(*this);
    }
};

}  // namespace

TEST(PreparedBlockBuilderTest, MatchesTheLegacyCallbackDerivation) {
    // Each transport is large; keep them off the test stack.
    auto legacy_transport = std::make_unique<Transport>();
    auto prepared_transport = std::make_unique<Transport>();
    Legacy legacy;
    auto builder = std::make_unique<PreparedBlockBuilder>();
    builder->Reset();
    auto slot = std::make_unique<PreparedBlock>();
    ClockSource legacy_clock, prepared_clock;
    size_t triggers = 0, gated = 0, released = 0, cuts = 0;
    for (int block = 0; block < 5600; ++block) {
        // Both script steps run on their own transport before the block, as
        // the command drain did before the tick.
        Script(*legacy_transport, block, legacy_clock);
        const bool recall = block % 333 == 7;
        const Block expected = legacy.Run(*legacy_transport, recall);

        Script(*prepared_transport, block, prepared_clock);
        *slot = PreparedBlock{};
        slot->header.start_frame = static_cast<uint64_t>(block) * kBlock;
        builder->Build(
            *prepared_transport,
            slot.get(),
            kBlock,
            [](bool) { return false; },
            [&] { return recall; });
        ASSERT_EQ(slot->header.start_frame, static_cast<uint64_t>(block) * kBlock);
        const Block actual = FromPrepared(*slot);
        ExpectSame(expected, actual, block);
        if (HasFatalFailure() || HasFailure())
            return;

        // The callback converts gate ends with the header's timebase; it must
        // match the scheduler's own conversion in that block.
        for (const auto& t: actual.triggers)
            if (t.gate_tick > 0)
                EXPECT_EQ(slot->header.timebase.FrameAtTick(t.gate_tick),
                          legacy_transport->scheduler().FrameAtTick(t.gate_tick));
        for (double tick = actual.start_tick - 3; tick < actual.start_tick + 40; tick += 0.37)
            ASSERT_EQ(slot->header.timebase.FrameAtTick(tick),
                      legacy_transport->scheduler().FrameAtTick(tick));
        triggers += actual.triggers.size();
        for (const auto& t: actual.triggers) {
            gated += t.gate_tick > 0;
            released += t.release_offset != UINT16_MAX;
        }
        cuts += actual.cuts.size();
    }
    // The workload exercised what it claims to (one block is 1 ms: about 45
    // sixteenth steps in all).
    EXPECT_GT(triggers, 100u);
    EXPECT_GT(gated, 40u);
    EXPECT_GT(cuts, 100u);
    (void)released;
}

TEST(PreparedBlockBuilderTest, SkippedBlocksCarryTheirCleanupIntoTheNextBlock) {
    auto transport = std::make_unique<Transport>();
    auto builder = std::make_unique<PreparedBlockBuilder>();
    builder->Reset();
    auto slot = std::make_unique<PreparedBlock>();
    const auto build = [&](PreparedBlock* s, bool recall) {
        builder->Build(*transport, s, kBlock, [](bool) { return false; }, [&] { return recall; });
    };
    transport->ApplyTransport(
        {SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12000, 0});
    for (int i = 0; i < 200; ++i)
        build(slot.get(), false);
    // A Pattern change ends holds only; the skipped block carries that.
    transport->ApplyPatternOp({SEQ_OP_SET_NOTE_LANE, 0, 3, 0, uint16_t(61 | (99 << 8)), 200});
    const uint64_t before = transport->scheduler().CurrentFrame();
    build(nullptr, true);
    EXPECT_EQ(transport->scheduler().CurrentFrame(), before + kBlock) << "skipped blocks advance";
    *slot = PreparedBlock{};
    build(slot.get(), false);
    ASSERT_GE(slot->header.control_count, 1);
    bool recall = false;
    for (uint16_t i = 0; i < slot->header.control_count; ++i)
        recall |= slot->controls[i].type == PreparedControlType::MixerRecall;
    EXPECT_TRUE(recall) << "a recall decided in a skipped block still applies";

    // Stop in a skipped block: the next block cuts everything at its start.
    transport->ApplyTransport(
        {SEQ_TRANSPORT_STOP, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12000, 0});
    build(nullptr, false);
    *slot = PreparedBlock{};
    build(slot.get(), false);
    ASSERT_GE(slot->header.control_count, 1);
    EXPECT_EQ(slot->controls[0].type, PreparedControlType::Cut);
    EXPECT_EQ(slot->controls[0].offset, 0);
    EXPECT_EQ(slot->controls[0].flags & 1, 0) << "a full cut, not holds-only";
}
