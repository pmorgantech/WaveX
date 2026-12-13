#pragma once

// Immutable prepared keys: foreground alone resolves Pool references, Preset
// flattening and tuning. A Track's prepared keys are the zones of every ref of
// its Preset (Voice/Preset roadmap Stage 6a), each intersected with the ref's
// key and velocity window, in ref order, so a note's first kMaxLayerTriggers
// matches are "refs taken in order". Single-kit Presets keep a compact
// one-key-per-pad index; every other Preset scans up to kMaxPresetKeys compact
// keys. The callback copies at most four prepared triggers. It never reads
// foreground Voices, Presets or the Pool.
#include "audio/voice.hpp"
#include "sequencer/pattern.hpp"

namespace WaveX {
namespace AudioEngine {

struct SequencerVoiceMap {
    static_assert(Sequencer::kMaxTracks == kNumTracks, "Pattern rows address Tracks");
    struct Key {
        uint8_t key_lo = 0, key_hi = 0, vel_lo = 1, vel_hi = 127, flags = 0;
        bool drum = false;
        uint8_t channels = 1, choke = 0;
        uint8_t clocked = 0;  // variable-clock budget units (VoiceManager::ClockedUnits)
        // Kit pad allocation (drum Voices only).
        uint8_t pad_limit = 0, steal = 0;
        bool kit = false, protect = false;
        // Preset ref (layer) this key came from, and the zone's own velocity
        // span: vel_lo/vel_hi are the match window (zone x ref), the fade
        // ramps still run across the zone's span.
        uint8_t layer = 0, fade_lo = 1, fade_hi = 127;
        Allocation::Policy policy;  // the key's Voice policy (a Track override wins)
        // Resolved choked-by group (0 = never) and the zone's round-robin turn
        // and random window (Zone::seq_length..rand_hi).
        uint8_t choked_by = 0;
        uint8_t seq_length = 1, seq_position = 1, rand_lo = 0, rand_hi = 255;
    };
    // Resolves a Preset ref's Voice Pool slot to its Voice (null for an empty
    // slot). Foreground only; a function pointer so tests need no 600 KB pool.
    struct VoiceSource {
        const void* ctx = nullptr;
        const Voice* (*get)(const void*, uint8_t) = nullptr;
        const Voice* Get(uint8_t slot) const { return get ? get(ctx, slot) : nullptr; }
        static VoiceSource Of(const VoicePool& pool) {
            return {&pool, [](const void* context, uint8_t slot) -> const Voice* {
                        const auto& voices = *static_cast<const VoicePool*>(context);
                        return slot < VoicePool::kCapacity && voices.At(slot).id
                                   ? &voices.At(slot).sound
                                   : nullptr;
                    }};
        }
    };
    // A small lookup window, not a limit on supported note ranges or keys.
    static constexpr uint8_t kDirectDrumKeys = 16;
    static constexpr uint8_t kNoZone = 0xFF;
    static_assert(kMaxPresetKeys < kNoZone, "key indices stay below the none sentinel");
    struct PreparedOscillator {
        uint8_t count = 0;
        bool direct_drum = false;
        bool round_robin = false;  // some key has a sequence turn or random window
        uint8_t drum_base = 0;
        uint8_t drum_zones[kDirectDrumKeys]{};
        Key keys[kMaxPresetKeys]{};
        VoiceTriggerParams zones[kMaxPresetKeys]{};
    };
    // The base holds the Track's flattened prepared keys.
    struct PreparedTrack : PreparedOscillator {
        uint64_t revision = 0;  // foreground cache identity, not callback state
        // Bumped only when what round-robin turns depend on changes (TurnLayout):
        // a filter or envelope edit republishes the keys but keeps the turns.
        uint64_t layout_revision = 0;
        uint64_t layout = 0;  // TurnLayout() of the keys as last prepared
        // The Track override when one is set, else the first key's Voice policy
        // (a summary for the Mono mask; Describe picks the matching key's).
        Allocation::Policy policy;
        bool override_policy = false;
        Arp::Config arp;
        bool keyboard = true;  // Preset::type == Melodic (or no Preset)
    };
    PreparedTrack tracks[kNumTracks]{};

