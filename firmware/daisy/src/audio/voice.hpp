#pragma once
#include "audio/preset_pool.hpp"
#include "audio/voice_pool_limits.hpp"

// Voice / preset model (roadmap Phase 2.5 item 1; design:
// docs/features/voice-model.md §2-3). E-mu-lineage keymap: an
// Voice is a set of Zones, each mapping a sample to a key range x
// velocity range with per-zone tune / gain / pan / region-loop / filter /
// ADSR / choke. HAL-free: the resolution logic below turns an incoming note
// into a set of VoiceTriggerParams (the voice_manager.hpp trigger struct),
// looking up the actual sample bytes through a caller-supplied SampleResolver
// (function pointer + context, not std::function - same C++17/no-heap
// reasoning as wxcf.hpp's IoContext). So zone matching, velocity
// switch/layer/crossfade, tuning fold, and drum-vs-keyboard behavior are all
// host-testable without SDRAM or the audio HAL.
//
// In scope here: the Zone/Voice/Tracks data model and
// ResolveNoteOn(). Deliberately NOT here: the SampleResolver implementation
// (the engine's resolver over the Sample Pool, audio_engine.cpp - one
// resolver for every origin now that an import's zones name Pool ids like a
// Built voice's do), WXCF persistence, and the protocol ops. A "kit" is
// just a drum-mode Voice (voice-model.md §8), so the Phase 2
// sequencer's per-track sample lookup will resolve through exactly this path
// once wired.

