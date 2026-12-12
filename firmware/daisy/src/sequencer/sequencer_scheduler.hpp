#pragma once

// Sample-accurate step scheduler (roadmap Phase 2 item 1; design:
// docs/features/sequencer.md §1-2). HAL-free: operates on a caller-owned
// Pattern pointer and plain arithmetic, so it is host-testable without any
// Daisy hardware or cross compiler - same pattern as voice_manager.hpp.
//
// Placement (per sequencer.md §1): this class is driven once per 1 kHz
// control tick (one audio block) from the Daisy audio callback, at the same
// site as the paraphonic envelope / CV staging. The callback-owned transport
// supplies the required pending/active Pattern hand-off between steps.
// Named ITCM sections keep step preparation beside the audio callback; Start
// (once per play) lives in cacheable D2 SRAM. Host builds erase the placement
// annotations. See callback-performance-log.md.
//
// Timing model / anti-drift design (sequencer.md §2 wants "fixed point...
// to avoid drift" - the design below achieves that goal, but not via a
// literal Q32.32 accumulator; see the note below for why):
//
// The absolute audio frame counter (`frame_counter_`) is the ONLY quantity
// ever accumulated across Process() calls, and it accumulates by adding
// the exact integer `block_size_` each time - pure integer arithmetic,
// provably driftless regardless of tempo.
//
// Every pattern-derived quantity (a step's internal-PPQN-tick position) is
// computed fresh from pure integer inputs (step index, loop count) each
// time it's needed - never accumulated - so it carries no history to drift.
//
// The one place a fractional/irrational-in-binary quantity appears is the
// tick<->frame conversion (tempo in BPM rarely gives a dyadic frames-per-tick
// ratio). The key design choice: convert tick -> frame with a single fresh
// multiply against the *exact* target tick value every time a candidate
// event is checked (TickToFrame()), rather than accumulating a per-block
// tick delta and comparing against a running phase. An earlier version of
// this class did the latter (an accumulated Q32.32 phase compared against
// a fuzzy per-block boundary) and it failed the 10-minute drift test at
// exactly 120 BPM: the per-block delta for 0.192 ticks/block isn't exactly
// representable in binary, so repeatedly adding its rounded fixed-point
// value 600,000 times accumulated enough error to flip an exact-integer
// target tick onto the wrong side of a block boundary, landing beat 1200
// at frame 28,799,999 instead of 28,800,000. Computing frame = tick *
// frames_per_tick fresh (no accumulation) avoids that entirely - for a
// "nice" tempo/rate pair like 120 BPM @ 48 kHz, frames_per_tick is exactly
// 250.0 in double precision, so target_tick * 250.0 is an *exact* result
// for any integer target_tick, with zero rounding at all. Tempo changes re-anchor
// tick/frame conversion at the current musical phase; they never rescale all
// elapsed frames. Pattern launches establish a new grid origin on that timebase.
//
// Real-time-safety: Process() does no allocation and no I/O; the local
// working buffer is caller-owned, with fixed-size stack fallback for smaller
// output capacities. Safe to call from the audio
// callback's control-tick context (architecture.md §1) PROVIDED the
// Pattern this scheduler points at is not mutated concurrently - that
// discipline (double-buffered pattern rows, edits applied between steps)
// is the caller's responsibility per sequencer.md §4 and is not
// implemented in this class.

#include "memory_sections.h"

#include "pattern.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace WaveX {
namespace Sequencer {

// Upper bound on events returned by a single Process() call. Sized for the
// realistic worst case (every track's step boundary plus a couple of
// retrigs landing in the same 1 ms control tick) rather than the
// structural worst case (16 tracks x 9 hits = 144), which would require
// step intervals on the order of a control tick - not a musically
// reachable configuration. Events beyond this bound in one call are
// dropped (documented, not UB); callers needing more headroom can raise
// this constant.
//
// A kit step fires up to kPadCount (16) simultaneous hits, one per set pad, in
// ascending pad order, each admitted like any other hit. Retrigs repeat the
// whole set. When the 64-event bound is reached mid-step the remaining hits
// of that tick are dropped (higher pads first, then later Tracks), exactly as
// melodic lanes are; four Tracks firing all sixteen pads in one tick is the
// smallest configuration that reaches it. The queue is deliberately not
// grown: past this point the eight render lanes could not sound them anyway.
static constexpr size_t kMaxEventsPerTick = 64;

// The scheduler's tick -> frame mapping at one instant (roadmap 2.S S3). The
// sequencer context copies it into each prepared block, so the callback can
// place arp notes and gate ends for that block without reading the
// scheduler, which by then is preparing the next block. The scheduler's own
// conversion goes through this type, so both agree to the frame.
struct TickTimebase {
    double tick_anchor = 0;
    uint64_t frame_anchor = 0;
    double frames_per_tick = 250.0;

