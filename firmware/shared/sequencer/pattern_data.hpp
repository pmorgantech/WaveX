#pragma once

// Sequencer pattern data model (roadmap Phase 2 item 2; design:
// docs/features/sequencer.md §3). HAL-free plain structs - no wire
// (__attribute__((packed))) requirements here, these are the canonical
// HAL-free model shared by the scheduler and WXCF pattern codec. Explicit
// field encoders, never native struct copies, define file/wire formats.
//
// A kit is a drum-mode Voice. A step on a kit row carries a 16-bit pad mask
// and one velocity per pad (MIDI note VOICE_PAD_FIRST_NOTE + pad), so any
// combination of the sixteen pads can fire together. Melodic rows use four
// explicit note lanes. Both representations live in every Step and persist
// independently: which one a row plays and shows is decided by the Voice
// bound to the Track (Voice mode), never by data in the Pattern.

#include "spi_protocol/protocol.h"

#include <cstdint>

namespace WaveX {
namespace Sequencer {

static constexpr uint8_t kMaxSteps = 64;
static constexpr uint8_t kMaxTracks = 16;
static constexpr uint8_t kMaxParamLocks = 4;
static constexpr uint8_t kMaxRetrigCount = 8;

// Internal scheduling resolution (sequencer.md §2: "96 PPQN internally for
// micro-timing/swing resolution"). All tick-valued fields below (
// micro_offset, retrig_rate_ticks) are in these units.
static constexpr uint16_t kInternalPpqn = 96;

// Step interval, in internal PPQN ticks, per pattern-level note-length
// setting. Triplet values are exactly 2/3 of their straight counterpart
// (a triplet subdivision fits 3 notes in the space of 2 straight ones);
// kInternalPpqn=96 was chosen so every value below is an exact integer -
// do not add a scale whose triplet ticks would be fractional.
enum class StepScale : uint8_t {
    ThirtySecond = 0,  // 12 ticks
    Sixteenth,         // 24 ticks
    Eighth,            // 48 ticks
    Quarter,           // 96 ticks
    SixteenthTriplet,  // 16 ticks
    EighthTriplet,     // 32 ticks
};

inline uint16_t StepIntervalTicks(StepScale scale) {
    switch (scale) {
        case StepScale::ThirtySecond:
            return 12;
        case StepScale::Sixteenth:
            return 24;
        case StepScale::Eighth:
            return 48;
        case StepScale::Quarter:
            return 96;
        case StepScale::SixteenthTriplet:
            return 16;
        case StepScale::EighthTriplet:
            return 32;
    }
    return 24;  // unreachable for a valid enum value; Sixteenth is the sane default
}

// A micro offset is kept within one step either side of its grid tick. Steps
// fire in order, so a larger offset would hold back every later step on the
// Track (and, on Track 0, the edit-commit boundary) until it fired.
inline int16_t ClampMicroOffset(int16_t micro, uint16_t interval) {
    const int limit = interval > 0 ? interval - 1 : 0;
    return static_cast<int16_t>(micro > limit ? limit : micro < -limit ? -limit : micro);
}

// Per-step parameter override ("p-lock", Elektron-style). param_id is a
// ControlParameter (protocol.h) value, but this header deliberately does
// not depend on protocol.h - the scheduler core is transport-agnostic;
// application of locks to live parameters is
// docs/features/param-locks-and-modulation.md §2's job, one layer up.
// param_id == 0 marks an unused slot.
struct ParamLock {
    uint8_t param_id = 0;
    uint16_t value = 0;
};

constexpr uint8_t kNoteLanes = 4;
constexpr uint8_t kPadCount = Protocol::VOICE_PAD_COUNT;
static_assert(kPadCount == 16, "the pad mask is 16 bits wide");
constexpr uint8_t kPadVelocityBytes = 14;  // 16 x 7 bits, lossless for MIDI velocity
struct NoteLane {
    uint8_t note = 60;
    uint8_t velocity = 0;      // zero is empty; MIDI note zero remains valid
    uint16_t gate_ticks = 24;  // 0 holds until this lane retriggers or transport stops
};

struct Step {
    bool on = false;
    uint8_t velocity = 100;     // 0-127
    uint8_t probability = 100;  // 0-100: percent chance this step fires when reached
    // Signed offset from the pattern-level swing-adjusted step boundary, in
    // internal PPQN ticks. Applied on top of (not instead of) swing.
    int16_t micro_offset = 0;
    // 0 = no retrig. When > 0, `retrig_count` additional hits fire after
    // the primary hit, `retrig_rate_ticks` apart, clipped at the next step
    // boundary (a retrig that would land at or after the next step's
    // trigger tick is dropped rather than overlapping it).
    uint8_t retrig_count = 0;
    uint8_t retrig_rate_ticks = 0;
    ParamLock param_locks[kMaxParamLocks];
    NoteLane notes[kNoteLanes];
    // Kit rows: bit p set fires pad p (note VOICE_PAD_FIRST_NOTE + p) at that
    // pad's own velocity. `velocity` above stays the default a newly added
    // pad starts with. Velocities are 16 x 7 bits packed into 14 bytes.
    uint16_t pad_mask = 0;
    uint8_t pad_velocity_packed[kPadVelocityBytes]{};