#include "mod_matrix.hpp"
#include "voice_manager.hpp"
// TrackMidiIn / TrackAcceptsMidiChannel: the midi_in encoding and the routing
// predicate are shared with the frontend, so they live with the wire contract
// rather than being restated here (AGENTS.md: one source of truth).
#include "spi_protocol/protocol.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace WaveX {
namespace AudioEngine {

static constexpr uint8_t kMaxZones = 32;         // zones in the Voice's one oscillator
static constexpr uint8_t kMaxLayerTriggers = 4;  // zones fired per note-on, cap
static constexpr uint8_t kNumTracks = 16;

enum class VoiceMode : uint8_t {
    Keyboard = 0,  // zones pitch-track relative to root_note
    Drum = 1,      // one-per-key pads, no pitch tracking (note forced to root)
};

enum ZoneFlags : uint8_t {
    ZONE_FLAG_VEL_XFADE = 1 << 0,       // gain rises across the velocity span
    ZONE_FLAG_VEL_XFADE_DOWN = 1 << 1,  // gain falls across the velocity span
    ZONE_FLAG_ONE_SHOT = 1 << 2,        // ignore note-off (play to end)
    // This zone's OWN cutoff/resonance/ADSR win over the Voice's
    // defaults (track-and-patch-model.md §3.2). Clear - the default - means
    // the zone follows the Voice, which is what makes a 16-pad kit
    // editable without setting an envelope on every pad.
    //
    // An SFZ import sets it on every zone, because an .sfz always carries
    // per-region values; a zone built on-device leaves it clear until a
    // per-pad override is set. It replaces ZONE_FLAG_LIVE_FILTER_ENV, which
    // pointed at an engine-global "what the knobs say" because until now
    // nothing could write a zone or a Voice default.
    ZONE_FLAG_OWN_FILTER_ENV = 1 << 3,
};

// Zone::loop_mode. `Inherit` is voice-model.md §2's "0 = use the sample's
// own marker": the loop comes from the SampleRef the sample_id resolves to
// (a bare WAV's sidecar loop points, for example). An imported SFZ region
// resolves through a table whose refs carry no markers, so for it Inherit and
// Off are the same thing.
enum ZoneLoopMode : uint8_t {
    ZONE_LOOP_INHERIT = 0,
    ZONE_LOOP_FORWARD = 1,
    ZONE_LOOP_OFF = 2,
};

struct Zone {
    uint16_t sample_id = 0;
    uint8_t key_lo = 0, key_hi = 127;  // inclusive MIDI note range
    uint8_t vel_lo = 1, vel_hi = 127;  // inclusive velocity range
    uint8_t root_note = 60;
    int8_t coarse_tune = 0;  // semitones
    int8_t fine_tune = 0;    // cents
    // SFZ off_by: the group whose trigger chokes this zone. kChokedByOwnGroup
    // is the native symmetric choke; 0 = never choked. (The three bytes here
    // and the two after in_use fill padding, so sizeof(Zone) is unchanged.)
    uint8_t choked_by = kChokedByOwnGroup;
    // SFZ seq_length/seq_position round robin: of every seq_length notes that
    // match this zone, it plays turn seq_position. 1/1 plays every note.
    uint8_t seq_length = 1, seq_position = 1;
    float gain = 1.0f;  // linear, pre-velocity
    float pan = 0.5f;
    // Region/loop. 0 = use the resolved sample's own value (SampleRef below);
    // nonzero is a per-zone override of it.
    uint32_t start_frame = 0, end_frame = 0;
    uint32_t loop_start = 0, loop_end = 0;
    uint8_t loop_mode = ZONE_LOOP_INHERIT;  // ZoneLoopMode
    uint8_t choke_group = 0;                // 0=none, 1..N
    // Kit pad allocation (drum Voices only; other Voices ignore them).
    uint8_t pad_limit = 0;    // 0=Inherit (no pad cap), 1..8 note groups for this pad
    uint8_t steal_group = 0;  // 0=this pad alone, 1..8 shared by pads that recycle each other
    bool protect = false;     // never a victim of other pads, Kit cap or other Tracks
    uint8_t output_bus = 0;   // 0=stereo mix; Stage B: 1+group
    uint8_t flags = 0;        // ZoneFlags
    float cutoff_hz = 20000.0f;
    float attack_s = 0.001f, decay_s = 0.05f, sustain = 0.8f, release_s = 0.1f;
    bool in_use = false;
    // SFZ lorand/hirand on one 0..255 draw per note: plays when
    // rand_lo <= draw < rand_hi, with rand_hi 255 inclusive (hirand=1).
    uint8_t rand_lo = 0, rand_hi = 255;
    // Plays on the first turn of a fresh sequence with a zero draw: what a
    // stateless resolver (ResolveNoteOn, a preview) plays.
    bool FirstTurn() const { return seq_position == 1 && rand_lo == 0; }
};
static_assert(sizeof(Zone) == 68, "the SFZ selection fields fill Zone padding");

// Where a Voice's zones came from - for the UI ("imported" vs "built
// on-device") and for what replacing it means. Since the Sample Pool
// (track-and-patch-model.md §4) every zone's `sample_id` is a Pool id
// whichever the origin, resolved through the one engine resolver; the
// mapper's per-document numbering (1..N) exists only until Commit.
enum class VoiceOrigin : uint8_t {
    None = 0,       // nothing bound: every note on this Track drops
    SfzImport = 1,  // zones from an .sfz (ids are Pool ids, like Built's)
    Built = 2,      // zones synthesised on-device from Pool samples
};

// How many bytes of a voice's display name travel to the frontend.
// Matches TrackBindingMessage::name, so the two cannot drift apart.
static constexpr uint8_t kVoiceNameBytes = 24;

// The Voice's own filter settings - the defaults every zone follows
// unless it sets ZONE_FLAG_OWN_FILTER_ENV. Filter type and topology always
// belong to the Voice; zones may override cutoff/envelope values, but
// never the mode or which filter renders it.
struct VoiceSoundFilter {
    uint8_t type = Protocol::VOICE_FILTER_LP;                // Voice-owned LP/HP/BP/Notch
    uint8_t topology = Protocol::VOICE_FILTER_TOPOLOGY_SVF;  // SVF or ladder
    uint8_t slope = Protocol::VOICE_FILTER_SLOPE_12;         // 12 or 24 dB, either topology
    float drive = 0.0f;                                      // 0..1, either topology
    float cutoff_hz = 20000.0f;
    float resonance = 0.0f;
    float keytrack = 0.0f, env2_amount = 0.0f;
};
// The wire byte is stored as-is and cast straight to the engine enum.
static_assert(static_cast<uint8_t>(FilterTopology::WaveXSvf) ==
                      Protocol::VOICE_FILTER_TOPOLOGY_SVF &&
                  static_cast<uint8_t>(FilterTopology::Ladder) ==
                      Protocol::VOICE_FILTER_TOPOLOGY_LADDER &&
                  kFilterTopologyCount == Protocol::VOICE_FILTER_TOPOLOGY_COUNT,
              "FilterTopology mirrors Protocol::VoiceFilterTopology");
static_assert(static_cast<uint8_t>(SvfFilter::Slope::Db12) == Protocol::VOICE_FILTER_SLOPE_12 &&
                  static_cast<uint8_t>(SvfFilter::Slope::Db24) == Protocol::VOICE_FILTER_SLOPE_24,
              "SvfFilter::Slope mirrors Protocol::VoiceFilterSlope");
// The per-voice shaping the Voice owns, in the form VoiceFilter takes.
inline FilterConfig FilterConfigOf(const VoiceSoundFilter& f) {
    FilterConfig c;
    c.slope = f.slope == Protocol::VOICE_FILTER_SLOPE_24 ? SvfFilter::Slope::Db24
                                                         : SvfFilter::Slope::Db12;
    c.drive = f.drive;
    return c;
}

// Saved ADSR parameters. Env 1 is the amp; the remaining envelopes and
// per-voice LFO settings are preserved independently for stage 5 rendering.
struct VoiceEnv {
    float attack_s = 0.001f;
    float decay_s = 0.05f;
    float sustain = 0.8f;
    float release_s = 0.1f;
};

// The Voice's sample player. An oscillator with no zones in use is silent.
struct Oscillator {
    float level = 1.0f, pan = 0.5f;
    int8_t coarse_tune = 0, fine_tune = 0;
    uint8_t keytrack = 1;
    bool mono = false;
    uint8_t playback = 0;
    Zone zones[kMaxZones];
};
struct VoiceSoundLfo {
    uint8_t wave = 0;
    float rate_hz = 1.0f;
    uint8_t sync_div = 0;
    float delay_s = 0.0f, fade_s = 0.0f;
    uint8_t retrigger = 1;
    uint8_t pitch_follow = 0;
};

struct Voice {
    VoiceMode mode = VoiceMode::Keyboard;
    VoiceOrigin origin = VoiceOrigin::None;
    // Voice-level defaults (§3.2). These are the authority for any zone
    // that does not override them, and they are what the Filter/Env pages
    // edit - so "this piano's envelope" belongs to the piano and travels
    // with it between Tracks and Banks, rather than being whatever the
    // engine's knobs last happened to say.
    Allocation::Policy allocation;
    VoiceSoundFilter filter;
    VoiceEnv env[3];
    // What to call this voice on screen: an import's .sfz basename, set
    // at load. Empty for a Built voice, whose name is the bound sample's
    // own metadata and already known to the frontend. Without this the UI can
    // only say "Voice bound" and never which Voice.
    char name[kVoiceNameBytes] = {};
    uint8_t tags = 0, output = 0, poly_mode = 0, velocity_curve = 0;
    int8_t transpose = 0, fine_tune = 0;
    float trim_gain = 1.0f, trim_pan = 0.5f;
    Oscillator osc;
    VoiceSoundLfo lfo[2];
    // Modulation matrix (param-locks-and-modulation.md §3/§9 stage 4).
    // Always kMaxModSlots (8) entries - there is no separate "how many are
    // populated" count, because a default-constructed ModSlot is already
    // SRC_NONE/DEST_NONE, which EvaluateModMatrix() treats as a no-op. An
    // voice nothing has configured therefore modulates nothing.
    ModSlot mod_slots[kMaxModSlots];
};

// The loaded audio a zone's sample_id resolves to. `valid()` gates whether a
// matching zone actually produces a voice.
//
// The trailing fields are the sample's OWN playback record - the region,
// loop and gain its sidecar markers resolve to - which a zone inherits
// wherever it leaves its corresponding field at 0 (voice-model.md §2).
// A resolver with no such record (an SFZ import's table) leaves them at the
// defaults, which mean "whole sample, no loop, unity", exactly as before.
struct SampleRef {
    const int16_t* data = nullptr;
    uint32_t frames = 0;
    uint8_t channels = 1;
    uint32_t sample_rate_hz = 0;
    uint32_t start_frame = 0;
    uint32_t end_frame = 0;  // exclusive; 0 => frames
    bool loop_enabled = false;
    uint32_t loop_start = 0;
    uint32_t loop_end = 0;  // exclusive; 0 => end_frame
    uint16_t fade_in_ms = 0;
    uint16_t fade_out_ms = 0;
    uint8_t loop_crossfade_ms = 0;
    uint8_t channel_mode = Protocol::SAMPLE_CH_AS_RECORDED;
    float gain_mul = 1.0f;  // linear; composes with the zone's gain
    bool valid() const { return data != nullptr && frames >= 2; }
};

struct SampleResolver {
    const void* ctx = nullptr;
    SampleRef (*resolve)(const void* ctx, uint16_t sample_id) = nullptr;