    double FramesPerTick() const { return frames_per_tick; }
    uint64_t FrameAtTick(double tick) const {
        double f = static_cast<double>(frame_anchor) + (tick - tick_anchor) * frames_per_tick;
        if (f <= 0.0)
            return 0;
        return static_cast<uint64_t>(f + 0.5);  // round to nearest frame
    }
};

class SequencerScheduler {
   public:
    void Init(uint32_t sample_rate, uint16_t block_size) {
        sample_rate_ = sample_rate > 0 ? sample_rate : 48000;
        block_size_ = block_size > 0 ? block_size : 48;
        RecomputeTempoConstants();
    }

    void SetTempo(float bpm) {
        const float next = bpm > 1.0f ? bpm : 1.0f;
        if (next == bpm_)
            return;
        // Preserve musical phase when tempo changes, including MIDI servo updates.
        tick_anchor_ = CurrentTick();
        frame_anchor_ = frame_counter_;
        bpm_ = next;
        RecomputeTempoConstants();
    }

    // Which Track rows play as kit pads (the rest play note lanes). Prepared
    // by the foreground with the Voice map and handed in by the callback; the
    // scheduler never looks at a Voice. A row that changes kind drops its
    // pending retrigs, which belong to the other representation.
    void SetDrumTracks(uint16_t mask) {
        const uint16_t changed = static_cast<uint16_t>(mask ^ drum_tracks_);
        drum_tracks_ = mask;
        for (uint8_t t = 0; t < kMaxTracks; ++t)
            if (changed & (1u << t))
                track_state_[t].pending_retrigs = 0;
    }
    uint16_t DrumTracks() const { return drum_tracks_; }

    float Tempo() const { return bpm_; }
    // Shared callback timebase; refreshed by Init and every actual tempo change.
    double FramesPerTick() const { return frames_per_tick_; }

    // Not owned; must stay valid (and, if playing, must only be mutated
    // under the caller's double-buffer discipline - see class comment)
    // for as long as this scheduler points at it. Passing nullptr stops
    // scheduling (Process() becomes a no-op) without needing a separate
    // Stop() call.
    // In-place editor commits retain the already-fired step's retriggers.
    // A Pattern replacement/launch keeps the default fresh scheduling state.
    void SetPattern(const Pattern* pattern, bool preserve_retriggers = false) {
        // The same Pattern again (a launch or song section the scheduler has
        // already switched to and fired step 0 of) keeps that step's ratchets.
        if (pattern == pattern_)
            preserve_retriggers = true;
        const uint8_t old_length = geometry_length_;
        const uint16_t old_interval = geometry_interval_;
        pattern_ = pattern;
        if (playing_ && pattern_ && pattern_->length != 0 &&
            (PatternLength() != old_length || StepIntervalTicks(pattern_->scale) != old_interval))
            RebaseGeometry(old_length, old_interval);
        AdoptGeometry();
        if (playing_ && pattern_) {
            for (uint8_t t = 0; t < kMaxTracks; ++t) {
                ClampAndRescheduleTrack(t, preserve_retriggers);
            }
        }
    }

    // In-place Track-only publication, after Process has completed a step.
    // Pattern identity, length, scale and swing must remain unchanged.
    void RefreshTracks(uint16_t tracks) {
        if (playing_ && pattern_)
            for (uint8_t t = 0; t < kMaxTracks; ++t)
                if (tracks & (1u << t))
                    ClampAndRescheduleTrack(t, true);
    }

    // Deterministic probability-gate sequence (sequencer.md §6: "golden
    // tests for... probability (seeded RNG)"). A seed of 0 is remapped to
    // a fixed nonzero value - xorshift's state must never be zero.
    void SetSeed(uint64_t seed) { seed_ = seed != 0 ? seed : 0x9E3779B97F4A7C15ULL; }

