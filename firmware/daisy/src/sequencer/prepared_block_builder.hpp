#pragma once

// Fills one prepared block from the transport (roadmap 2.S S3;
// docs/features/sequencer-context.md §3). This is the part of the former
// callback sequencer drain that decides what plays and when, after the
// command drain: the mixer-recall decision, Stop/seek/Pattern-change cleanup,
// the mute mask, the scheduler tick and Pattern exchange, and the conversion
// of scheduler events into block-relative triggers. The callback applies the
// result (audio_engine.cpp). HAL-free, so the host differential test drives
// it against the legacy derivation.
//
// Context-owned. Not thread-safe; one instance per transport.

#include "sequencer/sequencer_context.hpp"
#include <cstddef>
#include <cstdint>

namespace WaveX {
namespace Sequencer {

class PreparedBlockBuilder {
   public:
    // `slot` may be nullptr for a block skipped while catching up: the
    // sequencer still advances, its triggers are dropped, and its cleanup and
    // mixer recall carry into the next published block at offset 0.
    //
    // `exchange(bool no_events)` runs the Pattern exchange after the tick and
    // returns true when a validated replacement discards the block's
    // old-Pattern triggers. `recall_due()` runs the mixer-recall decision
    // before the tick (MixerControlHandoff::DecideRecall).
    template <typename Transport, typename Exchange, typename RecallDue>
    void Build(Transport& transport,
               PreparedBlock* slot,
               uint16_t block_size,
               Exchange&& exchange,
               RecallDue&& recall_due) {
        auto& scheduler = transport.scheduler();
        PreparedBlockHeader header{};
        if (slot)
            header.start_frame = slot->header.start_frame;
        controls_ = 0;
        PreparedControl* const controls = slot ? slot->controls : nullptr;

        // Carried from skipped blocks: everything that must not be lost.
        if (carry_cut_)
            AddCut(controls, 0xffff, 0, carry_holds_only_);
        if (carry_recall_)
            AddControl(controls, PreparedControl{0, PreparedControlType::MixerRecall, 0, 0, 0, 0});
        if (slot)
            carry_cut_ = carry_recall_ = false;

        if (recall_due()) {
            if (slot)
                AddControl(controls,
                           PreparedControl{0, PreparedControlType::MixerRecall, 0, 0, 0, 0});
            else
                carry_recall_ = true;
        }

        const uint64_t block_start_frame = scheduler.CurrentFrame();
        header.sequencer_frame = block_start_frame;
        const uint32_t current_run = scheduler.RunEpoch();
        const bool run_changed = run_epoch_ != current_run || !transport.IsPlaying();
        if (run_changed || pattern_epoch_ != transport.PatternEpoch()) {
            // Stop, seek, restart and song end cut every sequenced voice; a
            // Pattern change ends only holds, and gated voices ring to their
            // own end.
            Cut(controls, 0, !run_changed);
            run_epoch_ = current_run;
            pattern_epoch_ = transport.PatternEpoch();
        }
        uint16_t muted = 0;
        const auto& playing_pattern = transport.PlaybackPattern();
        const uint16_t drum_rows = transport.DrumTracks();
        for (uint8_t t = 0; t < kMaxTracks; ++t)
            if (!playing_pattern.tracks[t].enabled || RowIsDrum(drum_rows, t))
                muted |= static_cast<uint16_t>(1u << t);
        header.mute_mask = muted;

        // Inputs heard in this block record against its starting position.
        const auto clock = transport.CaptureRecordClock();
        header.record_ticks = clock.pattern_ticks;
        header.record_epoch = clock.run_epoch;
        header.record_playing = clock.playing ? 1 : 0;

        header.start_tick = scheduler.PositionTicks();
        header.arp_epoch = current_run;
        const uint64_t boundary_frame =
            scheduler.HasQueuedPattern() ? scheduler.QueuedBoundaryFrame() : block_start_frame;
        uint16_t cleanup_offset = UINT16_MAX;
        bool cleanup_holds_only = false;
        size_t event_count = transport.Tick(events_, kMaxEventsPerTick);
        if (exchange(event_count == 0))
            event_count = 0;  // a validated replacement discards the old Pattern's triggers
        if (pattern_epoch_ != transport.PatternEpoch() || run_epoch_ != scheduler.RunEpoch()) {
            cleanup_offset =
                static_cast<uint16_t>(boundary_frame > block_start_frame &&
                                              boundary_frame < block_start_frame + block_size
                                          ? boundary_frame - block_start_frame
                                          : 0);
            cleanup_holds_only = run_epoch_ == scheduler.RunEpoch();
            Cut(controls, cleanup_offset, cleanup_holds_only);
            pattern_epoch_ = transport.PatternEpoch();
            run_epoch_ = scheduler.RunEpoch();
        }

        header.timebase = scheduler.Timebase();
        header.tempo = scheduler.Tempo();
        header.run_epoch = scheduler.RunEpoch();
        header.pattern_epoch = transport.PatternEpoch();
        header.playing = transport.IsPlaying() ? 1 : 0;
        header.fired = event_count != 0 ? 1 : 0;
        if (!slot)
            return;

        uint16_t triggers = 0;
        for (size_t i = 0; i < event_count; ++i) {
            const TriggerEvent& event = events_[i];
            if (event.frame < block_start_frame || event.frame - block_start_frame >= block_size)
                continue;
            auto& trigger = slot->triggers[triggers++];
            const auto offset = static_cast<uint16_t>(event.frame - block_start_frame);
            trigger.offset = offset;
            trigger.handle = kNoHandle;
            trigger.track = event.track;
            trigger.note = event.note;
            trigger.velocity = event.velocity;
            trigger.lane = event.lane;
            trigger.flags = event.is_retrig ? PreparedTrigger::kRetrig : 0;
            trigger.lock_count = event.param_lock_count;
            for (uint8_t l = 0; l < event.param_lock_count && l < kMaxParamLocks; ++l)
                trigger.locks[l] = event.param_locks[l];
            trigger.release_offset = cleanup_offset != UINT16_MAX && offset < cleanup_offset &&
                                             (!cleanup_holds_only || !event.gate_ticks)
                                         ? static_cast<uint16_t>(cleanup_offset - offset)
                                         : UINT16_MAX;
            // The expression the callback used, so the tick is bit-identical.
            trigger.gate_tick =
                event.gate_ticks
                    ? event.tick + (event.gate_span > 0 ? event.gate_span : event.gate_ticks)
                    : 0;
        }
        header.trigger_count = triggers;
        header.control_count = controls_;
        slot->header = header;
    }