    SampleRef Get(uint16_t sample_id) const {
        return resolve ? resolve(ctx, sample_id) : SampleRef{};
    }
};

// Coarse (semitones) + fine (cents) folded into a single pitch multiplier
// that composes onto VoiceManager's note/root 12-TET ratio.
inline float TuneRatio(int8_t coarse_semitones, int8_t fine_cents) {
    const float semitones =
        static_cast<float>(coarse_semitones) + static_cast<float>(fine_cents) / 100.0f;
    return std::pow(2.0f, semitones / 12.0f);
}

// The same fold for a fractional semitone offset (Preset ref tune + transpose).
inline float TuneRatioSemitones(float semitones) {
    return std::pow(2.0f, semitones / 12.0f);
}

// Velocity crossfade (voice-model.md §3.2): 1.0 unless a fade flag is
// set, then a linear ramp across the zone's velocity span. Two overlapping
// zones with opposite ramps crossfade through the overlap. Pure trigger-time
// arithmetic.
inline float VelocityXfadeGain(const Zone& zone, uint8_t velocity) {
    const uint16_t span =
        static_cast<uint16_t>(zone.vel_hi >= zone.vel_lo ? (zone.vel_hi - zone.vel_lo + 1) : 1);
    if (zone.flags & ZONE_FLAG_VEL_XFADE) {
        const uint16_t pos = static_cast<uint16_t>(velocity - zone.vel_lo + 1);
        return static_cast<float>(pos) / static_cast<float>(span);
    }
    if (zone.flags & ZONE_FLAG_VEL_XFADE_DOWN) {
        const uint16_t pos = static_cast<uint16_t>(zone.vel_hi - velocity + 1);
        return static_cast<float>(pos) / static_cast<float>(span);
    }
    return 1.0f;
}

// Foreground preparation: fold sample references, tuning and inherited defaults
// once. Note/velocity matching and crossfade gain are applied by the caller.
inline VoiceTriggerParams PrepareZoneTrigger(const Voice& ins,
                                             const Zone& zone,
                                             const SampleRef& ref,
                                             uint8_t track,
                                             uint8_t note,
                                             uint8_t velocity) {
    VoiceTriggerParams p;
    p.sample = ref.data;
    p.sample_frames = ref.frames;
    p.channels = ref.channels;
    p.sample_rate_hz = ref.sample_rate_hz;
    const auto& osc = ins.osc;
    p.mono = osc.mono;
    p.playback = osc.playback;
    p.note = (ins.mode == VoiceMode::Drum || !osc.keytrack) ? zone.root_note : note;
    p.trigger_note = note;
    p.velocity = velocity;
    p.root_note = zone.root_note;
    p.pan = zone.pan + ins.trim_pan - 0.5f;
    p.zone_pan = zone.pan;
    p.voice_gain = ins.trim_gain;
    p.track = track;
    p.choke_group = zone.choke_group;
    p.choked_by = zone.choked_by;
    if (ins.mode == VoiceMode::Drum) {
        p.pad_limit = zone.pad_limit;
        p.steal_group = zone.steal_group;
        p.protect = zone.protect;
    }
    p.one_shot = (zone.flags & ZONE_FLAG_ONE_SHOT) != 0;
    p.own_filter_env = (zone.flags & ZONE_FLAG_OWN_FILTER_ENV) != 0;

    p.gain_mul = zone.gain * ref.gain_mul;
    p.voice_source = true;
    p.drum = ins.mode == VoiceMode::Drum;
    p.key_note = p.drum ? zone.root_note : note;
    p.keytrack = !p.drum && osc.keytrack;
    p.source_level = osc.level;
    p.dry_pitch_ratio = TuneRatio(zone.coarse_tune, zone.fine_tune);
    p.pitch_ratio_mul = p.dry_pitch_ratio * TuneRatio(osc.coarse_tune, osc.fine_tune) *
                        TuneRatio(ins.transpose, ins.fine_tune);

    // Region/loop: the zone's value where it sets one, otherwise the
    // sample's own record. Fades have no zone field yet, so they are
    // always the sample's.
    p.start_frame = zone.start_frame ? zone.start_frame : ref.start_frame;
    p.end_frame = zone.end_frame ? zone.end_frame : ref.end_frame;
    // A one-shot ignores note-off, so a looping one could never end: it
    // would hold its voice until stolen. One-shot wins over the loop.
    p.loop = !p.one_shot && ((zone.loop_mode == ZONE_LOOP_FORWARD) ||
                             (zone.loop_mode == ZONE_LOOP_INHERIT && ref.loop_enabled));
    p.loop_start = zone.loop_start ? zone.loop_start : ref.loop_start;
    p.loop_end = zone.loop_end ? zone.loop_end : ref.loop_end;
    p.fade_in_ms = ref.fade_in_ms;
    p.fade_out_ms = ref.fade_out_ms;
    p.loop_crossfade_ms = ref.loop_crossfade_ms;
    p.channel_mode = ref.channel_mode;

    for (uint8_t i = 0; i < Protocol::VOICE_LFO_COUNT; ++i) {
        const auto& lfo = ins.lfo[i];
        p.lfo[i] = {lfo.wave,
                    lfo.sync_div,
                    lfo.retrigger,
                    lfo.pitch_follow,
                    lfo.rate_hz,
                    lfo.delay_s,
                    lfo.fade_s};
    }

    p.filter_env_attack_s = ins.env[1].attack_s;
    p.filter_env_decay_s = ins.env[1].decay_s;
    p.filter_env_sustain_level = ins.env[1].sustain;
    p.filter_env_release_s = ins.env[1].release_s;
    p.aux_env_attack_s = ins.env[2].attack_s;
    p.aux_env_decay_s = ins.env[2].decay_s;
    p.aux_env_sustain_level = ins.env[2].sustain;
    p.aux_env_release_s = ins.env[2].release_s;

    p.filter_mode = static_cast<SvfFilter::Mode>(ins.filter.type);
    p.filter_topology = static_cast<FilterTopology>(ins.filter.topology);
    p.filter_config = FilterConfigOf(ins.filter);
    if (zone.flags & ZONE_FLAG_OWN_FILTER_ENV) {
        // The zone carries its own - an imported SFZ region, or a pad
        // the user has overridden. Note it has no resonance field of its
        // own, so the Voice's is used either way.
        p.filter_cutoff_hz = zone.cutoff_hz;
        p.filter_resonance = ins.filter.resonance;
        p.attack_s = zone.attack_s;
        p.decay_s = zone.decay_s;
        p.sustain_level = zone.sustain;
        p.release_s = zone.release_s;
    } else {
        p.filter_cutoff_hz = ins.filter.cutoff_hz;
        p.filter_resonance = ins.filter.resonance;
        p.attack_s = ins.env[0].attack_s;
        p.decay_s = ins.env[0].decay_s;
        p.sustain_level = ins.env[0].sustain;
        p.release_s = ins.env[0].release_s;
    }
    return p;
}

// Foreground-only composition: fixed controls, no borrowed Voice pointers.
// Tuning is prepared here, never recomputed for every sounding source.
inline void PrepareVoiceLive(const Voice& ins, VoiceLiveParams& live) {
    live.filter_cutoff_hz = ins.filter.cutoff_hz;
    live.filter_resonance = ins.filter.resonance;
    live.attack_s = ins.env[0].attack_s;
    live.decay_s = ins.env[0].decay_s;
    live.sustain_level = ins.env[0].sustain;
    live.release_s = ins.env[0].release_s;
    auto& p = live.voice;
    p.enabled = ins.origin != VoiceOrigin::None;
    p.filter_mode = static_cast<SvfFilter::Mode>(ins.filter.type);
    p.filter_topology = static_cast<FilterTopology>(ins.filter.topology);
    p.filter_config = FilterConfigOf(ins.filter);
    p.gain = ins.trim_gain;
    p.pan = ins.trim_pan;
    const float tune = TuneRatio(ins.transpose, ins.fine_tune);
    p.osc.level = ins.osc.level;
    p.osc.tune_ratio = TuneRatio(ins.osc.coarse_tune, ins.osc.fine_tune) * tune;
    p.osc.keytrack = ins.mode != VoiceMode::Drum && ins.osc.keytrack;
    for (uint8_t i = 0; i < 2; ++i) {
        const auto& env = ins.env[i + 1];
        p.env[i] = {env.attack_s, env.decay_s, env.sustain, env.release_s};
        const auto& lfo = ins.lfo[i];
        p.lfo[i] = {lfo.wave,
                    lfo.sync_div,
                    lfo.retrigger,
                    lfo.pitch_follow,
                    lfo.rate_hz,
                    lfo.delay_s,
                    lfo.fade_s};
    }
}

// Resolves an incoming note-on against `ins` into up to `max` (capped at
// kMaxLayerTriggers) VoiceTriggerParams, ready to hand to VoiceManager::
// Trigger(). Returns the count filled. A zone matches when it is in_use and
// the note+velocity fall in its ranges; overlapping ranges layer (both fire),
// non-overlapping velocity ranges switch. Zones whose sample doesn't resolve
// are skipped (they don't consume a layer slot). Without round-robin state a
// zone plays only on its first turn (Zone::FirstTurn). Pure function - no state, no
// allocation or I/O. Use from the foreground: tuning preparation includes pow().
//
// Filter and envelope come from the Voice unless the zone overrides
// them (ZONE_FLAG_OWN_FILTER_ENV) - so this needs no engine state at all,
// which is why the live-params argument it used to take is gone.
inline uint8_t ResolveNoteOn(const Voice& ins,
                             uint8_t track,
                             uint8_t note,
                             uint8_t velocity,
                             const SampleResolver& resolver,
                             VoiceTriggerParams* out,
                             uint8_t max) {
    if (!out || max == 0)
        return 0;
    if (max > kMaxLayerTriggers)
        max = kMaxLayerTriggers;

    uint8_t count = 0;
    for (uint8_t z = 0; z < kMaxZones && count < max; ++z) {
        const Zone& zone = ins.osc.zones[z];
        if (!zone.in_use || note < zone.key_lo || note > zone.key_hi || velocity < zone.vel_lo ||
            velocity > zone.vel_hi || !zone.FirstTurn())
            continue;
        const auto ref = resolver.Get(zone.sample_id);
        if (!ref.valid())
            continue;
        auto p = PrepareZoneTrigger(ins, zone, ref, track, note, velocity);
        p.gain_mul *= VelocityXfadeGain(zone, velocity);
        out[count++] = p;
    }
    return count;
}

/**
 * The Voice Pool (Voice/Preset roadmap). Tracks bind Presets (PresetPool) which
 * name Voices here by slot; see Tracks below. The settings a Track keeps
 * (`midi_in`, polyphony policy, mix) describe its place in the machine and stay
 * put when the sound is replaced. Filter/envelope/tuning belong to the Voice.
 */
// Foreground-owned working sounds. IDs are boot-scoped and never reused during
// a boot, including across Project replacement. Slot numbers are the
// user-visible address (architecture.md §5.3) and are saved; Presets reference
// a sound by slot, and Move rewrites those refs so a Preset still plays the
// same sound (Tracks::SwapVoiceSlots).
class VoicePool {
   public:
    static constexpr uint8_t kCapacity = kVoicePoolCapacity;
    struct Record {
        uint32_t id = 0;
        uint32_t revision = 1;
        Voice sound;
    };
    Record* Find(uint32_t id) {
        if (id)
            for (auto& record: records_)
                if (record.id == id)
                    return &record;
        return nullptr;
    }
    const Record* Find(uint32_t id) const { return const_cast<VoicePool*>(this)->Find(id); }
    Record* Create() {
        for (uint8_t slot = 0; slot < kCapacity; ++slot)
            if (!records_[slot].id)
                return CreateAt(slot);
        return nullptr;
    }
    // Numbered slots are saved and shown to the user; restoring a Project
    // must put each sound back at its own number. Refuses an occupied slot.
    Record* CreateAt(uint8_t slot) {
        if (slot >= kCapacity || records_[slot].id || next_id_ == UINT32_MAX)
            return nullptr;
        auto& record = records_[slot];
        record = Record{};
        record.id = ++next_id_;
        return &record;
    }
    bool Remove(uint32_t id) {
        auto* record = Find(id);
        if (!record)
            return false;
        *record = Record{};
        return true;
    }
    uint8_t Slot(uint32_t id) const {
        for (uint8_t slot = 0; slot < kCapacity; ++slot)
            if (id && records_[slot].id == id)
                return slot;
        return kCapacity;
    }
    // Exchanges two slots' contents (either may be empty). Identities and
    // revisions travel with their sounds.
    void Swap(uint8_t a, uint8_t b) {
        if (a < kCapacity && b < kCapacity && a != b) {
            Record held = records_[a];
            records_[a] = records_[b];
            records_[b] = held;
        }
    }
    Record& At(uint8_t slot) { return records_[slot]; }
    const Record& At(uint8_t slot) const { return records_[slot]; }
    uint8_t Count() const {
        uint8_t count = 0;
        for (const auto& record: records_)
            if (record.id)
                ++count;
        return count;
    }
    static void Changed(Record& record) {
        if (!++record.revision)
            ++record.revision;
    }