    // Resets phase/frame/step positions to zero and reseeds the RNG from
    // the last SetSeed() value. Pause/resume/song-position semantics
    // (MIDI CONTINUE/SPP) belong to the transport layer
    // (docs/features/midi-sync-tempo-follower.md §4), not this core. The
    // very first step of every track fires immediately (tick 0), matching
    // standard sequencer/drum-machine behavior: the downbeat sounds the
    // instant playback starts, it does not wait one full step interval.
    // Once per play (or via Seek): D2 rather than ITCM.
    WAVEX_CALLBACK_SRAM_CODE_NAMED("scheduler.Start")
    void Start() {
        ++run_epoch_;
        frame_counter_ = frame_anchor_ = 0;
        tick_anchor_ = pattern_origin_tick_ = 0;
        queued_pattern_ = nullptr;
        queued_stop_ = false;
        switched_pattern_ = false;
        rng_state_ = seed_;
        playing_ = true;
        playhead_step_ = 0;
        playhead_loop_ = 0;
        playhead_crossed_ = false;
        AdoptGeometry();
        for (uint8_t t = 0; t < kMaxTracks; ++t) {
            track_state_[t] = TrackState{};
            if (pattern_)
                RescheduleTrack(t, 0, 0);
        }
    }

    // Relocate without replaying prior notes/retriggers. The frame epoch restarts
    // at this control block, while musical position remains absolute.
    void Seek(double tick, double pattern_origin = 0) {
        Start();
        tick_anchor_ = std::max(0.0, tick);
        pattern_origin_tick_ = pattern_origin;
        // Preserve Start's first-downbeat clamp for negative microtiming.
        if (!pattern_ || (tick_anchor_ == 0 && pattern_origin == 0))
            return;
        const auto interval = StepIntervalTicks(pattern_->scale);
        const uint64_t grid =
            static_cast<uint64_t>(std::max(0.0, tick_anchor_ - pattern_origin) / interval);
        playhead_step_ = static_cast<uint8_t>(grid % PatternLength());
        playhead_loop_ = static_cast<uint32_t>(grid / PatternLength());
        // Swing can put this step's boundary after the seek point.
        playhead_crossed_ = StepBoundaryTicks(playhead_step_, playhead_loop_) < tick_anchor_;
        for (uint8_t t = 0; t < kMaxTracks; ++t) {
            auto step = playhead_step_;
            auto loop = playhead_loop_;
            // At most one pattern traversal; never replay elapsed steps.
            for (uint8_t n = 0; n < kMaxSteps; ++n) {
                if (ComputeTriggerTick(t, step, loop) >= tick_anchor_)
                    break;
                if (++step >= PatternLength()) {
                    step = 0;
                    ++loop;
                }
            }
            RescheduleTrack(t, step, loop);
        }
    }
    double PositionTicks() const { return CurrentTick(); }
    double BlockEndTick() const { return CurrentTick() + block_size_ / frames_per_tick_; }

    void Stop() {
        ++run_epoch_;
        playing_ = false;
        queued_pattern_ = nullptr;
        queued_stop_ = false;
    }

    // Immutable destination remains borrowed until switch or Stop/Start.
    // The launch boundary is the next full loop on the grid at acceptance;
    // subsequent step edits do not move that already-armed musical boundary.
    bool QueuePattern(const Pattern* pattern, uint8_t repeats = 1) {
        if (!playing_ || !pattern_ || !pattern || queued_pattern_ || !repeats)
            return false;
        const double length = PatternLength() * StepIntervalTicks(pattern_->scale);
        const double loop =
            std::floor(std::max(0.0, CurrentTick() - pattern_origin_tick_) / length) + repeats;
        queued_tick_ = pattern_origin_tick_ + loop * length;
        queued_pattern_ = pattern;
        return true;
    }
    bool QueueStop(uint8_t repeats = 1) {
        if (!QueuePattern(pattern_, repeats))
            return false;
        queued_stop_ = true;
        return true;
    }
    bool HasQueuedPattern() const { return queued_pattern_ != nullptr; }
    bool SwitchedPattern() const { return switched_pattern_; }
    uint64_t QueuedBoundaryFrame() const { return TickToFrame(queued_tick_); }

    bool IsPlaying() const { return playing_; }

    // Playhead position on the shared pattern grid: the step index most
    // recently crossed (i.e. currently sounding), and how many full pattern
    // loops have elapsed since Start(). All tracks advance in lockstep on the
    // shared grid (micro-offset/retrig shift frames within a step, not the
    // step index), so track 0's crossings define the global playhead. Meant
    // for coalesced UI feedback (SeqPlayheadMessage), not sample-accurate use.
    uint8_t PlayheadStep() const { return playhead_step_; }
    uint32_t PlayheadLoop() const { return playhead_loop_; }

    double PatternPositionTicks() const { return CurrentTick() - pattern_origin_tick_; }
    uint64_t FrameAtTick(double tick) const { return TickToFrame(tick); }
    TickTimebase Timebase() const { return {tick_anchor_, frame_anchor_, frames_per_tick_}; }
    uint32_t RunEpoch() const { return run_epoch_; }
    uint64_t CurrentFrame() const { return frame_counter_; }

