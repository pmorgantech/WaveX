#pragma once

// Sequencer context (roadmap 2.S; docs/features/sequencer-context.md).
//
// A PendSV handler below the audio interrupt prepares each audio block's
// sequencer operations one block ahead; the callback applies them. This header
// holds the parts that need no HAL, so the host tests drive them directly:
//
//   PreparedBlockRing  context -> callback, two slots (sequencer-context §3)
//   FeedbackQueue      callback -> context (§5)
//   SequencerContext   block bookkeeping and the §8 counters
//
// S2 added the skeleton. S3 fills each block through Run's prepare step: the
// transport, Patterns, cleanup and mixer-recall timing, with the callback
// running the context synchronously after its block. S4 adds the arp and
// recorder feedback; S5 moves Run to PendSV.
//
// Concurrency: single core. The callback (audio DMA interrupt) preempts the
// context (PendSV); the main loop is preempted by both. Every index and
// counter has exactly one writer; readers use acquire loads. No locks and no
// interrupt masking.

#include "sequencer/pattern_data.hpp"
#include "sequencer/sequencer_scheduler.hpp"
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace WaveX {
namespace Sequencer {

// ---------------------------------------------------------------------------
// Prepared block (sequencer-context §3).

// Handles name sequenced notes that need a later Release: one per melodic
// lane plus one arp note per Track (§4).
constexpr uint16_t kNoHandle = 0xffff;
constexpr size_t kContextHandles = kMaxTracks * kNoteLanes + kMaxTracks;

// Triggers per block: the scheduler's per-tick bound plus one arp note per
// Track. Controls per block: one Release per handle, one End lane per lane,
// plus Cut and Mixer recall.
constexpr size_t kPreparedTriggers = 64 + kMaxTracks;
constexpr size_t kPreparedControls = kContextHandles + kMaxTracks * kNoteLanes + 4;

struct PreparedTrigger {
    static constexpr uint8_t kArp = 1u << 0;
    static constexpr uint8_t kRetrig = 1u << 1;

    // Gate end on the scheduler's tick axis; 0 holds (or a kit hit). The
    // callback converts it with the header's timebase in the block it falls
    // in, so a tempo change before then still moves it.
    double gate_tick = 0;
    uint16_t offset = 0;  // frame within the block
    uint16_t handle = kNoHandle;
    // A Stop, seek or Pattern change later in this block ends this note at
    // that frame, given relative to the note; UINT16_MAX: none.
    uint16_t release_offset = UINT16_MAX;
    uint8_t track = 0;
    uint8_t note = 60;
    uint8_t velocity = 0;
    uint8_t lane = 0xff;  // 0xff: kit pad hit
    uint8_t flags = 0;
    uint8_t lock_count = 0;
    ParamLock locks[kMaxParamLocks];
};

enum class PreparedControlType : uint8_t {
    Release,      // value = handle (S4: arp notes)
    EndLane,      // track, lane (unused: each lane trigger ends its own lane)
    Cut,          // value = Track mask; flags bit 0 = holds only
    MixerRecall,  // no fields
};

// Cut and MixerRecall apply at the block's start, before anything renders:
// a Cut's offset is the frame its voices release at, as EndSequence takes
// it. Release and EndLane apply when rendering reaches their offset, before
// the triggers at that offset.
struct PreparedControl {
    uint16_t offset = 0;
    PreparedControlType type = PreparedControlType::Release;
    uint8_t flags = 0;
    uint16_t value = 0;
    uint8_t track = 0;
    uint8_t lane = 0;
};

struct PreparedBlockHeader {
    uint64_t start_frame = 0;      // absolute audio frame of the block's first sample
    uint64_t sequencer_frame = 0;  // the scheduler's frame for the same sample
    TickTimebase timebase;         // after the tick: gate ends and arp notes
    double start_tick = 0;         // scheduler position at the block's start
    double record_ticks = 0;       // RecordClock for inputs heard in this block
    uint32_t run_epoch = 0;        // after the tick
    uint32_t pattern_epoch = 0;
    uint32_t arp_epoch = 0;  // run epoch before the tick, as the arp restarts on it
    uint32_t record_epoch = 0;
    float tempo = 0.0f;
    uint16_t mute_mask = 0;  // disabled and kit rows: their lane notes end
    uint16_t trigger_count = 0;
    uint16_t control_count = 0;
    uint8_t playing = 0;
    uint8_t record_playing = 0;
    uint8_t fired = 0;  // the scheduler produced events (global LFO retrigger)
};

struct PreparedBlock {
    PreparedBlockHeader header;
    PreparedTrigger triggers[kPreparedTriggers];
    PreparedControl controls[kPreparedControls];
};

static_assert(std::is_trivially_copyable<PreparedBlock>::value,
              "prepared blocks cross the interrupt boundary in place");
static_assert(sizeof(PreparedTrigger) <= 40, "the trigger record is sized in §3");
static_assert(sizeof(PreparedControl) == 8, "control records stay compact");

// Single producer (context), single consumer (callback). The producer fills
// a slot in place and publishes it whole; the consumer reads the oldest slot
// in place and releases it. A slot is never visible half-written.
template <uint32_t Slots>
class PreparedBlockRing {
   public:
    static_assert(Slots >= 2, "one slot being written while one is read");

    void Init() {
        __atomic_store_n(&write_, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&read_, 0u, __ATOMIC_RELAXED);
    }

    // Context: the next free slot, or nullptr if the callback holds them all.
    PreparedBlock* BeginWrite() {
        const uint32_t write = __atomic_load_n(&write_, __ATOMIC_RELAXED);
        const uint32_t read = __atomic_load_n(&read_, __ATOMIC_ACQUIRE);
        return write - read >= Slots ? nullptr : &slots_[write % Slots];
    }
    void Publish() {
        __atomic_store_n(
            &write_, __atomic_load_n(&write_, __ATOMIC_RELAXED) + 1u, __ATOMIC_RELEASE);
    }

    // Callback: the oldest published slot, or nullptr.
    const PreparedBlock* Front() const {
        const uint32_t read = __atomic_load_n(&read_, __ATOMIC_RELAXED);
        const uint32_t write = __atomic_load_n(&write_, __ATOMIC_ACQUIRE);
        return read == write ? nullptr : &slots_[read % Slots];
    }
    void Pop() {
        __atomic_store_n(&read_, __atomic_load_n(&read_, __ATOMIC_RELAXED) + 1u, __ATOMIC_RELEASE);
    }

    uint32_t Pending() const {
        return __atomic_load_n(&write_, __ATOMIC_ACQUIRE) -
               __atomic_load_n(&read_, __ATOMIC_ACQUIRE);
    }

   private:
    PreparedBlock slots_[Slots];
    uint32_t write_ = 0;
    uint32_t read_ = 0;
};

// ---------------------------------------------------------------------------
// Feedback (sequencer-context §5).

enum class FeedbackType : uint8_t {
    LiveInput,         // id = serial, source, note, value = velocity, tracks
    OverflowReleased,  // id = serial, source, note
    Admission,         // id = handle, value = 1 if admitted
    TracksStopped,     // tracks
};

struct FeedbackEntry {
    uint32_t frame = 0;  // low 32 bits of the absolute frame it happened at
    uint32_t id = 0;
    uint16_t tracks = 0;
    FeedbackType type = FeedbackType::LiveInput;
    uint8_t source = 0;
    uint8_t note = 0;
    uint8_t value = 0;
};
static_assert(sizeof(FeedbackEntry) == 16, "feedback entries stay compact");

// Two blocks of the worst case: the live-note drain (64), as many overflow
// releases, one admission result per arp note and one Tracks-stopped entry.
constexpr uint32_t kFeedbackCapacity = 2 * (64 + 64 + kMaxTracks + 1);

// Single producer (callback), single consumer (context). The producer keeps
// its own high-water and overflow counts; a full queue drops the new entry,
// which can only cost a recorded note, never audio.
template <uint32_t Capacity>
class FeedbackQueue {
   public:
    void Init() {
        __atomic_store_n(&write_, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&read_, 0u, __ATOMIC_RELAXED);
        high_water_ = 0;
        overflows_ = 0;
    }

    bool Push(const FeedbackEntry& entry) {
        const uint32_t write = __atomic_load_n(&write_, __ATOMIC_RELAXED);
        const uint32_t read = __atomic_load_n(&read_, __ATOMIC_ACQUIRE);
        const uint32_t used = write - read;
        if (used >= Capacity) {
            __atomic_store_n(&overflows_, overflows_ + 1u, __ATOMIC_RELAXED);
            return false;
        }
        entries_[write % Capacity] = entry;
        __atomic_store_n(&write_, write + 1u, __ATOMIC_RELEASE);
        if (used + 1u > high_water_)
            __atomic_store_n(&high_water_, used + 1u, __ATOMIC_RELAXED);
        return true;
    }

    bool Pop(FeedbackEntry& entry) {
        const uint32_t read = __atomic_load_n(&read_, __ATOMIC_RELAXED);
        const uint32_t write = __atomic_load_n(&write_, __ATOMIC_ACQUIRE);
        if (read == write)
            return false;
        entry = entries_[read % Capacity];
        __atomic_store_n(&read_, read + 1u, __ATOMIC_RELEASE);
        return true;
    }

    // Producer-owned; the main loop reads them.
    uint32_t HighWater() const { return __atomic_load_n(&high_water_, __ATOMIC_RELAXED); }
    uint32_t Overflows() const { return __atomic_load_n(&overflows_, __ATOMIC_RELAXED); }
    void ResetCounters() {
        __atomic_store_n(&high_water_, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&overflows_, 0u, __ATOMIC_RELAXED);
    }

   private:
    FeedbackEntry entries_[Capacity];
    uint32_t write_ = 0;
    uint32_t read_ = 0;
    uint32_t high_water_ = 0;
    uint32_t overflows_ = 0;
};

// ---------------------------------------------------------------------------
// Context bookkeeping and counters (sequencer-context §2, §8, §9).

struct ContextCounters {
    uint32_t runs = 0;             // context runs (PendSV entries)
    uint32_t run_cycles_last = 0;  // context cycles, callback time excluded
    uint32_t run_cycles_max = 0;
    uint32_t period_cycles_max = 0;  // callback + context in one period
    uint32_t period_runs_max = 0;    // context runs in one period
    uint32_t published = 0;          // blocks the context prepared
    uint32_t consumed = 0;           // blocks the callback applied on time
    uint32_t late = 0;               // blocks rendered with no prepared block
    uint32_t skipped = 0;            // blocks dropped while catching up
    uint32_t feedback_high_water = 0;
    uint32_t feedback_overflows = 0;
};

// Lookahead L = 1 block: after the callback renders block R, the context
// prepares the block starting at R + B. Block indices are the callback's
// block count; frames are index × block size.
class SequencerContext {
   public:
    using Ring = PreparedBlockRing<2>;
    using Feedback = FeedbackQueue<kFeedbackCapacity>;

    // Main loop, before audio starts. Storage may be raw (NOLOAD).
    void Init(uint16_t block_size) {
        block_size_ = block_size;
        ring_.Init();
        feedback_.Init();
        __atomic_store_n(&rendered_block_, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&rendering_, false, __ATOMIC_RELAXED);
        callback_cycles_total_ = 0;
        context_cycles_period_ = 0;
        period_runs_ = 0;
        last_callback_cycles_ = 0;
        next_block_ = 0;
        context_started_ = false;
        received_ = false;
        reset_request_ = 0;
        callback_reset_seen_ = 0;
        context_reset_seen_ = 0;
        cb_ = {};
        ctx_ = {};
    }

    // --- Callback ----------------------------------------------------------

    // At block start. Returns the prepared block for `block`, or nullptr if it
    // has not arrived (counted late once the first block has). Older slots are
    // released: one block old means it was late and its operations would
    // apply at offset 0 of this block (§9); older ones are skipped. The
    // returned block stays valid until BlockEnd.
    const PreparedBlock* BlockStart(uint32_t block) {
        ResetCallbackCountersIfRequested();
        // The period that began at the previous BlockStart is complete.
        if (__atomic_load_n(&rendering_, __ATOMIC_RELAXED)) {
            const uint32_t context =
                __atomic_exchange_n(&context_cycles_period_, 0u, __ATOMIC_RELAXED);
            const uint32_t period = last_callback_cycles_ + context;
            if (period > cb_.period_cycles_max)
                cb_.period_cycles_max = period;
            const uint32_t runs = __atomic_exchange_n(&period_runs_, 0u, __ATOMIC_RELAXED);
            if (runs > cb_.period_runs_max)
                cb_.period_runs_max = runs;
        }
        __atomic_store_n(&rendering_, true, __ATOMIC_RELAXED);

        const uint64_t frame = Frame(block);
        current_ = nullptr;
        while (const PreparedBlock* front = ring_.Front()) {
            const uint64_t start = front->header.start_frame;
            if (start == frame) {
                current_ = front;
                break;
            }
            if (start > frame)
                break;  // cannot happen with L = 1; leave it for its block
            // S5 applies a one-block-late slot's operations here, at offset 0;
            // the synchronous S3 context is never late.
            if (start + block_size_ != frame)
                ++cb_.skipped;
            ring_.Pop();
        }
        if (current_) {
            received_ = true;
            ++cb_.consumed;
        } else if (received_) {
            ++cb_.late;
        }
        return current_;
    }

    // At block end, with the callback's own cycles. Publishes the rendered
    // block for the context and releases the applied slot.
    void BlockEnd(uint32_t block, uint32_t callback_cycles) {
        if (current_) {
            ring_.Pop();
            current_ = nullptr;
        }
        last_callback_cycles_ = callback_cycles;
        __atomic_store_n(
            &callback_cycles_total_, callback_cycles_total_ + callback_cycles, __ATOMIC_RELAXED);
        __atomic_store_n(&rendered_block_, block, __ATOMIC_RELEASE);
    }

    Feedback& feedback() { return feedback_; }

    // --- Context -----------------------------------------------------------

    // Prepares every block up to the one after the last rendered block.
    // Returns the number published. `prepare(slot, frame)` fills a slot whose
    // header has its start frame and nothing else; for a block skipped while
    // catching up it gets nullptr and must still advance the sequencer.
    uint32_t Run() {
        return Run([](PreparedBlock*, uint64_t) {});
    }
    template <typename Prepare>
    uint32_t Run(Prepare&& prepare) {
        ResetContextCountersIfRequested();
        if (!__atomic_load_n(&rendering_, __ATOMIC_ACQUIRE))
            return 0;
        const uint32_t target = __atomic_load_n(&rendered_block_, __ATOMIC_ACQUIRE) + 1u;
        if (!context_started_) {
            next_block_ = target;
            context_started_ = true;
        }
        // More than one block behind: advance without operations (§9). The
        // block just rendered (target - 1) is still worth preparing late.
        while (static_cast<int32_t>(target - 1u - next_block_) > 0) {
            prepare(static_cast<PreparedBlock*>(nullptr), Frame(next_block_));
            ++ctx_.skipped;
            ++next_block_;
        }
        uint32_t published = 0;
        while (static_cast<int32_t>(target - next_block_) >= 0) {
            PreparedBlock* slot = ring_.BeginWrite();
            if (!slot)
                break;
            slot->header = PreparedBlockHeader{};
            slot->header.start_frame = Frame(next_block_);
            prepare(slot, slot->header.start_frame);
            ring_.Publish();
            ++next_block_;
            ++published;
        }
        FeedbackEntry entry;
        while (feedback_.Pop(entry)) {
            // S4 consumers: arp input, recorder, arp admission, stops.
        }
        ctx_.published += published;
        return published;
    }

    // The callback's running cycle total, for excluding preemption from the
    // context's own measurement.
    uint32_t CallbackCyclesTotal() const {
        return __atomic_load_n(&callback_cycles_total_, __ATOMIC_RELAXED);
    }

    // After Run, with its cycles net of callback preemption.
    void RecordRun(uint32_t cycles) {
        ++ctx_.runs;
        ctx_.run_cycles_last = cycles;
        if (cycles > ctx_.run_cycles_max)
            ctx_.run_cycles_max = cycles;
        __atomic_fetch_add(&context_cycles_period_, cycles, __ATOMIC_RELAXED);
        __atomic_fetch_add(&period_runs_, 1u, __ATOMIC_RELAXED);
    }

    // --- Main loop ---------------------------------------------------------

    // A consistent-enough view: each field has one writer and is read once.
    ContextCounters Snapshot() const {
        ContextCounters out;
        out.runs = Load(ctx_.runs);
        out.run_cycles_last = Load(ctx_.run_cycles_last);
        out.run_cycles_max = Load(ctx_.run_cycles_max);
        out.published = Load(ctx_.published);
        out.skipped = Load(ctx_.skipped) + Load(cb_.skipped);
        out.period_cycles_max = Load(cb_.period_cycles_max);
        out.period_runs_max = Load(cb_.period_runs_max);
        out.consumed = Load(cb_.consumed);
        out.late = Load(cb_.late);
        out.feedback_high_water = feedback_.HighWater();
        out.feedback_overflows = feedback_.Overflows();
        return out;
    }

    // Each writer clears its own counters at its next entry.
    void RequestReset() { __atomic_fetch_add(&reset_request_, 1u, __ATOMIC_RELEASE); }

   private:
    struct CallbackOwned {
        uint32_t period_cycles_max = 0;
        uint32_t period_runs_max = 0;
        uint32_t consumed = 0;
        uint32_t late = 0;
        uint32_t skipped = 0;
    };

    static uint32_t Load(const uint32_t& v) { return __atomic_load_n(&v, __ATOMIC_RELAXED); }
    uint64_t Frame(uint32_t block) const { return static_cast<uint64_t>(block) * block_size_; }

    void ResetCallbackCountersIfRequested() {
        const uint32_t request = __atomic_load_n(&reset_request_, __ATOMIC_ACQUIRE);
        if (request == callback_reset_seen_)
            return;
        callback_reset_seen_ = request;
        cb_ = {};
        feedback_.ResetCounters();
    }
    void ResetContextCountersIfRequested() {
        const uint32_t request = __atomic_load_n(&reset_request_, __ATOMIC_ACQUIRE);
        if (request == context_reset_seen_)
            return;
        context_reset_seen_ = request;
        ctx_ = {};
    }

    Ring ring_;
    Feedback feedback_;
    uint16_t block_size_ = 48;

    // Callback-owned.
    CallbackOwned cb_;
    const PreparedBlock* current_ = nullptr;
    uint32_t last_callback_cycles_ = 0;
    uint32_t callback_cycles_total_ = 0;
    uint32_t rendered_block_ = 0;
    bool rendering_ = false;
    bool received_ = false;
    uint32_t callback_reset_seen_ = 0;

    // Context-owned (shared accumulators use atomic read-modify-write).
    ContextCounters ctx_;
    uint32_t next_block_ = 0;
    bool context_started_ = false;
    uint32_t context_reset_seen_ = 0;
    uint32_t context_cycles_period_ = 0;
    uint32_t period_runs_ = 0;

    // Main-loop-owned.
    uint32_t reset_request_ = 0;
};

}  // namespace Sequencer
}  // namespace WaveX