   private:
    inline static uint32_t next_id_ = 0;  // one foreground writer; no reset on Project New
    Record records_[kCapacity];
};

// Zones of `voice` that survive a ref's key/velocity window. An upper bound on
// the keys a ref adds to its Track (zones whose sample does not resolve are
// skipped when preparing), which is what edit-time refusal counts.
inline uint16_t RefKeyCount(const VoiceRef& ref, const Voice& voice) {
    if (voice.origin == VoiceOrigin::None)
        return 0;
    uint16_t count = 0;
    for (const auto& zone: voice.osc.zones)
        if (zone.in_use && std::max(zone.key_lo, ref.key_lo) <= std::min(zone.key_hi, ref.key_hi) &&
            std::max(zone.vel_lo, ref.vel_lo) <= std::min(zone.vel_hi, ref.vel_hi))
            ++count;
    return count;
}
// `lookup(slot)` returns the Voice at a Voice Pool slot, or null when empty.
template <class Lookup>
inline uint16_t FlattenedKeyCountBy(const Preset& preset, Lookup&& lookup) {
    uint16_t count = 0;
    for (uint8_t i = 0; i < preset.count && i < kMaxPresetRefs; ++i)
        if (const Voice* voice = lookup(preset.refs[i].voice))
            count = static_cast<uint16_t>(count + RefKeyCount(preset.refs[i], *voice));
    return count;
}
inline uint16_t FlattenedKeyCount(const Preset& preset, const VoicePool& voices) {
    return FlattenedKeyCountBy(preset, [&voices](uint8_t slot) -> const Voice* {
        return slot < VoicePool::kCapacity && voices.At(slot).id ? &voices.At(slot).sound : nullptr;
    });
}

// Interim bridge (Stage 6a; the Preset editor is 6b): a Preset holding one
// Voice at full range and unity gain, named after it, with the Voice's mode as
// its type.
inline void FillOneRefPreset(Preset& preset,
                             const Voice& voice,
                             uint8_t voice_slot,
                             bool bridge = false) {
    preset = Preset{};
    preset.flags = bridge ? kPresetFlagBridge : 0;
    // Imported names can carry characters the wire name set forbids; a label.
    std::strncpy(preset.name, voice.name[0] ? voice.name : "Quick Voice", sizeof(preset.name) - 1);
    preset.type = voice.mode == VoiceMode::Drum ? PresetType::Drum : PresetType::Melodic;
    preset.count = 1;
    preset.refs[0].voice = voice_slot;
}

struct Track {
    uint32_t preset_id = 0;  // PresetPool id; 0 = none (a Track never binds a Voice directly)
    Allocation::Override allocation;
    Arp::Config arp;  // Track performance mode; independent of the bound sound.