    // True only after the most recent Process() crossed the shared pattern
    // grid. The transport uses this as its edit hand-off point: a replacement
    // Pattern becomes active AFTER the just-fired step, never while its data
    // is being scheduled.
    bool ProcessedStepBoundary() const { return processed_step_boundary_; }

    // The step `track` fires next, when that falls in the coming block.
    bool StepDueThisBlock(uint8_t track, uint8_t& step) const {
        if (!playing_ || !pattern_ || pattern_->length == 0 || track >= kMaxTracks)
            return false;
        const TrackState& ts = track_state_[track];
        if (queued_pattern_ && StepBoundaryTicks(ts.step_index, ts.loop_count) >= queued_tick_)
            return false;
        if (TickToFrame(ts.next_trigger_tick) >= frame_counter_ + block_size_)
            return false;
        step = ts.step_index;
        return true;
    }

    // Advances by exactly one control tick (one audio block). Appends any
    // triggers that fall within this tick to `out_events` (capacity
    // `max_events`), sorted by frame (ties broken by track index for
    // determinism), and returns the count written. No-op (returns 0)
    // if stopped or no pattern is set.
    WAVEX_ITCM_CODE_NAMED("scheduler.Process")
    size_t Process(TriggerEvent* out_events, size_t max_events) {
        processed_step_boundary_ = false;
        switched_pattern_ = false;
        if (!playing_ || !pattern_ || pattern_->length == 0)
            return 0;

        // The callback supplies the full bounded capacity. Every live slot is
        // assigned a complete MakeEvent value before sorting or consumption.
        if (max_events >= kMaxEventsPerTick)
            return ProcessEvents(out_events);
        return ProcessTruncated(out_events, max_events);
    }

   private:
    // Small callers still need the earliest events after sorting all admitted
    // candidates, not the first tracks traversed. Keep their staging off the
    // normal callback path, including the zero-capacity clock-only case.
    size_t ProcessTruncated(TriggerEvent* out_events, size_t max_events) {
        TriggerEvent local[kMaxEventsPerTick];
        const size_t count = ProcessEvents(local);
        const size_t n = std::min(count, max_events);
        for (size_t i = 0; i < n; ++i)
            out_events[i] = local[i];
        return n;
    }

    WAVEX_ITCM_CODE_NAMED("scheduler.ProcessEvents")
    size_t ProcessEvents(TriggerEvent* local) {
        const uint64_t block_start_frame = frame_counter_;
        const uint64_t block_end_frame = block_start_frame + block_size_;  // exclusive

        size_t local_count = 0;

        const auto boundary = queued_pattern_ ? TickToFrame(queued_tick_) : block_end_frame;
        if (queued_pattern_ && boundary < block_end_frame) {
            const auto split = std::max(block_start_frame, boundary);
            if (split > block_start_frame)
                AppendRange(local, local_count, block_start_frame, split);
            if (queued_stop_) {
                Stop();
            } else {
                pattern_ = queued_pattern_;
                queued_pattern_ = nullptr;
                pattern_origin_tick_ = queued_tick_;
                playhead_step_ = 0;
                playhead_loop_ = 0;
                playhead_crossed_ = false;
                AdoptGeometry();
                for (uint8_t t = 0; t < kMaxTracks; ++t)
                    RescheduleTrack(t, 0, 0);
                switched_pattern_ = true;
                AppendRange(local, local_count, split, block_end_frame);
            }
        } else
            AppendRange(local, local_count, block_start_frame, block_end_frame);

        const auto before = [](const TriggerEvent& a, const TriggerEvent& b) {
            if (a.frame != b.frame)
                return a.frame < b.frame;
            if (a.track != b.track)
                return a.track < b.track;
            if (a.lane != b.lane)
                return a.lane < b.lane;
            return a.note < b.note;  // pad hits of one step share frame, Track and lane
        };
        // Track traversal commonly produces strictly ordered events already.
        // Equal keys still use the original sort, preserving its tie ordering.
        for (size_t i = 1; i < local_count; ++i)
            if (!before(local[i - 1], local[i])) {
                std::sort(local, local + local_count, before);
                break;
            }

        frame_counter_ = block_end_frame;
        return local_count;
    }

    struct TrackState {
        uint8_t step_index = 0;
        uint32_t loop_count = 0;
        double next_trigger_tick = 0.0;
        uint8_t pending_retrigs = 0;
        double next_retrig_tick = 0.0;
        double retrig_rate_ticks = 0.0;
        double retrig_clip_tick = 0.0;
        uint16_t pending_retrig_pads = 0;
        uint8_t pending_retrig_velocity[kPadCount]{};
        uint8_t pending_retrig_step = 0;
    };