    // Tracks whose bound Preset is a drum Preset. The sequencer plays, records
    // and shows these rows as pad hits; every other row plays note lanes. This
    // is the one place the row kind is decided in the engine.
    uint16_t DrumTracks() const {
        uint16_t mask = 0;
        for (uint8_t t = 0; t < kNumTracks; ++t)
            if (!tracks[t].keyboard)
                mask |= static_cast<uint16_t>(1u << t);
        return mask;
    }

    // Flattens `preset` into Track `track`'s prepared keys. Returns false when
    // the flattened keys exceeded kMaxPresetKeys: the first kMaxPresetKeys are
    // kept and the rest dropped. Edits and assignments refuse such Presets
    // before they get here (FlattenedKeyCount), so this only reports a Voice
    // that grew a zone under an already-assigned Preset. A null Preset leaves
    // the Track with no keys (every note on it drops).
    bool PrepareTrack(uint8_t track,
                      const Preset* preset,
                      const VoiceSource& voices,
                      const SampleResolver& resolver,
                      const Arp::Config& arp = {},
                      const Allocation::Override& allocation = {}) {
        if (track >= kNumTracks)
            return true;
        auto& dest = tracks[track];
        ++dest.revision;
        dest.arp = arp;
        dest.keyboard = !preset || preset->type == PresetType::Melodic;
        dest.override_policy = !allocation.inherit;
        dest.policy = allocation.inherit ? Allocation::Policy{} : allocation.policy;
        const bool complete = PrepareKeys(dest, preset, voices, resolver, track);
        NoteLayout(dest);
        if (!dest.override_policy && preset) {
            // The summary is the first ref's Voice policy even when none of its
            // zones resolve, so the Track's sound policy reads back.
            for (uint8_t r = 0; r < preset->count && r < kMaxPresetRefs; ++r)
                if (const Voice* first = voices.Get(preset->refs[r].voice)) {
                    dest.policy = first->allocation;
                    break;
                }
        }
        return complete;
    }

    static bool PrepareKeys(PreparedOscillator& dest,
                            const Preset* preset,
                            const VoiceSource& voices,
                            const SampleResolver& resolver,
                            uint8_t track) {
        dest.count = 0;
        dest.direct_drum = false;
        dest.round_robin = false;
        if (!preset)
            return true;
        uint8_t contributing = 0;
        bool single_kit = false;
        for (uint8_t r = 0; r < preset->count && r < kMaxPresetRefs; ++r) {
            const VoiceRef& ref = preset->refs[r];
            const Voice* found = voices.Get(ref.voice);
            if (!found || found->origin == VoiceOrigin::None)
                continue;
            const Voice& voice = *found;
            const auto before = dest.count;
            for (const auto& zone: voice.osc.zones) {
                if (!zone.in_use)
                    continue;
                const uint8_t key_lo = std::max(zone.key_lo, ref.key_lo);
                const uint8_t key_hi = std::min(zone.key_hi, ref.key_hi);
                const uint8_t vel_lo = std::max(zone.vel_lo, ref.vel_lo);
                const uint8_t vel_hi = std::min(zone.vel_hi, ref.vel_hi);
                if (key_lo > key_hi || vel_lo > vel_hi)
                    continue;
                const auto sample = resolver.Get(zone.sample_id);
                if (!sample.valid())
                    continue;
                if (dest.count == kMaxPresetKeys)
                    return false;
                const auto index = dest.count++;
                auto& key = dest.keys[index];
                key = {key_lo,
                       key_hi,
                       vel_lo,
                       vel_hi,
                       zone.flags,
                       voice.mode == VoiceMode::Drum || !voice.osc.keytrack};
                key.layer = r;
                key.fade_lo = zone.vel_lo;
                key.fade_hi = zone.vel_hi;
                key.policy = voice.allocation;
                dest.zones[index] =
                    PrepareZoneTrigger(voice, zone, sample, track, zone.root_note, 127);
                auto& trigger = dest.zones[index];
                FoldRef(trigger, ref, *preset);
                trigger.layer = r;
                key.channels = trigger.channels == 2 && !trigger.mono &&
                                       trigger.channel_mode == Protocol::SAMPLE_CH_AS_RECORDED
                                   ? 2
                                   : 1;
                key.clocked = static_cast<uint8_t>(
                    Audio::Playback::ClockedCost(
                        Audio::Playback::Valid(trigger.playback) ? trigger.playback : 0) *
                    key.channels);
                key.choke = trigger.choke_group;
                key.kit = trigger.drum;
                key.pad_limit = trigger.pad_limit;
                key.steal = trigger.steal_group;
                key.protect = trigger.protect;
                key.choked_by = ResolveChokedBy(trigger.choke_group, trigger.choked_by);
                key.seq_length = zone.seq_length ? zone.seq_length : 1;
                key.seq_position = zone.seq_position;
                key.rand_lo = zone.rand_lo;
                key.rand_hi = zone.rand_hi;
                dest.round_robin = dest.round_robin || key.seq_length > 1 || key.rand_lo != 0 ||
                                   key.rand_hi != 255;
            }
            if (dest.count != before) {
                ++contributing;
                single_kit = voice.mode == VoiceMode::Drum;
            }
        }
        // Derive only for a single-kit Preset whose every prepared key owns one
        // distinct note in a compact window; multi-ref Presets (layers, splits,
        // several kits) keep ordered scanning. Velocity bounds/fades still use
        // the key.
        if (contributing != 1 || !single_kit || dest.count == 0)
            return true;
        uint8_t low = 127, high = 0;
        for (uint8_t i = 0; i < dest.count; ++i) {
            const auto& key = dest.keys[i];
            if (key.key_lo != key.key_hi)
                return true;
            low = key.key_lo < low ? key.key_lo : low;
            high = key.key_hi > high ? key.key_hi : high;
        }
        if (high - low >= kDirectDrumKeys)
            return true;
        for (auto& index: dest.drum_zones)
            index = kNoZone;
        for (uint8_t i = 0; i < dest.count; ++i) {
            auto& index = dest.drum_zones[dest.keys[i].key_lo - low];
            if (index != kNoZone)
                return true;  // layers and velocity splits retain ordered scanning
            index = i;
        }
        dest.drum_base = low;
        dest.direct_drum = true;
        return true;
    }