    /// TrackMidiIn (protocol.h): 0 = Omni, 1..16 = that channel, 0xFF = Off.
    /// Default is Omni-per-index: see Tracks::Reset().
    uint8_t midi_in = WaveX::Protocol::TRACK_MIDI_IN_OMNI;
    uint8_t poly_limit = 0;      // inert legacy metadata
    uint8_t priority = 0;        // inert legacy metadata
    uint8_t program_change = 1;  // enabled for new Tracks; saved Projects retain their value
};

// The sixteen Tracks. A sequencer track addresses one directly; a MIDI note
// reaches every Track listening on its channel. Fixed storage, no allocation.
// A Track binds a Preset (or nothing); the Preset names Voices by Voice Pool
// slot. "The Track's Voice" below is the bound Preset's first ref's Voice: it
// is what the Voice editors address by default; Bound(track, layer) reaches any
// other ref (Stage 6b).
class Tracks {
   public:
    explicit Tracks(VoicePool* voices = nullptr, PresetPool* presets = nullptr)
        : voices_(voices), presets_(presets) {
        ResetRouting();
    }
    Tracks(const Tracks&) = delete;
    Tracks& operator=(const Tracks&) = delete;
    bool HasVoices() const { return voices_ != nullptr; }
    bool HasPresets() const { return presets_ != nullptr && voices_ != nullptr; }
    void CopyStateFrom(const Tracks& source) {
        if (this == &source)
            return;
        *voices_ = *source.voices_;
        if (presets_ && source.presets_)
            *presets_ = *source.presets_;
        for (uint8_t t = 0; t < kNumTracks; ++t)
            tracks_[t] = source.tracks_[t];
    }