    // The playhead and the edit hand-off follow the nominal grid (scale and
    // swing, no micro offset), the same for every Track. They used to follow
    // Track 0's trigger, so its micro offset moved every Track's commits.
    WAVEX_ITCM_CODE_NAMED("scheduler.AdvancePlayhead")
    void AdvancePlayhead(uint64_t block_end_frame) {
        const uint8_t len = PatternLength();
        for (int guard = 0; guard < 8; ++guard) {
            uint8_t step = playhead_step_;
            uint32_t loop = playhead_loop_;
            if (playhead_crossed_ && ++step >= len) {
                step = 0;
                ++loop;
            }
            const double tick = StepBoundaryTicks(step, loop);
            if ((queued_pattern_ && tick >= queued_tick_) || TickToFrame(tick) >= block_end_frame)
                return;
            playhead_step_ = step;
            playhead_loop_ = loop;
            playhead_crossed_ = true;
            processed_step_boundary_ = true;
        }
    }

    WAVEX_ITCM_CODE_NAMED("scheduler.AppendRange")
    void AppendRange(TriggerEvent* local,
                     size_t& local_count,
                     uint64_t block_start_frame,
                     uint64_t block_end_frame) {
        AdvancePlayhead(block_end_frame);
        for (uint8_t t = 0; t < kMaxTracks; ++t) {
            TrackState& ts = track_state_[t];
            const TrackSteps& track = pattern_->tracks[t];

            // Bounded iteration guard: structurally a track could need
            // multiple boundary crossings in one tick (see class comment);
            // cap so a pathological config can never spin unbounded.
            for (int guard = 0; guard < 8; ++guard) {
                // Retrigs pending from a step already primary-fired.
                while (ts.pending_retrigs > 0) {
                    if (ts.next_retrig_tick >= ts.retrig_clip_tick) {
                        // Would land at or past the next step's own
                        // boundary - drop the rest rather than overlap it.
                        ts.pending_retrigs = 0;
                        break;
                    }
                    const uint64_t rframe = TickToFrame(ts.next_retrig_tick);
                    if (rframe >= block_end_frame)
                        break;  // not due yet this block; stays pending
                    if (track.enabled) {
                        const uint64_t frame =
                            ClampFrame(rframe, block_start_frame, block_end_frame);
                        for (uint8_t pad = 0; pad < kPadCount && local_count < kMaxEventsPerTick;
                             ++pad) {
                            if (!(ts.pending_retrig_pads & (1u << pad)))
                                continue;
                            local[local_count++] = MakeEvent(t,
                                                             ts.pending_retrig_step,
                                                             ts.pending_retrig_velocity[pad],
                                                             Protocol::VOICE_PAD_FIRST_NOTE + pad,
                                                             true,
                                                             nullptr,
                                                             0,
                                                             frame);
                        }
                    }
                    ts.next_retrig_tick += ts.retrig_rate_ticks;
                    --ts.pending_retrigs;
                }

                // A queued launch suppresses the old Pattern's anticipated
                // next-loop step zero even when its micro-offset is negative.
                if (queued_pattern_ &&
                    StepBoundaryTicks(ts.step_index, ts.loop_count) >= queued_tick_)
                    break;
                const uint64_t tframe = TickToFrame(ts.next_trigger_tick);
                if (tframe >= block_end_frame)
                    break;

                // Primary step boundary reached.
                const Step& step = track.steps[ts.step_index];
                const uint8_t len = PatternLength();
                uint8_t next_step = static_cast<uint8_t>(ts.step_index + 1);
                uint32_t next_loop = ts.loop_count;
                if (next_step >= len) {
                    next_step = 0;
                    ++next_loop;
                }
                const double upcoming_tick = ComputeTriggerTick(t, next_step, next_loop);

                bool scheduled_retrig = false;
                if (track.enabled && step.on) {
                    if (NextRandomPercent() < step.probability) {
                        if (!RowIsDrum(drum_tracks_, t)) {
                            for (uint8_t lane = 0;
                                 lane < kNoteLanes && local_count < kMaxEventsPerTick;
                                 ++lane) {
                                const auto& n = step.notes[lane];
                                if (!n.velocity)
                                    continue;
                                auto& e = local[local_count++];
                                e = MakeEvent(
                                    t,
                                    ts.step_index,
                                    n.velocity,
                                    n.note,
                                    false,
                                    step.param_locks,
                                    CountLocks(step),
                                    ClampFrame(tframe, block_start_frame, block_end_frame));
                                e.tick = ts.next_trigger_tick;
                                e.gate_ticks = n.gate_ticks;
                                if (n.gate_ticks)
                                    e.gate_span = static_cast<float>(
                                        SwungGateSpan(ts.step_index, n.gate_ticks));
                                e.lane = lane;
                            }
                        } else {
                            // Kit step: every set pad fires at once at its own
                            // velocity; probability, micro offset and retrig
                            // apply to the whole step.
                            const uint64_t frame =
                                ClampFrame(tframe, block_start_frame, block_end_frame);
                            const uint8_t locks = CountLocks(step);
                            uint16_t fired = 0;
                            for (uint8_t pad = 0; pad < kPadCount; ++pad) {
                                const uint8_t velocity = step.PadVelocity(pad);
                                if (!step.PadOn(pad) || !velocity)
                                    continue;
                                fired |= static_cast<uint16_t>(1u << pad);
                                if (local_count < kMaxEventsPerTick)
                                    local[local_count++] =
                                        MakeEvent(t,
                                                  ts.step_index,
                                                  velocity,
                                                  Protocol::VOICE_PAD_FIRST_NOTE + pad,
                                                  false,
                                                  step.param_locks,
                                                  locks,
                                                  frame);
                            }
                            if (fired && step.retrig_count > 0 && step.retrig_rate_ticks > 0) {
                                const double rate = static_cast<double>(step.retrig_rate_ticks);
                                const double first_retrig = ts.next_trigger_tick + rate;
                                // Only schedule if at least the first retrig
                                // fits before the next step's own boundary - a
                                // rate wider than the step's duration means
                                // nothing would ever fire anyway.
                                if (first_retrig < upcoming_tick) {
                                    ts.pending_retrigs = step.retrig_count;
                                    ts.retrig_rate_ticks = rate;
                                    ts.next_retrig_tick = first_retrig;
                                    ts.retrig_clip_tick = upcoming_tick;
                                    ts.pending_retrig_pads = fired;
                                    for (uint8_t pad = 0; pad < kPadCount; ++pad)
                                        ts.pending_retrig_velocity[pad] = step.PadVelocity(pad);
                                    ts.pending_retrig_step = ts.step_index;
                                    scheduled_retrig = true;
                                }
                            }
                        }
                    }
                }
                // Any retrig state left over from a previous step (already
                // clipped, never fully drained) must not survive into this
                // step's slot - clear it unless we just scheduled fresh ones.
                if (!scheduled_retrig)
                    ts.pending_retrigs = 0;

                ts.step_index = next_step;
                ts.loop_count = next_loop;
                ts.next_trigger_tick = upcoming_tick;
            }
        }
    }
    double CurrentTick() const {
        return tick_anchor_ +
               static_cast<double>(frame_counter_ - frame_anchor_) / frames_per_tick_;
    }

