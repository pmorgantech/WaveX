#pragma once

// Between the `.wxv` document (`shared/wxv/wxv.hpp`) and the engine's
// Voice (`voice.hpp`) - the two directions a Load and a Save need.
//
// They are deliberately different models and this is the seam:
//
// - A stored Zone names its Sample by **card path**; an engine Zone names it
//   by **Pool id**, which is a slot in this boot's registry and means nothing
//   across a power cycle. So loading produces paths for the loader to admit
//   to the Pool, and saving asks a resolver to name each id.
// - A stored Zone carries an explicit `index`; the engine's zone array is
//   sparse. Preserving the index is what keeps "pad 5" pad 5 across a save
//   that wrote only three zones.
// - The map and all defined Voice parameter fields have an engine
//   home, even while their render/edit adapters are being completed. Editing
//   one supported field must not discard another field on save.

#include "sfz_import.hpp"
#include "voice.hpp"
#include "wxv/wxv.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace WaveX {
namespace AudioEngine {

// The file format and the wire each state the path bound for their own
// layering reasons (wxv.hpp explains why it does not include protocol.h).
// This is the one place that sees both, so it is where they are held
// together: a sample the wire can load must be one the file can name.
static_assert(Wxv::kPathBytes == Protocol::BROWSE_PATH_MAX,
              "the .wxv path bound and the wire path bound must agree");
static_assert(Sfz::kMaxPath == Protocol::BROWSE_PATH_MAX,
              "the SFZ importer's resolved-path bound must agree too");

namespace VoiceMap {

/**
 * Which parser a path gets.
 *
 * An `.sfz` is an IMPORT FORMAT for a Voice, not a different kind of
 * thing (track-and-patch-model.md §3.3): both parsers produce the same
 * MappedVoice and hand it to the same loader back half. Anything that is
 * not `.sfz` is treated as `.wxv`, so a file the browser offered is attempted
 * rather than refused over a spelling - the reader rejects it by content
 * (magic, file type, version) if it really is something else, which is a
 * better answer than "unknown extension".
 *
 * Case-insensitive: cards written on other machines carry `.SFZ`.
 */
inline bool PathIsSfz(const char* path) {
    if (!path)
        return false;
    const size_t n = std::strlen(path);
    if (n < 4)
        return false;
    const char* ext = path + n - 4;
    return ext[0] == '.' && (ext[1] == 's' || ext[1] == 'S') && (ext[2] == 'f' || ext[2] == 'F') &&
           (ext[3] == 'z' || ext[3] == 'Z');
}

/// Names a zone's Sample by card path for a Save. Returning false fails the
/// save: a zone whose Sample cannot be named would be silently unloadable,
/// which is worse than not saving at all.
struct SamplePathResolver {
    const void* ctx = nullptr;
    bool (*resolve)(const void* ctx, uint16_t sample_id, char* out, size_t out_len) = nullptr;
};

/**
 * `.wxv` document -> engine Voice + the sample paths to admit.
 *
 * Zones land at their stored `index`, so a sparse map survives a round trip.
 * `sample_id` is left 0: the loader sets it when the path is admitted to the
 * Pool, and inventing one here would be a number that resolves to whatever
 * happens to occupy that slot.
 *
 * `document_path` is where the document was read from. A zone path is either
 * absolute (a library sample referenced in place) or, after "Save with
 * samples", relative to the document (`<name>/<file>`); relative paths
 * resolve against it by the rule the SFZ importer applies to `sample=`. A
 * document with no location (one nested in a Bank) passes null and its paths
 * are taken as written. A path that does not fit resolves to empty, which the
 * loader reports as a missing sample.
 */
inline void FromFile(const Wxv::VoiceFile& doc,
                     Sfz::MappedVoice& out,
                     const char* document_path = nullptr) {
    WaveX::ReconstructInPlace(out);  // both maps/paths: never a stack temporary
    out.voice.origin = VoiceOrigin::Built;
    out.voice.mode = doc.mode == Wxv::Mode::Drum ? VoiceMode::Drum : VoiceMode::Keyboard;
    std::memcpy(out.voice.name, doc.name, kVoiceNameBytes);
    out.voice.name[kVoiceNameBytes - 1] = '\0';

    out.voice.filter.type = static_cast<uint8_t>(doc.filter.type);
    out.voice.filter.topology = static_cast<uint8_t>(doc.filter.topology);
    out.voice.filter.slope = static_cast<uint8_t>(doc.filter.slope);
    out.voice.filter.drive = doc.filter.drive;
    out.voice.filter.cutoff_hz = doc.filter.cutoff_hz;
    out.voice.filter.resonance = doc.filter.resonance;
    out.voice.filter.keytrack = doc.filter.keytrack;
    out.voice.filter.env2_amount = doc.filter.env2_amount;
    out.voice.tags = doc.tags;
    out.voice.transpose = doc.transpose;
    out.voice.fine_tune = doc.fine_tune;
    out.voice.trim_gain = doc.trim_gain;
    out.voice.trim_pan = doc.trim_pan;
    out.voice.output = doc.output;
    out.voice.poly_mode = doc.poly_mode;
    out.voice.allocation = doc.allocation;
    out.voice.velocity_curve = doc.amp.velocity_curve;
    for (uint8_t e = 0; e < 3; ++e) {
        out.voice.env[e].attack_s = doc.env[e].attack_s;
        out.voice.env[e].decay_s = doc.env[e].decay_s;
        out.voice.env[e].sustain = doc.env[e].sustain;
        out.voice.env[e].release_s = doc.env[e].release_s;
    }
    // Legacy WXV arp chunks are readable, but never enable Track performance.
    for (uint8_t i = 0; i < 2; ++i) {
        out.voice.lfo[i].wave = doc.lfo[i].wave;
        out.voice.lfo[i].rate_hz = doc.lfo[i].rate_hz;
        out.voice.lfo[i].sync_div = doc.lfo[i].sync_div;
        out.voice.lfo[i].delay_s = doc.lfo[i].delay_s;
        out.voice.lfo[i].fade_s = doc.lfo[i].fade_s;
        out.voice.lfo[i].retrigger = doc.lfo[i].retrigger;
        out.voice.lfo[i].pitch_follow = doc.lfo[i].pitch_follow;
    }

    for (uint8_t i = 0; i < kMaxModSlots; ++i) {
        out.voice.mod_slots[i].source = doc.mod_slots[i].source;
        out.voice.mod_slots[i].dest = doc.mod_slots[i].dest;
        out.voice.mod_slots[i].depth = doc.mod_slots[i].depth;
        out.voice.mod_slots[i].curve = doc.mod_slots[i].curve;
        out.voice.mod_slots[i].flags = doc.mod_slots[i].flags;
    }

    uint8_t highest = 0;
    const Wxv::Oscillator& osc = doc.osc;
    auto& target = out.voice.osc;
    target.level = osc.level;
    target.pan = osc.pan;
    target.coarse_tune = osc.coarse_tune;
    target.fine_tune = osc.fine_tune;
    target.keytrack = osc.keytrack;
    target.mono = osc.mono;
    target.playback = osc.playback;

    for (uint8_t i = 0; i < osc.zone_count && i < Wxv::kMaxZonesPerOsc; ++i) {
        const Wxv::Zone& src = osc.zones[i];
        // A stored index this build cannot hold is dropped rather than
        // wrapped onto another zone, which would overwrite a good one.
        if (src.index >= kMaxZones)
            continue;
        Zone& dst = target.zones[src.index];
        const uint8_t flat = src.index;
        dst.sample_id = 0;
        dst.key_lo = src.key_lo;
        dst.key_hi = src.key_hi;
        dst.vel_lo = src.vel_lo;
        dst.vel_hi = src.vel_hi;
        dst.root_note = src.root_note;
        dst.coarse_tune = src.coarse_tune;
        dst.fine_tune = src.fine_tune;
        dst.gain = src.gain;
        dst.pan = src.pan;
        dst.start_frame = src.start_frame;
        dst.end_frame = src.end_frame;
        dst.loop_start = src.loop_start;
        dst.loop_end = src.loop_end;
        dst.loop_mode = src.loop_mode;
        dst.choke_group = src.choke_group;
        dst.choked_by = src.choked_by;
        dst.seq_length = src.seq_length;
        dst.seq_position = src.seq_position;
        dst.rand_lo = src.rand_lo;
        dst.rand_hi = src.rand_hi;
        dst.pad_limit = src.pad_limit;
        dst.steal_group = src.steal_group;
        dst.protect = src.protect;
        dst.output_bus = src.output_bus;
        dst.flags = src.flags;
        dst.cutoff_hz = src.cutoff_hz;
        dst.attack_s = src.attack_s;
        dst.decay_s = src.decay_s;
        dst.sustain = src.sustain;
        dst.release_s = src.release_s;
        dst.in_use = true;

        if (!document_path) {
            std::strncpy(out.sample_paths[flat], src.path, Sfz::kMaxPath - 1);
            out.sample_paths[flat][Sfz::kMaxPath - 1] = '\0';
        } else if (!Sfz::detail::ResolvePath(
                       document_path, nullptr, src.path, out.sample_paths[flat], Sfz::kMaxPath)) {
            out.sample_paths[flat][0] = '\0';
        }
        if (flat >= highest)
            highest = static_cast<uint8_t>(flat + 1);
    }
    // zone_count is "how far into the sparse array the live zones reach", the
    // same meaning the SFZ importer gives it, not "how many are in use".
    out.zone_count = highest;
}

/**
 * Engine Voice -> `.wxv` document, ready to write.
 *
 * Returns false if a zone's Sample cannot be named; the caller must not
 * write a partial document (write to a temporary and rename - see
 * offline-sample-editing.md §2).
 *
 */
inline bool ToFile(const Voice& voice, const SamplePathResolver& resolver, Wxv::VoiceFile& doc) {
    std::memcpy(doc.name, voice.name, kVoiceNameBytes);
    doc.name[Wxv::kNameBytes - 1] = '\0';
    doc.mode = voice.mode == VoiceMode::Drum ? Wxv::Mode::Drum : Wxv::Mode::Keyboard;

    doc.filter.type = static_cast<Wxv::FilterType>(voice.filter.type);
    static_assert(
        static_cast<uint8_t>(Wxv::FilterTopology::Ladder) == Protocol::VOICE_FILTER_TOPOLOGY_LADDER,
        "the file byte is the wire byte");
    doc.filter.topology = static_cast<Wxv::FilterTopology>(voice.filter.topology);
    static_assert(static_cast<uint8_t>(Wxv::FilterSlope::Db24) == Protocol::VOICE_FILTER_SLOPE_24,
                  "the file slope byte is the wire byte");
    doc.filter.slope = static_cast<Wxv::FilterSlope>(voice.filter.slope);
    doc.filter.drive = voice.filter.drive;
    doc.filter.cutoff_hz = voice.filter.cutoff_hz;
    doc.filter.resonance = voice.filter.resonance;

    doc.filter.keytrack = voice.filter.keytrack;
    doc.filter.env2_amount = voice.filter.env2_amount;
    doc.tags = voice.tags;
    doc.transpose = voice.transpose;
    doc.fine_tune = voice.fine_tune;
    doc.trim_gain = voice.trim_gain;
    doc.trim_pan = voice.trim_pan;
    doc.output = voice.output;
    doc.poly_mode = voice.poly_mode;
    doc.allocation = voice.allocation;
    doc.amp.velocity_curve = voice.velocity_curve;
    for (uint8_t e = 0; e < 3; ++e) {
        doc.env[e].attack_s = voice.env[e].attack_s;
        doc.env[e].decay_s = voice.env[e].decay_s;
        doc.env[e].sustain = voice.env[e].sustain;
        doc.env[e].release_s = voice.env[e].release_s;
    }
    for (uint8_t i = 0; i < 2; ++i) {
        doc.lfo[i].wave = voice.lfo[i].wave;
        doc.lfo[i].rate_hz = voice.lfo[i].rate_hz;
        doc.lfo[i].sync_div = voice.lfo[i].sync_div;
        doc.lfo[i].delay_s = voice.lfo[i].delay_s;
        doc.lfo[i].fade_s = voice.lfo[i].fade_s;
        doc.lfo[i].retrigger = voice.lfo[i].retrigger;
        doc.lfo[i].pitch_follow = voice.lfo[i].pitch_follow;
    }

    for (uint8_t i = 0; i < kMaxModSlots; ++i) {
        doc.mod_slots[i].source = voice.mod_slots[i].source;
        doc.mod_slots[i].dest = voice.mod_slots[i].dest;
        doc.mod_slots[i].depth = voice.mod_slots[i].depth;
        doc.mod_slots[i].curve = voice.mod_slots[i].curve;
        doc.mod_slots[i].flags = voice.mod_slots[i].flags;
    }

    Wxv::Oscillator& osc = doc.osc;
    const auto& source = voice.osc;
    osc.level = source.level;
    osc.pan = source.pan;
    osc.coarse_tune = source.coarse_tune;
    osc.fine_tune = source.fine_tune;
    osc.keytrack = source.keytrack;
    osc.mono = source.mono;
    osc.playback = source.playback;

    osc.zone_count = 0;
    for (uint8_t z = 0; z < kMaxZones; ++z) {
        const Zone& src = source.zones[z];
        if (!src.in_use)
            continue;
        if (osc.zone_count >= Wxv::kMaxZonesPerOsc)
            break;
        Wxv::Zone& dst = osc.zones[osc.zone_count];
        dst = Wxv::Zone{};
        dst.index = z;  // the whole point: pad 5 stays pad 5
        if (!resolver.resolve ||
            !resolver.resolve(resolver.ctx, src.sample_id, dst.path, sizeof(dst.path)))
            return false;
        dst.key_lo = src.key_lo;
        dst.key_hi = src.key_hi;
        dst.vel_lo = src.vel_lo;
        dst.vel_hi = src.vel_hi;
        dst.root_note = src.root_note;
        dst.coarse_tune = src.coarse_tune;
        dst.fine_tune = src.fine_tune;
        dst.gain = src.gain;
        dst.pan = src.pan;
        dst.start_frame = src.start_frame;
        dst.end_frame = src.end_frame;
        dst.loop_start = src.loop_start;
        dst.loop_end = src.loop_end;
        dst.loop_mode = src.loop_mode;
        dst.choke_group = src.choke_group;
        dst.choked_by = src.choked_by;
        dst.seq_length = src.seq_length;
        dst.seq_position = src.seq_position;
        dst.rand_lo = src.rand_lo;
        dst.rand_hi = src.rand_hi;
        dst.pad_limit = src.pad_limit;
        dst.steal_group = src.steal_group;
        dst.protect = src.protect;
        dst.output_bus = src.output_bus;
        dst.flags = src.flags;
        dst.cutoff_hz = src.cutoff_hz;
        dst.attack_s = src.attack_s;
        dst.decay_s = src.decay_s;
        dst.sustain = src.sustain;
        dst.release_s = src.release_s;
        ++osc.zone_count;
    }
    return true;
}

}  // namespace VoiceMap
}  // namespace AudioEngine
}  // namespace WaveX