    /// The whole Track record. Named At() rather than Track() because a
    /// member function of that name would hide the type in this scope.
    struct Track& At(uint8_t track) { return tracks_[track < kNumTracks ? track : 0]; }
    const struct Track& At(uint8_t track) const { return tracks_[track < kNumTracks ? track : 0]; }

    VoicePool& Voices() { return *voices_; }
    const VoicePool& Voices() const { return *voices_; }
    PresetPool& Presets() { return *presets_; }
    const PresetPool& Presets() const { return *presets_; }

    // --- Track -> Preset -> Voice resolution ---------------------------------
    PresetPool::Record* BoundPreset(uint8_t track) {
        return HasPresets() && track < kNumTracks ? presets_->Find(tracks_[track].preset_id)
                                                  : nullptr;
    }
    const PresetPool::Record* BoundPreset(uint8_t track) const {
        return const_cast<Tracks*>(this)->BoundPreset(track);
    }
    VoicePool::Record* VoiceAtSlot(uint8_t slot) {
        return voices_ && slot < VoicePool::kCapacity && voices_->At(slot).id ? &voices_->At(slot)
                                                                              : nullptr;
    }
    /// The Track's Voice: the bound Preset's first ref's Voice (null when the
    /// Track has no Preset, the Preset has no refs, or that slot is empty).
    /// `layer` is the Preset ref (0-7) the Voice editors address (Stage 6b);
    /// a layer past the Preset's last ref, or one naming an empty slot, has no
    /// Voice.
    VoicePool::Record* Bound(uint8_t track, uint8_t layer = 0) {
        const auto* preset = BoundPreset(track);
        return preset && layer < preset->preset.count
                   ? VoiceAtSlot(preset->preset.refs[layer].voice)
                   : nullptr;
    }
    const VoicePool::Record* Bound(uint8_t track, uint8_t layer = 0) const {
        return const_cast<Tracks*>(this)->Bound(track, layer);
    }
    // Queries never create or mutate a working sound.
    const Voice& VoiceSoundAt(uint8_t track, uint8_t layer = 0) const {
        const auto* record = Bound(track, layer);
        return record ? record->sound : empty_;
    }