    uint8_t PatternLength() const {
        if (!pattern_)
            return 1;
        uint8_t len = pattern_->length;
        if (len == 0)
            return 1;
        if (len > kMaxSteps)
            return kMaxSteps;
        return len;
    }

    void RecomputeTempoConstants() {
        // frames = tick * frames_per_tick. For "nice" bpm/sample-rate pairs
        // (e.g. 120 BPM @ 48 kHz => 250.0 exactly) this is an exact double,
        // and even when it isn't, computing it once here and reusing it in
        // a single multiply per candidate event (rather than a per-block
        // accumulation) is what keeps TickToFrame() drift-free - see the
        // class comment.
        frames_per_tick_ = 60.0 * static_cast<double>(sample_rate_) /
                           (static_cast<double>(kInternalPpqn) * static_cast<double>(bpm_));
    }

    uint64_t TickToFrame(double tick) const { return Timebase().FrameAtTick(tick); }

    static uint64_t ClampFrame(uint64_t frame, uint64_t block_start, uint64_t block_end) {
        if (frame < block_start)
            return block_start;
        if (frame >= block_end)
            return block_end - 1;
        return frame;
    }

    // Swing offset (ticks) for a step index, shared across all tracks
    // (swing is pattern-level). Even-indexed steps ("on the beat") are
    // never delayed; odd-indexed steps ("the off-beat") are delayed by a
    // fraction of the step interval proportional to how far `swing` is
    // above 50 (straight). Returned as a double (not truncated to an
    // integer tick count) - the delay is frequently a fractional number of
    // internal ticks (e.g. 24 * 0.32 = 7.68) and truncating it away was an
    // earlier bug in this class (lost ~15% of the intended swing amount).
    double SwingOffsetTicks(uint8_t step_index, uint16_t step_interval_ticks) const {
        if (!pattern_ || (step_index % 2) == 0)
            return 0.0;
        double frac = (static_cast<double>(pattern_->swing) - 50.0) / 50.0;  // 0..0.5 over 50..75
        return static_cast<double>(step_interval_ticks) * frac;
    }