    // Ref volume and the Preset master fold into the trigger gain; the ref pan
    // offset into both pans (zone_pan survives live Voice edits); ref tune and
    // Preset transpose into both pitch ratios (dry_pitch_ratio survives them).
    static void FoldRef(VoiceTriggerParams& p, const VoiceRef& ref, const Preset& preset) {
        p.gain_mul *= ref.volume * preset.master_volume;
        p.pan += ref.pan;
        p.zone_pan += ref.pan;
        const float tune = TuneRatioSemitones(static_cast<float>(ref.coarse_tune) +
                                              static_cast<float>(preset.transpose) +
                                              static_cast<float>(ref.fine_tune) / 100.0f);
        p.pitch_ratio_mul *= tune;
        p.dry_pitch_ratio *= tune;
    }

    // Indices borrow the acquired immutable map for this callback only. No
    // sample/DSP copies or velocity-fade arithmetic are needed for admission.
    struct Selection {
        uint8_t track = 0, note = 0, velocity = 0, count = 0;
        uint8_t zones[kMaxLayerTriggers]{};
    };

    // Callback-owned round-robin state, shared by sequencer and live notes so a
    // Track's turns advance whichever plays it. Not part of the immutable map:
    // a Track's turns restart when its key layout changes (layout_revision).
    struct RoundRobin {
        uint64_t revision[kNumTracks]{};
        uint8_t turns[kNumTracks][kMaxPresetKeys]{};
        uint32_t seed = 0x2545F491u;
        uint8_t Draw() {  // xorshift32, one draw per note (SFZ lorand/hirand)
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            return static_cast<uint8_t>(seed >> 24);
        }
    };