    // --- Binding ---------------------------------------------------------------
    bool Assign(uint8_t track, uint32_t preset_id) {
        if (track >= kNumTracks || (preset_id && (!presets_ || !presets_->Find(preset_id))))
            return false;
        tracks_[track].preset_id = preset_id;
        return true;
    }
    // Tracks bound to the Preset.
    uint16_t PresetUsers(uint32_t preset_id) const {
        uint16_t mask = 0;
        for (uint8_t track = 0; preset_id && track < kNumTracks; ++track)
            if (tracks_[track].preset_id == preset_id)
                mask |= static_cast<uint16_t>(1u << track);
        return mask;
    }
    // Tracks whose Preset has at least one ref to the Voice.
    uint16_t References(uint32_t voice_id) const {
        uint16_t mask = 0;
        if (!voice_id || !HasPresets())
            return mask;
        const uint8_t slot = voices_->Slot(voice_id);
        for (uint8_t track = 0; track < kNumTracks; ++track)
            if (Layers(track, slot))
                mask |= static_cast<uint16_t>(1u << track);
        return mask;
    }
    // Preset refs (bit = ref index = layer) of `track`'s Preset naming Voice `slot`.
    uint8_t Layers(uint8_t track, uint8_t voice_slot) const {
        const auto* preset = BoundPreset(track);
        uint8_t mask = 0;
        for (uint8_t i = 0; preset && i < preset->preset.count; ++i)
            if (preset->preset.refs[i].voice == voice_slot)
                mask = static_cast<uint8_t>(mask | (1u << i));
        return mask;
    }
    // Voice removal is allowed only for a Voice no Track plays; Presets still
    // referencing it are cleared first (ClearVoiceRefs).
    bool Remove(uint32_t id) { return voices_ && !References(id) && voices_->Remove(id); }