    // Absolute internal-tick position of `step_index`'s pattern-level
    // boundary (scale + swing; shared across tracks), for the given loop
    // iteration. Computed fresh from the (step_index, loop_count) integer
    // inputs every time - never accumulated - so it carries no drift.
    double StepBoundaryTicks(uint8_t step_index, uint32_t loop_count) const {
        const uint16_t interval = StepIntervalTicks(pattern_->scale);
        const double pattern_length_ticks = static_cast<double>(PatternLength()) * interval;
        const double base = static_cast<double>(loop_count) * pattern_length_ticks +
                            static_cast<double>(step_index) * interval;
        return pattern_origin_tick_ + base + SwingOffsetTicks(step_index, interval);
    }

    // Gate ends follow swing: an end a fraction f into an unswung step sits the
    // same fraction into that step's swung span, so a full-step gate ends
    // exactly on the next swung step. Measured from the step's swung boundary,
    // so micro offset moves start and end together.
    double SwungGateSpan(uint8_t step_index, uint16_t gate_ticks) const {
        // Boundary of step s counted from the start of this loop. Only steps
        // odd within the Pattern are delayed, so one delay value covers all.
        const double interval = StepIntervalTicks(pattern_->scale);
        const double delay = SwingOffsetTicks(1, StepIntervalTicks(pattern_->scale));
        const uint8_t len = PatternLength();
        const auto boundary = [&](uint32_t s) {
            return s * interval + ((s % len) & 1u ? delay : 0.0);
        };
        const double end = step_index + gate_ticks / interval;
        const auto whole = static_cast<uint32_t>(end);
        const double a = boundary(whole);
        return a + (end - whole) * (boundary(whole + 1) - a) - boundary(step_index);
    }

    // Adds the per-(track,step) micro-timing offset on top of the shared
    // scale+swing boundary.
    WAVEX_ITCM_CODE_NAMED("scheduler.ComputeTriggerTick")
    double ComputeTriggerTick(uint8_t track_index, uint8_t step_index, uint32_t loop_count) const {
        double boundary = StepBoundaryTicks(step_index, loop_count);
        const Step& step = pattern_->tracks[track_index].steps[step_index];
        // Clamped here too: a loaded Pattern or a later scale change can leave
        // a stored offset wider than the current step.
        return boundary + static_cast<double>(ClampMicroOffset(step.micro_offset,
                                                               StepIntervalTicks(pattern_->scale)));
    }

    void AdoptGeometry() {
        geometry_length_ = PatternLength();
        geometry_interval_ = pattern_ ? StepIntervalTicks(pattern_->scale) : 0;
    }

    // A length or scale edit while playing. Step boundaries are computed as
    // origin + loop * length + step * interval, so keeping (step, loop) under a
    // new geometry would move every boundary: a shorter pattern replayed a
    // burst of "elapsed" steps, a longer one went silent for whole loops. Keep
    // the playhead's step at the musical time it fired, keep the loop count
    // (Song repeats read it) and move the origin instead. Tracks keep their
    // step offset from the playhead (micro-timing can put one a step ahead or
    // behind). A playhead past the new end wraps to step % length, the step
    // the live-lock recorder already reports for that position.
    void RebaseGeometry(uint8_t old_length, uint16_t old_interval) {
        const uint8_t length = PatternLength();
        const uint16_t interval = StepIntervalTicks(pattern_->scale);
        if (old_length == 0 || old_interval == 0)
            return;
        const int64_t old_playhead =
            static_cast<int64_t>(playhead_loop_) * old_length + playhead_step_;
        const double fired_tick =
            pattern_origin_tick_ + static_cast<double>(old_playhead) * old_interval;
        if (playhead_step_ >= length)
            playhead_step_ = static_cast<uint8_t>(playhead_step_ % length);
        const int64_t playhead = static_cast<int64_t>(playhead_loop_) * length + playhead_step_;
        pattern_origin_tick_ = fired_tick - static_cast<double>(playhead) * interval;
        for (uint8_t t = 0; t < kMaxTracks; ++t) {
            TrackState& ts = track_state_[t];
            const int64_t offset =
                static_cast<int64_t>(ts.loop_count) * old_length + ts.step_index - old_playhead;
            int64_t next = playhead + offset;
            if (next < 0)
                next = 0;
            ts.step_index = static_cast<uint8_t>(next % length);
            ts.loop_count = static_cast<uint32_t>(next / length);
        }
    }