    // The run and Pattern epochs the last block was cleaned up against.
    void Reset() {
        run_epoch_ = pattern_epoch_ = 0;
        carry_cut_ = carry_recall_ = false;
        carry_holds_only_ = true;
    }

   private:
    void Cut(PreparedControl* controls, uint16_t offset, bool holds_only) {
        if (controls) {
            AddCut(controls, 0xffff, offset, holds_only);
            return;
        }
        // A skipped block's cut lands at the next block's start; it is only
        // holds-only if every carried cut was.
        carry_holds_only_ = carry_cut_ ? carry_holds_only_ && holds_only : holds_only;
        carry_cut_ = true;
    }
    void AddCut(PreparedControl* controls, uint16_t tracks, uint16_t offset, bool holds_only) {
        AddControl(controls,
                   PreparedControl{offset,
                                   PreparedControlType::Cut,
                                   static_cast<uint8_t>(holds_only ? 1 : 0),
                                   tracks,
                                   0,
                                   0});
    }
    void AddControl(PreparedControl* controls, const PreparedControl& control) {
        if (controls && controls_ < kPreparedControls)
            controls[controls_++] = control;
    }

    static_assert(kPreparedTriggers >= kMaxEventsPerTick,
                  "every scheduler trigger of a block fits its prepared block");

    TriggerEvent events_[kMaxEventsPerTick];
    uint16_t controls_ = 0;
    uint32_t run_epoch_ = 0;
    uint32_t pattern_epoch_ = 0;
    bool carry_cut_ = false;
    bool carry_holds_only_ = true;
    bool carry_recall_ = false;
};

}  // namespace Sequencer
}  // namespace WaveX