    // --- Preset <-> Voice bookkeeping -------------------------------------------
    // Removes every ref to Voice `slot` from every Preset (the stack closes up).
    // Returns how many Presets changed.
    uint8_t ClearVoiceRefs(uint8_t slot) {
        uint8_t changed = 0;
        for (uint8_t i = 0; presets_ && i < PresetPool::kCapacity; ++i) {
            auto& record = presets_->At(i);
            if (!record.id)
                continue;
            bool touched = false;
            for (uint8_t r = 0; r < record.preset.count;)
                if (record.preset.refs[r].voice == slot) {
                    PresetRemoveRef(record.preset, r);
                    touched = true;
                } else
                    ++r;
            if (touched) {
                PresetPool::Changed(record);
                ++changed;
            }
        }
        return changed;
    }
    // Voice slots exchange contents (Move): Presets follow the sounds.
    void SwapVoiceSlots(uint8_t a, uint8_t b) {
        if (!voices_ || a == b || a >= VoicePool::kCapacity || b >= VoicePool::kCapacity)
            return;
        voices_->Swap(a, b);
        for (uint8_t i = 0; presets_ && i < PresetPool::kCapacity; ++i) {
            auto& record = presets_->At(i);
            bool touched = false;
            for (uint8_t r = 0; record.id && r < record.preset.count; ++r) {
                auto& voice = record.preset.refs[r].voice;
                if (voice == a || voice == b) {
                    voice = voice == a ? b : a;
                    touched = true;
                }
            }
            if (touched)
                PresetPool::Changed(record);
        }
    }
    // True for a Preset the interim bridge made and nobody has edited since
    // (kPresetFlagBridge): rebinding its only Track may rewrite it in place.
    static bool IsInterimPreset(const PresetPool::Record& record) {
        return (record.preset.flags & kPresetFlagBridge) != 0;
    }
    // Interim bridge: bind `voice_id` to `track` through a one-ref Preset named
    // after the Voice, in the first free Preset slot. When the Track's current
    // Preset is an interim one used by no other Track it is rewritten in place,
    // so repeated assigns do not exhaust the 128 slots before the Preset UI
    // exists. voice_id 0 unbinds (and drops such an interim Preset). Returns
    // false when the Voice is unknown or no Preset slot is free.
    bool BindVoice(uint8_t track, uint32_t voice_id) {
        if (track >= kNumTracks || !HasPresets())
            return false;
        auto* current = presets_->Find(tracks_[track].preset_id);
        const bool reusable =
            current && PresetUsers(current->id) == (1u << track) && IsInterimPreset(*current);
        if (!voice_id) {
            if (reusable)
                presets_->Remove(current->id);
            tracks_[track].preset_id = 0;
            return true;
        }
        const uint8_t slot = voices_->Slot(voice_id);
        if (slot >= VoicePool::kCapacity)
            return false;
        PresetPool::Record* target = reusable ? current : presets_->Create();
        if (!target)
            return false;
        FillOneRefPreset(target->preset, voices_->At(slot).sound, slot, true);
        if (reusable)
            PresetPool::Changed(*target);
        tracks_[track].preset_id = target->id;
        return true;
    }
    // Whether BindVoice(track, <some Voice>) can succeed: the Track's interim
    // Preset is rewritable, or a Preset slot is free.
    bool CanBindVoice(uint8_t track) const {
        if (track >= kNumTracks || !HasPresets())
            return false;
        const auto* current = presets_->Find(tracks_[track].preset_id);
        const bool reusable =
            current && PresetUsers(current->id) == (1u << track) && IsInterimPreset(*current);
        return reusable || presets_->Count() < PresetPool::kCapacity;
    }
    // Removes a Preset; Tracks playing it become empty. Returns those Tracks.
    uint16_t RemovePreset(uint32_t preset_id) {
        const uint16_t users = PresetUsers(preset_id);
        for (uint8_t track = 0; track < kNumTracks; ++track)
            if (users & (1u << track))
                tracks_[track].preset_id = 0;
        if (presets_)
            presets_->Remove(preset_id);
        return users;
    }

    /// Default routing: Track t listens on MIDI channel t+1 (multi/poly
    /// mode), which is exactly the 1:1 channel-to-Track mapping the engine
    /// had before Tracks had a midi_in at all. Nothing audible changes for a
    /// user who never opens the Track page.
    void ResetRouting() {
        for (uint8_t t = 0; t < kNumTracks; ++t) {
            tracks_[t].midi_in = static_cast<uint8_t>(t + 1);
        }
    }

    /**
     * Tracks that should hear a note-on arriving on MIDI `channel` (0-based).
     *
     * Fan-out, not a lookup: several Tracks may listen on one channel, which
     * is what makes a layer. Writes up to `max` track indices into `out` and
     * returns how many. Main loop only - the note handler runs there, not in
     * the audio callback (§2.2).
     */
    uint8_t TracksForMidiChannel(uint8_t channel, uint8_t* out, uint8_t max) const {
        uint8_t count = 0;
        for (uint8_t t = 0; t < kNumTracks && count < max; ++t) {
            if (WaveX::Protocol::TrackAcceptsMidiChannel(tracks_[t].midi_in, channel)) {
                out[count++] = t;
            }
        }
        return count;
    }

    // Resolves a note through the Track's Voice only (the first ref); the engine
    // plays notes from the prepared Preset map (SequencerVoiceMap), not this.
    uint8_t ResolveNote(uint8_t track,
                        uint8_t note,
                        uint8_t velocity,
                        const SampleResolver& resolver,
                        VoiceTriggerParams* out,
                        uint8_t max) const {
        if (track >= kNumTracks)
            return 0;
        return ResolveNoteOn(VoiceSoundAt(track), track, note, velocity, resolver, out, max);
    }

   private:
    struct Track tracks_[kNumTracks];
    VoicePool* voices_;
    PresetPool* presets_;
    inline static const Voice empty_{};  // origin None; not a working sound and never persisted
};

}  // namespace AudioEngine
}  // namespace WaveX