    bool PadOn(uint8_t pad) const { return pad < kPadCount && (pad_mask >> pad) & 1u; }
    uint8_t PadVelocity(uint8_t pad) const {
        if (pad >= kPadCount)
            return 0;
        const unsigned bit = pad * 7u, byte = bit / 8u, shift = bit % 8u;
        unsigned window = pad_velocity_packed[byte];
        if (byte + 1 < kPadVelocityBytes)
            window |= static_cast<unsigned>(pad_velocity_packed[byte + 1]) << 8;
        return static_cast<uint8_t>((window >> shift) & 0x7fu);
    }
    // Stores the velocity of one pad without touching the mask.
    void SetPadVelocity(uint8_t pad, uint8_t value) {
        if (pad >= kPadCount)
            return;
        const unsigned bit = pad * 7u, byte = bit / 8u, shift = bit % 8u;
        unsigned window = pad_velocity_packed[byte];
        if (byte + 1 < kPadVelocityBytes)
            window |= static_cast<unsigned>(pad_velocity_packed[byte + 1]) << 8;
        window = (window & ~(0x7fu << shift)) | ((value & 0x7fu) << shift);
        pad_velocity_packed[byte] = static_cast<uint8_t>(window);
        if (byte + 1 < kPadVelocityBytes)
            pad_velocity_packed[byte + 1] = static_cast<uint8_t>(window >> 8);
    }
    // Velocity 1..127 sets the pad; 0 clears it (mask bit and stored velocity),
    // so equal pad content always has an equal byte image.
    void SetPad(uint8_t pad, uint8_t velocity_value) {
        if (pad >= kPadCount || velocity_value > 127)
            return;
        if (velocity_value == 0)
            pad_mask = static_cast<uint16_t>(pad_mask & ~(1u << pad));
        else
            pad_mask = static_cast<uint16_t>(pad_mask | (1u << pad));
        SetPadVelocity(pad, velocity_value);
    }
    // True when the stored pad data is canonical: a velocity exists exactly
    // for the pads in the mask.
    bool PadsCanonical() const {
        for (uint8_t p = 0; p < kPadCount; ++p)
            if (PadOn(p) != (PadVelocity(p) != 0))
                return false;
        return true;
    }
    bool HasNoteLanes() const {
        for (const auto& lane: notes)
            if (lane.velocity)
                return true;
        return false;
    }
};

// The single place that decides how a Track row is played, shown and recorded.
// Stage 4: the bound Voice's mode (kit = VoiceMode::Drum). Stage 6 moves the
// source to the bound Preset's type; callers only pass the mask they hold.
inline bool RowIsDrum(uint16_t drum_tracks, uint8_t track) {
    return track < kMaxTracks && ((drum_tracks >> track) & 1u);
}

struct TrackSteps {
    bool enabled = true;  // mute
    Step steps[kMaxSteps];
};

// length/scale/swing are pattern-level (sequencer.md §3): every track in a
// pattern shares the same step grid, only per-step content differs.
struct Pattern {
    uint8_t length = 16;  // 1..kMaxSteps steps; scheduler clamps defensively
    StepScale scale = StepScale::Sixteenth;
    // 50 = straight (no swing) .. 75 = maximum (approaches triplet feel).
    // Applied to odd-indexed steps only (the classic "delay every other
    // 16th" swing model).
    uint8_t swing = 50;
    TrackSteps tracks[kMaxTracks];
};

// One scheduled trigger, sample-accurate (docs/features/sequencer.md §2:
// "a step scheduled at sample 17 of block N starts rendering at exactly
// that frame"). `frame` is the absolute audio-frame count since
// SequencerScheduler::Start(), suitable for handing directly to a voice
// trigger queue alongside the current block's frame range.
struct TriggerEvent {
    double tick = 0;
    uint16_t gate_ticks = 0;
    uint8_t lane = 0xff;  // 0xff is a kit pad hit (no gate); 0..3 a melodic lane
    // Swung gate length in ticks from `tick`; 0 for a hold or a pad hit. Sits
    // in the padding before `frame`, so the event does not grow.
    float gate_span = 0;
    uint64_t frame = 0;
    uint8_t track = 0;
    uint8_t step = 0;
    uint8_t velocity = 0;
    uint8_t note = 60;
    bool arp = false;        // Runtime-generated note, never serialized into a Pattern.
    bool is_retrig = false;  // false = the step's primary hit, true = a retrig repeat
    uint8_t param_lock_count = 0;
    ParamLock param_locks[kMaxParamLocks];
};

}  // namespace Sequencer
}  // namespace WaveX