    // Without `round_robin` state every key plays as on its first turn with a
    // zero draw, which is what a stateless resolver plays (Zone::FirstTurn).
    WAVEX_ITCM_CODE_NAMED("resolve.Select")
    Selection Select(uint8_t track,
                     uint8_t note,
                     uint8_t velocity,
                     uint8_t max = kMaxLayerTriggers,
                     RoundRobin* round_robin = nullptr) const {
        if (track >= kNumTracks)
            return {};
        const auto& source = tracks[track];
        if (!source.round_robin || !round_robin)
            return SelectFrom(source, track, note, velocity, max);
        auto& state = *round_robin;
        if (state.revision[track] != source.layout_revision) {
            for (auto& turn: state.turns[track])
                turn = 0;
            state.revision[track] = source.layout_revision;
        }
        return SelectFrom(source, track, note, velocity, max, state.turns[track], state.Draw());
    }
    [[gnu::always_inline]] static inline Selection SelectFrom(const PreparedOscillator& source,
                                                              uint8_t track,
                                                              uint8_t note,
                                                              uint8_t velocity,
                                                              uint8_t max = kMaxLayerTriggers,
                                                              uint8_t* turns = nullptr,
                                                              uint8_t draw = 0) {
        Selection selected;
        if (note > 127 || velocity == 0 || velocity > 127)
            return selected;
        selected.track = track;
        selected.note = note;
        selected.velocity = velocity;
        max = std::min(max, kMaxLayerTriggers);
        for (auto& index: selected.zones)
            index = kNoZone;
        uint8_t begin = 0, end = std::min(source.count, kMaxPresetKeys);
        if (source.direct_drum) {
            if (note < source.drum_base || note - source.drum_base >= kDirectDrumKeys)
                return selected;
            begin = source.drum_zones[note - source.drum_base];
            if (begin >= end)
                return selected;
            end = begin + 1;
        }
        uint8_t count = 0;
        for (uint8_t i = begin; i < end && count < max; ++i) {
            const auto& key = source.keys[i];
            if (note < key.key_lo || note > key.key_hi || velocity < key.vel_lo ||
                velocity > key.vel_hi)
                continue;
            // Matching keys past the layer cap are not reached, so their turns
            // do not advance; a round-robin set stays within kMaxLayerTriggers.
            if (source.round_robin && !OnTurn(key, turns ? turns + i : nullptr, draw))
                continue;
            selected.zones[count++] = i;
        }
        selected.count = count;
        return selected;
    }

    TriggerDescription Describe(const Selection& selected) const {
        TriggerDescription result;
        result.track = selected.track;
        const auto& prepared = tracks[selected.track];
        // Track override if set, else the first matching ref's Voice policy.
        result.policy = prepared.override_policy || !selected.count
                            ? prepared.policy
                            : prepared.keys[selected.zones[0]].policy;
        result.count = selected.count;
        for (uint8_t i = 0; i < selected.count; ++i) {
            const auto& key = tracks[selected.track].keys[selected.zones[i]];
            auto& layer = result.layers[i];
            layer.channels = key.channels;
            layer.clocked = key.clocked;
            layer.choke = key.choke;
            layer.choked_by = key.choked_by;
            result.pad.protect = result.pad.protect || key.protect;
        }
        if (selected.count) {
            const auto& first = tracks[selected.track].keys[selected.zones[0]];
            if (first.kit)
                result.pad.id = static_cast<uint8_t>(selected.note + 1);
            result.pad.steal = first.steal;
            result.pad_limit = first.pad_limit;
        }
        return result;
    }

    WAVEX_ITCM_CODE_NAMED("resolve.Materialize")
    void Materialize(const Selection& selected, uint8_t layer, VoiceTriggerParams& out) const {
        MaterializeFrom(tracks[selected.track], selected, layer, out);
    }
    [[gnu::always_inline]] static inline void MaterializeFrom(const PreparedOscillator& source,
                                                              const Selection& selected,
                                                              uint8_t layer,
                                                              VoiceTriggerParams& out) {
        CALLBACK_DETAIL_SCOPE(Materialize);
        const auto index = selected.zones[layer];
        const auto& key = source.keys[index];
        out = source.zones[index];
        ApplyNote(out, key, selected.note);
        out.trigger_note = selected.note;
        out.velocity = selected.velocity;
        out.gain_mul *= FadeGain(key, selected.velocity);
    }

    uint8_t Resolve(uint8_t track,
                    uint8_t note,
                    uint8_t velocity,
                    VoiceTriggerParams* out,
                    uint8_t max = kMaxLayerTriggers) const {
        if (!out)
            return 0;
        const auto selected = Select(track, note, velocity, max);
        for (uint8_t i = 0; i < selected.count; ++i)
            Materialize(selected, i, out[i]);
        return selected.count;
    }