    void RescheduleTrack(uint8_t track_index, uint8_t step_index, uint32_t loop_count) {
        TrackState& ts = track_state_[track_index];
        ts.step_index = step_index;
        ts.loop_count = loop_count;
        ts.next_trigger_tick = ComputeTriggerTick(track_index, step_index, loop_count);
        ts.pending_retrigs = 0;
    }

    // Used by SetPattern() when a new pattern is swapped in mid-playback:
    // clamps the track's current step index into the new pattern's length
    // and recomputes its next boundary, preserving loop position
    // best-effort. See sequencer.md §4 for the intended discipline
    // (swaps happen at step boundaries in practice); this is a defensive
    // fallback, not a precision guarantee across an in-flight swap.
    void ClampAndRescheduleTrack(uint8_t track_index, bool preserve_retriggers) {
        TrackState& ts = track_state_[track_index];
        const uint8_t len = PatternLength();
        if (ts.step_index >= len)
            ts.step_index = 0;
        ts.next_trigger_tick = ComputeTriggerTick(track_index, ts.step_index, ts.loop_count);
        const auto& track = pattern_->tracks[track_index];
        if (!preserve_retriggers || !track.enabled || !RowIsDrum(drum_tracks_, track_index) ||
            ts.pending_retrig_step >= len)
            ts.pending_retrigs = 0;
        else
            ts.retrig_clip_tick = std::min(ts.retrig_clip_tick, ts.next_trigger_tick);
    }

    static uint8_t CountLocks(const Step& step) {
        uint8_t n = 0;
        for (const auto& lock: step.param_locks) {
            if (lock.param_id != 0)
                ++n;
            else
                break;
        }
        return n;
    }

    static TriggerEvent MakeEvent(uint8_t track,
                                  uint8_t step,
                                  uint8_t velocity,
                                  uint8_t note,
                                  bool is_retrig,
                                  const ParamLock* locks,
                                  uint8_t lock_count,
                                  uint64_t frame) {
        TriggerEvent ev;
        ev.track = track;
        ev.step = step;
        ev.velocity = velocity;
        ev.note = note;
        ev.is_retrig = is_retrig;
        ev.frame = frame;
        ev.param_lock_count = lock_count;
        for (uint8_t i = 0; i < lock_count && i < kMaxParamLocks; ++i)
            ev.param_locks[i] = locks[i];
        return ev;
    }

    // xorshift64* - fast, deterministic, and reproducible across runs
    // given the same seed (sequencer.md §6 golden-test requirement).
    uint8_t NextRandomPercent() {
        rng_state_ ^= rng_state_ >> 12;
        rng_state_ ^= rng_state_ << 25;
        rng_state_ ^= rng_state_ >> 27;
        uint64_t result = rng_state_ * 0x2545F4914F6CDD1DULL;
        // Scale 32 uniform bits into 100 buckets in fixed work. Modulo on an
        // eight-bit value overweighted 0..55 (50% actually fired 58.6%).
        return static_cast<uint8_t>(((result >> 32) * 100u) >> 32);
    }

    uint32_t run_epoch_ = 0;
    uint16_t drum_tracks_ = 0;
    const Pattern* pattern_ = nullptr;
    const Pattern* queued_pattern_ = nullptr;
    bool queued_stop_ = false;
    double queued_tick_ = 0, pattern_origin_tick_ = 0, tick_anchor_ = 0;
    uint64_t frame_anchor_ = 0;
    bool switched_pattern_ = false;
    uint32_t sample_rate_ = 48000;
    uint16_t block_size_ = 48;
    float bpm_ = 120.0f;
    double frames_per_tick_ = 250.0;
    uint64_t frame_counter_ = 0;
    bool processed_step_boundary_ = false;
    bool playhead_crossed_ = false;  // playhead_step_'s own boundary has passed
    bool playing_ = false;
    uint64_t seed_ = 0x9E3779B97F4A7C15ULL;
    uint64_t rng_state_ = 0x9E3779B97F4A7C15ULL;
    uint8_t playhead_step_ = 0;
    uint32_t playhead_loop_ = 0;
    // Geometry the current track schedules were computed with.
    uint8_t geometry_length_ = 0;
    uint16_t geometry_interval_ = 0;
    TrackState track_state_[kMaxTracks];
};

}  // namespace Sequencer
}  // namespace WaveX