   private:
    // SFZ: a key outside the draw's random window does not play and takes no
    // turn; inside it, the key's sequence advances and it plays on its turn.
    [[gnu::always_inline]] static inline bool OnTurn(const Key& key, uint8_t* turn, uint8_t draw) {
        if (draw < key.rand_lo || (key.rand_hi != 255 && draw >= key.rand_hi))
            return false;
        if (key.seq_length <= 1)
            return true;
        const uint8_t current = turn ? *turn : 0;
        if (turn)
            *turn = current + 1 >= key.seq_length ? 0 : static_cast<uint8_t>(current + 1);
        return current == key.seq_position - 1;
    }
    static void ApplyNote(VoiceSampleParams& p, const Key& key, uint8_t note) {
        p.note = key.drum ? p.root_note : note;
        p.key_note = p.drum ? p.root_note : note;
    }
    static float FadeGain(const Key& key, uint8_t velocity) {
        Zone fade;
        fade.vel_lo = key.fade_lo;
        fade.vel_hi = key.fade_hi;
        fade.flags = key.flags;
        return VelocityXfadeGain(fade, velocity);
    }

   public:
    // Foreground sparse copy: unused capacity is not live state. Copying all
    // 2048 key slots on every cutoff edit needlessly churns the SDRAM/cache
    // shared with audio. Per-Track revisions skip unchanged rows when a
    // mailbox slot is reused; PrepareTrack/Revoke are the foreground writers.
    // Counts hide old capacity in reused mailbox slots.
    void CopyLiveFrom(const SequencerVoiceMap& source) {
        for (uint8_t track = 0; track < kNumTracks; ++track) {
            auto& dest = tracks[track];
            const auto& src = source.tracks[track];
            if (src.revision != 0 && dest.revision == src.revision)
                continue;
            dest.revision = src.revision;
            dest.layout_revision = src.layout_revision;
            dest.layout = src.layout;
            dest.policy = src.policy;
            dest.override_policy = src.override_policy;
            dest.arp = src.arp;
            dest.keyboard = src.keyboard;
            CopyOscillator(dest, src);
        }
    }

    static void CopyOscillator(PreparedOscillator& dest, const PreparedOscillator& src) {
        dest.count = src.count < kMaxPresetKeys ? src.count : kMaxPresetKeys;
        dest.direct_drum = src.direct_drum;
        dest.round_robin = src.round_robin;
        dest.drum_base = src.drum_base;
        if (src.direct_drum)
            for (uint8_t i = 0; i < kDirectDrumKeys; ++i)
                dest.drum_zones[i] = src.drum_zones[i];
        for (uint8_t i = 0; i < dest.count; ++i) {
            dest.keys[i] = src.keys[i];
            dest.zones[i] = src.zones[i];
        }
    }

    void Revoke(uint16_t mask) {
        for (uint8_t track = 0; track < kNumTracks; ++track)
            if ((mask & (1u << track)) && tracks[track].count != 0) {
                ++tracks[track].revision;
                tracks[track].count = 0;
                NoteLayout(tracks[track]);
            }
    }

    // FNV-1a over everything Select's turn state depends on: key order, note
    // and velocity windows, sequence length/position and random window.
    // Sound parameters (filter, envelope, gain, tuning) are left out.
    static uint64_t TurnLayout(const PreparedOscillator& prepared) {
        uint64_t hash = 0xcbf29ce484222325ull;
        const auto mix = [&hash](uint8_t byte) {
            hash ^= byte;
            hash *= 0x100000001b3ull;
        };
        mix(prepared.count);
        mix(prepared.direct_drum);
        mix(prepared.drum_base);
        for (uint8_t i = 0; i < prepared.count && i < kMaxPresetKeys; ++i) {
            const auto& key = prepared.keys[i];
            for (uint8_t byte: {key.key_lo,
                                key.key_hi,
                                key.vel_lo,
                                key.vel_hi,
                                key.seq_length,
                                key.seq_position,
                                key.rand_lo,
                                key.rand_hi})
                mix(byte);
        }
        return hash;
    }
    static void NoteLayout(PreparedTrack& track) {
        const uint64_t layout = TurnLayout(track);
        if (layout != track.layout) {
            track.layout = layout;
            ++track.layout_revision;
        }
    }
};

}  // namespace AudioEngine
}  // namespace WaveX
