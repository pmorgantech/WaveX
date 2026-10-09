#pragma once

// Project file codec. Foreground-only; explicit little-endian records.
// The caller owns private transaction scratch and publishes only after Done.
#include "sequencer/project_data.hpp"
#include "wxcf/pattern_file.hpp"
#include <cmath>
#include <cstring>

namespace WaveX {
namespace ProjectFile {
using PatternFile::Result;
using namespace Sequencer;
constexpr uint16_t kFileType = 6;
// 3.0: the stored-format reset (Voice/Preset roadmap Stage 3). Projects written
// before it (2.0 and 2.1, with their retired Bank Select map and 32-slot Voice
// table) are refused, never converted, and the user recreates them.
// 3.1: embedded Patterns use the 2.0 step record (pad masks and per-pad
// velocities, no per-row melodic flag; Voice/Preset roadmap Stage 4). 3.0
// Projects are refused, never converted.
// 3.2: Tracks bind Preset slots and the Preset Pool is stored (Voice/Preset
// roadmap Stage 6a): a Preset mask chunk plus one chunk per used Preset, whose
// refs name Voice Pool slots. 3.1 Projects (Tracks bound to Voices) are refused,
// never converted.
constexpr uint16_t kVersion = 0x0302;
constexpr uint32_t kVoiceMaskBytes = VoiceSlotMask::kWords * 4;
constexpr uint32_t kMaxFileBytes = 8 * 1024 * 1024;
constexpr uint32_t kHeadBytes = 36, kTrackBytes = 20, kPatternPrefixBytes = 44;
constexpr uint32_t kPatternBytes =
    kPatternPrefixBytes + kMaxTracks * kMaxSteps * PatternFile::kStepBytes;
constexpr uint32_t kSongPrefixBytes = 28;
constexpr uint32_t kSceneBytes = 24 + kMaxTracks * 12;
constexpr uint32_t kPresetRefBytes = 16;
constexpr uint32_t kPresetHeadBytes = 40;
constexpr uint32_t kPresetBytes = kPresetHeadBytes + kMaxPresetRefs * kPresetRefBytes;
constexpr uint32_t kPresetMaskBytes = kPresetPoolCapacity / 8;
constexpr uint32_t kSampleEditBytes = 36;
constexpr uint32_t kSampleBytes = Protocol::BROWSE_PATH_MAX + kSampleEditBytes;
static_assert(kVoiceMaskBytes <= kSceneBytes, "Voice mask fits the codec chunk buffer");
static_assert(kPresetBytes <= kSceneBytes && kPresetMaskBytes <= kSceneBytes,
              "Preset records fit the codec chunk buffer");
static_assert(kPresetPoolCapacity % 32 == 0, "Preset mask is whole 32-bit words");

namespace detail {
using Wxcf::detail::ReadU16LE;
using Wxcf::detail::WriteU16LE;
inline void Float(uint8_t* b, float v) {
    uint32_t bits;
    static_assert(sizeof(bits) == sizeof(v), "32-bit file floats");
    std::memcpy(&bits, &v, sizeof(bits));
    Wxcf::detail::WriteU32LE(b, bits);
}
inline float Float(const uint8_t* b) {
    const uint32_t bits = Wxcf::detail::ReadU32LE(b);
    float v;
    std::memcpy(&v, &bits, sizeof(v));
    return v;
}
inline bool Path(const char* path) {
    // An empty path means no Voice/Bank. Never accept truncated or
    // control-character-containing paths as a different file's identity.
    for (size_t i = 0; i < Protocol::BROWSE_PATH_MAX; ++i) {
        const auto c = static_cast<unsigned char>(path[i]);
        if (!c)
            return true;
        if (c < 32 || c == 127)
            return false;
    }
    return false;
}
inline bool Tempo(uint16_t bpm) {
    return bpm >= 2000 && bpm <= 30000;
}
inline bool Gain(float gain) {
    return std::isfinite(gain) && gain >= 0 && gain <= 64;
}
inline bool Head(const Project& p) {
    return PatternFile::ValidName(p.name) && Tempo(p.tempo_bpm_x100) &&
           p.active_pattern < kMaxPatterns &&
           (p.selected_song == kNoSong || p.selected_song < kMaxSongs) &&
           p.clock_source <= Protocol::SEQ_CLOCK_MIDI &&
           p.input_mode <= Protocol::SEQ_INPUT_LIVE_ERASE && p.quantize <= 2 &&
           Protocol::IsValidGlobalLfoSettings(p.global_lfo) && Gain(p.master_gain);
}
inline bool Track(const ProjectTrack& t) {
    return Allocation::Valid(t.allocation.policy) && Arp::Valid(t.arp) &&
           Protocol::TrackMidiInValid(t.midi_in) && t.poly_limit <= 128 && Gain(t.mix.gain) &&
           std::isfinite(t.mix.pan_offset) && t.mix.pan_offset >= -1 && t.mix.pan_offset <= 1;
}
inline bool Scene(const ProjectScene& scene) {
    if (!scene.used)
        return true;
    if (!PatternFile::ValidName(scene.name))
        return false;
    for (const auto& mix: scene.tracks)
        if (!Gain(mix.gain) || !std::isfinite(mix.pan_offset) || mix.pan_offset < -1 ||
            mix.pan_offset > 1)
            return false;
    return true;
}
inline bool Sample(const ProjectSample& s) {
    const auto end = s.end_frame ? s.end_frame : s.total_frames;
    const auto loop_end = s.loop_end ? s.loop_end : end;
    return s.path[0] && Path(s.path) && s.sample_rate && s.total_frames &&
           (s.channels == 1 || s.channels == 2) && s.bits_per_sample == 16 && s.start_frame < end &&
           end <= s.total_frames && s.loop_start >= s.start_frame && s.loop_start < loop_end &&
           loop_end <= end && s.gain_db_x10 >= -240 && s.gain_db_x10 <= 120 &&
           s.channel_mode <= Protocol::SAMPLE_CH_MONO_SUM &&
           s.loop_crossfade_ms <= Protocol::kMaxLoopCrossfadeMs &&
           !(s.preparation_flags & ~Protocol::SAMPLE_META_PERSISTENT_MASK);
}
inline bool UniqueSample(const Project& p, uint16_t index) {
    for (uint16_t i = 0; i < index; ++i)
        if (std::strcmp(p.samples[i].path, p.samples[index].path) == 0)
            return false;
    return true;
}
inline void EncodeSampleEdits(uint8_t* b, const ProjectSample& s) {
    Wxcf::detail::WriteU32LE(b, s.sample_rate);
    Wxcf::detail::WriteU32LE(b + 4, s.total_frames);
    Wxcf::detail::WriteU32LE(b + 8, s.start_frame);
    Wxcf::detail::WriteU32LE(b + 12, s.end_frame);
    Wxcf::detail::WriteU32LE(b + 16, s.loop_start);
    Wxcf::detail::WriteU32LE(b + 20, s.loop_end);
    WriteU16LE(b + 24, static_cast<uint16_t>(s.gain_db_x10));
    WriteU16LE(b + 26, s.fade_in_ms);
    WriteU16LE(b + 28, s.fade_out_ms);
    b[30] = s.channels;
    b[31] = s.bits_per_sample;
    b[32] = s.loop_enabled;
    b[33] = s.channel_mode;
    b[34] = s.loop_crossfade_ms;
    b[35] = s.preparation_flags;
}
inline bool DecodeSampleEdits(const uint8_t* b, ProjectSample& s) {
    s.sample_rate = Wxcf::detail::ReadU32LE(b);
    s.total_frames = Wxcf::detail::ReadU32LE(b + 4);
    s.start_frame = Wxcf::detail::ReadU32LE(b + 8);
    s.end_frame = Wxcf::detail::ReadU32LE(b + 12);
    s.loop_start = Wxcf::detail::ReadU32LE(b + 16);
    s.loop_end = Wxcf::detail::ReadU32LE(b + 20);
    const auto gain = ReadU16LE(b + 24);
    s.gain_db_x10 = static_cast<int16_t>(gain < 32768 ? gain : static_cast<int32_t>(gain) - 65536);
    s.fade_in_ms = ReadU16LE(b + 26);
    s.fade_out_ms = ReadU16LE(b + 28);
    s.channels = b[30];
    s.bits_per_sample = b[31];
    s.loop_enabled = b[32] != 0;
    s.channel_mode = b[33];
    s.loop_crossfade_ms = b[34];
    s.preparation_flags = b[35];
    return b[32] <= 1 && Sample(s);
}
inline VoiceSlotMask VoiceMask(const Project& p) {
    VoiceSlotMask mask;
    for (uint8_t i = 0; i < kVoicePoolCapacity; ++i)
        if (p.voices[i].path[0])
            mask.Set(i);
    return mask;
}
inline bool VoiceLinks(const Project& p) {
    for (const auto& voice: p.voices)
        if (!Path(voice.path))
            return false;
    return true;
}
// A Preset's name is a label: non-empty, terminated, no control characters.
inline bool PresetName(const char (&name)[kPresetNameBytes]) {
    if (!name[0])
        return false;
    for (const char c: name) {
        if (!c)
            return true;
        if (static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) == 127)
            return false;
    }
    return false;
}
inline bool PresetRecord(const ProjectPreset& slot) {
    return !slot.used || (PresetName(slot.preset.name) && PresetCheck::Valid(slot.preset));
}
inline uint32_t PresetMaskWord(const Project& p, uint8_t word) {
    uint32_t bits = 0;
    for (uint8_t i = 0; i < 32; ++i)
        if (p.presets[word * 32 + i].used)
            bits |= uint32_t{1} << i;
    return bits;
}
inline bool PresetLinks(const Project& p) {
    for (const auto& slot: p.presets) {
        if (!PresetRecord(slot))
            return false;
        if (!slot.used)
            continue;
        for (uint8_t i = 0; i < slot.preset.count; ++i)
            if (!p.voices[slot.preset.refs[i].voice].path[0])
                return false;
    }
    for (const auto& track: p.tracks)
        if (track.preset != kNoPreset &&
            (track.preset >= kPresetPoolCapacity || !p.presets[track.preset].used))
            return false;
    return true;
}
inline void EncodePreset(uint8_t* b, const Preset& p) {
    std::memset(b, 0, kPresetBytes);
    std::memcpy(b, p.name, kPresetNameBytes);
    b[24] = p.tags;
    b[25] = static_cast<uint8_t>(p.type);
    b[26] = static_cast<uint8_t>(p.transpose);
    b[27] = p.count;
    Float(b + 28, p.master_volume);
    Float(b + 32, p.effect_send);
    b[36] = p.flags;
    for (uint8_t i = 0; i < p.count; ++i) {
        const auto& r = p.refs[i];
        uint8_t* o = b + kPresetHeadBytes + i * kPresetRefBytes;
        o[0] = r.voice;
        o[1] = r.key_lo;
        o[2] = r.key_hi;
        o[3] = r.vel_lo;
        o[4] = r.vel_hi;
        o[5] = static_cast<uint8_t>(r.coarse_tune);
        o[6] = static_cast<uint8_t>(r.fine_tune);
        Float(o + 8, r.volume);
        Float(o + 12, r.pan);
    }
}
// False for any record the encoder could not have written, including unused
// ref rows that are not all zero.
inline bool DecodePreset(const uint8_t* b, Preset& p) {
    p = Preset{};
    std::memcpy(p.name, b, kPresetNameBytes);
    p.tags = b[24];
    p.type = static_cast<PresetType>(b[25]);
    p.transpose = static_cast<int8_t>(b[26]);
    p.count = b[27];
    p.master_volume = Float(b + 28);
    p.effect_send = Float(b + 32);
    p.flags = b[36];
    if (b[25] > 1 || p.count > kMaxPresetRefs || b[37] || b[38] || b[39])
        return false;
    for (uint8_t i = 0; i < kMaxPresetRefs; ++i) {
        const uint8_t* o = b + kPresetHeadBytes + i * kPresetRefBytes;
        if (i >= p.count) {
            for (uint8_t k = 0; k < kPresetRefBytes; ++k)
                if (o[k])
                    return false;
            continue;
        }
        auto& r = p.refs[i];
        r.voice = o[0];
        r.key_lo = o[1];
        r.key_hi = o[2];
        r.vel_lo = o[3];
        r.vel_hi = o[4];
        r.coarse_tune = static_cast<int8_t>(o[5]);
        r.fine_tune = static_cast<int8_t>(o[6]);
        if (o[7])
            return false;
        r.volume = Float(o + 8);
        r.pan = Float(o + 12);
    }
    return PresetName(p.name) && PresetCheck::Valid(p);
}
inline bool Links(const Project& p) {
    if (!p.patterns[p.active_pattern].used ||
        (p.selected_song != kNoSong && !p.songs[p.selected_song].used))
        return false;
    for (const auto& song: p.songs) {
        if (!song.used)
            continue;
        if (!song.length || song.length > kMaxSongEntries || !PatternFile::ValidName(song.name) ||
            !Tempo(song.tempo_bpm_x100))
            return false;
        for (uint16_t i = 0; i < song.length; ++i)
            if (!song.entries[i].repeats || song.entries[i].pattern >= kMaxPatterns ||
                !p.patterns[song.entries[i].pattern].used)
                return false;
    }
    return true;
}
}  // namespace detail

class Encoder {
   public:
    Encoder(Wxcf::IoContext io, const Project& project) : writer_(io), p_(project) {}
    Result Advance() {
        if (result_ != Result::More)
            return result_;
        uint8_t b[kSceneBytes]{};
        if (phase_ == 0) {
            if (!detail::Head(p_) || !detail::Path(p_.bank_path) || !detail::Links(p_) ||
                p_.sample_count > kMaxProjectSamples || !detail::VoiceLinks(p_) ||
                !detail::PresetLinks(p_))
                return result_ = Result::Invalid;
            for (const auto& scene: p_.scenes)
                if (!detail::Scene(scene))
                    return result_ = Result::Invalid;
            std::memcpy(b, p_.name, sizeof(p_.name));
            detail::WriteU16LE(b + 24, p_.tempo_bpm_x100);
            b[26] = p_.active_pattern;
            b[27] = p_.selected_song;
            b[28] = p_.clock_source;
            b[29] = p_.input_mode;
            b[30] = p_.quantize;
            detail::Float(b + 32, p_.master_gain);
            if (writer_.WriteHeader(kFileType, kVersion, 0) != Wxcf::Result::Ok ||
                !Chunk(1, b, kHeadBytes))
                return result_ = Result::IoError;
            std::memset(b, 0, 8);
            detail::Float(b, p_.global_lfo.rate_hz);
            b[4] = p_.global_lfo.wave;
            b[5] = p_.global_lfo.sync_div;
            b[6] = p_.global_lfo.restart;
            if (!Chunk(4, b, 8))
                return result_ = Result::IoError;
            for (uint8_t t = 0; t < kMaxTracks; ++t) {
                if (!Arp::Valid(p_.tracks[t].arp))
                    return result_ = Result::Invalid;
                std::memcpy(b + t * sizeof(Arp::Config), &p_.tracks[t].arp, sizeof(Arp::Config));
            }
            if (!Chunk(5, b, kMaxTracks * sizeof(Arp::Config)))
                return result_ = Result::IoError;
            ++phase_;
            return result_;
        }
        if (phase_ == 1) {
            if (!Chunk(2, p_.bank_path, Protocol::BROWSE_PATH_MAX))
                return result_ = Result::IoError;
            ++phase_;
            return result_;
        }
        if (phase_ == 2) {
            const auto& t = p_.tracks[index_];
            if (!detail::Track(t))
                return result_ = Result::Invalid;
            b[0] = t.preset;
            b[1] = t.midi_in;
            b[2] = t.poly_limit;
            b[3] = t.priority;
            b[4] = t.program_change;
            detail::Float(b + 8, t.mix.gain);
            detail::Float(b + 12, t.mix.pan_offset);
            b[16] = t.mix.mute;
            b[17] =
                static_cast<uint8_t>(t.allocation.policy.mode) | (t.allocation.inherit ? 0x80 : 0);
            b[18] = t.allocation.policy.limit;
            b[19] = static_cast<uint8_t>(t.allocation.policy.steal);
            if (!Chunk(static_cast<uint16_t>(0x100 + index_), b, kTrackBytes))
                return result_ = Result::IoError;
            if (++index_ == kMaxTracks) {
                index_ = 0;
                ++phase_;
            }
            return result_;
        }
        if (phase_ == 3) {
            if (!record_) {
                while (index_ < kMaxPatterns && !p_.patterns[index_].used)
                    ++index_;
                if (index_ == kMaxPatterns) {
                    index_ = 0;
                    ++phase_;
                    return result_;
                }
                const auto& slot = p_.patterns[index_];
                const auto& pattern = slot.pattern;
                if (!PatternFile::ValidName(slot.name) || !pattern.length ||
                    pattern.length > kMaxSteps || static_cast<uint8_t>(pattern.scale) > 5 ||
                    pattern.swing < 50 || pattern.swing > 75)
                    return result_ = Result::Invalid;
                std::memcpy(b, slot.name, sizeof(slot.name));
                b[24] = pattern.length;
                b[25] = static_cast<uint8_t>(pattern.scale);
                b[26] = pattern.swing;
                for (uint8_t t = 0; t < kMaxTracks; ++t)
                    b[28 + t] = pattern.tracks[t].enabled;
                if (writer_.BeginChunk(static_cast<uint16_t>(0x200 + index_),
                                       kVersion,
                                       kPatternBytes) != Wxcf::Result::Ok ||
                    writer_.WriteData(b, kPatternPrefixBytes) != Wxcf::Result::Ok)
                    return result_ = Result::IoError;
                record_ = 1;
                return result_;
            }
            const auto& step =
                p_.patterns[index_].pattern.tracks[(record_ - 1) / kMaxSteps].steps[(record_ - 1) %
                                                                                    kMaxSteps];
            if (!PatternFile::ValidStep(step))
                return result_ = Result::Invalid;
            PatternFile::EncodeStep(step, b);
            if (writer_.WriteData(b, PatternFile::kStepBytes) != Wxcf::Result::Ok)
                return result_ = Result::IoError;
            if (++record_ > kMaxTracks * kMaxSteps) {
                record_ = 0;
                ++index_;
            }
            return result_;
        }
        if (phase_ == 5) {
            detail::WriteU16LE(b, p_.sample_count);
            if (!Chunk(3, b, 2))
                return result_ = Result::IoError;
            ++phase_;
            return result_;
        }
        if (phase_ == 6) {
            if (index_ == p_.sample_count) {
                index_ = 0;
                ++phase_;
                return result_;
            }
            const auto& sample = p_.samples[index_];
            if (!record_) {
                if (!detail::Sample(sample) || !detail::UniqueSample(p_, index_))
                    return result_ = Result::Invalid;
                if (writer_.BeginChunk(static_cast<uint16_t>(0x1000 + index_),
                                       kVersion,
                                       kSampleBytes) != Wxcf::Result::Ok ||
                    writer_.WriteData(sample.path, sizeof(sample.path)) != Wxcf::Result::Ok)
                    return result_ = Result::IoError;
                record_ = 1;
            } else {
                detail::EncodeSampleEdits(b, sample);
                if (writer_.WriteData(b, kSampleEditBytes) != Wxcf::Result::Ok)
                    return result_ = Result::IoError;
                record_ = 0;
                ++index_;
            }
            return result_;
        }
        if (phase_ == 7) {
            while (index_ < kMaxScenes && !p_.scenes[index_].used)
                ++index_;
            if (index_ == kMaxScenes) {
                index_ = 0;
                ++phase_;
                return result_;
            }
            const auto& scene = p_.scenes[index_];
            if (!detail::Scene(scene))
                return result_ = Result::Invalid;
            std::memcpy(b, scene.name, sizeof(scene.name));
            for (uint8_t t = 0; t < kMaxTracks; ++t) {
                const auto& mix = scene.tracks[t];
                detail::Float(b + 24 + t * 12, mix.gain);
                detail::Float(b + 28 + t * 12, mix.pan_offset);
                b[32 + t * 12] = mix.mute;
            }
            if (!Chunk(static_cast<uint16_t>(0x500 + index_++), b, kSceneBytes))
                return result_ = Result::IoError;
            return result_;
        }
        if (phase_ == 8) {
            const auto mask = detail::VoiceMask(p_);
            for (uint8_t i = 0; i < VoiceSlotMask::kWords; ++i)
                Wxcf::detail::WriteU32LE(b + i * 4, mask.Word(i));
            if (!Chunk(6, b, kVoiceMaskBytes))
                return result_ = Result::IoError;
            ++phase_;
            return result_;
        }
        if (phase_ == 9) {
            while (index_ < kVoicePoolCapacity && !p_.voices[index_].path[0])
                ++index_;
            if (index_ == kVoicePoolCapacity) {
                index_ = 0;
                ++phase_;
                return result_;
            }
            if (!Chunk(static_cast<uint16_t>(0x600 + index_),
                       p_.voices[index_].path,
                       Protocol::BROWSE_PATH_MAX))
                return result_ = Result::IoError;
            ++index_;
            return result_;
        }
        if (phase_ == 10) {
            for (uint8_t i = 0; i < kPresetMaskBytes / 4; ++i)
                Wxcf::detail::WriteU32LE(b + i * 4, detail::PresetMaskWord(p_, i));
            if (!Chunk(7, b, kPresetMaskBytes))
                return result_ = Result::IoError;
            ++phase_;
            return result_;
        }
        if (phase_ == 11) {
            while (index_ < kPresetPoolCapacity && !p_.presets[index_].used)
                ++index_;
            if (index_ == kPresetPoolCapacity)
                return result_ = Result::Done;
            detail::EncodePreset(b, p_.presets[index_].preset);
            if (!Chunk(static_cast<uint16_t>(0x700 + index_), b, kPresetBytes))
                return result_ = Result::IoError;
            ++index_;
            return result_;
        }
        while (index_ < kMaxSongs && !p_.songs[index_].used)
            ++index_;
        if (index_ == kMaxSongs) {
            index_ = 0;
            ++phase_;
            return result_;
        }
        const auto& song = p_.songs[index_];
        if (!record_) {
            std::memcpy(b, song.name, sizeof(song.name));
            detail::WriteU16LE(b + 24, song.tempo_bpm_x100);
            detail::WriteU16LE(b + 26, song.length);
            if (writer_.BeginChunk(static_cast<uint16_t>(0x300 + index_),
                                   kVersion,
                                   kSongPrefixBytes + song.length * 2u) != Wxcf::Result::Ok ||
                writer_.WriteData(b, kSongPrefixBytes) != Wxcf::Result::Ok)
                return result_ = Result::IoError;
            record_ = 1;
            return result_;
        }
        b[0] = song.entries[record_ - 1].pattern;
        b[1] = song.entries[record_ - 1].repeats;
        if (writer_.WriteData(b, 2) != Wxcf::Result::Ok)
            return result_ = Result::IoError;
        if (++record_ > song.length) {
            record_ = 0;
            ++index_;
        }
        return result_;
    }

   private:
    bool Chunk(uint16_t id, const void* bytes, uint32_t size) {
        return writer_.WriteChunk(id, kVersion, bytes, size) == Wxcf::Result::Ok;
    }
    Wxcf::Writer writer_;
    const Project& p_;
    uint16_t index_ = 0, record_ = 0;
    uint8_t phase_ = 0;
    Result result_ = Result::More;
};

class Decoder {
   public:
    Decoder(Wxcf::IoContext io, Project& project) : reader_(io), p_(project) {
        p_.sample_count = 0;
        p_.global_lfo = {};
        for (auto& track: p_.tracks) {
            track.arp = {};
            track.preset = kNoPreset;
        }
        for (auto& voice: p_.voices)
            voice = {};
        for (auto& preset: p_.presets)
            preset = {};
        for (auto& pattern: p_.patterns)
            pattern.used = false;
        for (auto& song: p_.songs)
            song.used = false;
        for (auto& scene: p_.scenes)
            scene = {};
    }
    Result Advance() {
        if (result_ != Result::More)
            return result_;
        if (!started_) {
            uint16_t type = 0, version = 0;
            uint32_t length = 0;
            if (reader_.ReadHeader(type, version, length) != Wxcf::Result::Ok ||
                type != kFileType || version != kVersion || length > kMaxFileBytes)
                return Fail(Result::Invalid);
            started_ = true;
            return result_;
        }
        if (skip_) {
            const uint32_t n = skip_ > 128 ? 128 : skip_;
            if (reader_.SkipPayload(n) != Wxcf::Result::Ok)
                return Fail(Result::IoError);
            skip_ -= n;
            return result_;
        }
        uint8_t b[kSceneBytes]{};
        if (sample_pending_) {
            auto& sample = p_.samples[samples_read_];
            if (!Read(b, kSampleEditBytes))
                return result_;
            if (!detail::DecodeSampleEdits(b, sample) || !detail::UniqueSample(p_, samples_read_))
                return Fail(Result::Invalid);
            ++samples_read_;
            sample_pending_ = false;
            return result_;
        }
        if (record_) {
            if (song_) {
                if (!Read(b, 2))
                    return result_;
                auto& entry = p_.songs[index_].entries[record_ - 1];
                entry.pattern = b[0];
                entry.repeats = b[1];
                if (entry.pattern >= kMaxPatterns || !entry.repeats)
                    return Fail(Result::Invalid);
                if (++record_ > p_.songs[index_].length)
                    record_ = 0;
            } else {
                if (!Read(b, PatternFile::kStepBytes))
                    return result_;
                auto& step = p_.patterns[index_]
                                 .pattern.tracks[(record_ - 1) / kMaxSteps]
                                 .steps[(record_ - 1) % kMaxSteps];
                if (!PatternFile::DecodeStep(b, step))
                    return Fail(Result::Invalid);
                if (++record_ > kMaxTracks * kMaxSteps)
                    record_ = 0;
            }
            return result_;
        }
        Wxcf::ChunkHeader h;
        const auto r = reader_.NextChunkHeader(h);
        if (r == Wxcf::Result::EndOfFile) {
            return result_ = head_ && bank_ && global_lfo_ && arp_ && tracks_ == 0xffff &&
                                     detail::Head(p_) && detail::Links(p_) && samples_head_ &&
                                     samples_read_ == p_.sample_count && voice_head_ &&
                                     voice_mask_ == voices_read_ && detail::VoiceLinks(p_) &&
                                     preset_head_ && PresetMaskMatches() && detail::PresetLinks(p_)
                                 ? Result::Done
                                 : Result::Invalid;
        }
        if (r != Wxcf::Result::Ok)
            return Fail(Result::IoError);
        if (h.payload_len > kMaxFileBytes - 8 || consumed_ > kMaxFileBytes - 8 - h.payload_len)
            return Fail(Result::Invalid);
        consumed_ += 8 + h.payload_len;
        const bool current = h.chunk_version == kVersion;
        if (h.chunk_id == 1) {
            if (head_ || !current || h.payload_len != kHeadBytes)
                return Fail(Result::Invalid);
            if (!Read(b, kHeadBytes))
                return result_;
            std::memcpy(p_.name, b, sizeof(p_.name));
            p_.tempo_bpm_x100 = detail::ReadU16LE(b + 24);
            p_.active_pattern = b[26];
            p_.selected_song = b[27];
            p_.clock_source = b[28];
            p_.input_mode = b[29];
            p_.quantize = b[30];
            p_.master_gain = detail::Float(b + 32);
            if (b[30] > 2 || b[31] || !detail::Head(p_))
                return Fail(Result::Invalid);
            head_ = true;
        } else if (h.chunk_id == 2) {
            if (bank_ || !current || h.payload_len != Protocol::BROWSE_PATH_MAX)
                return Fail(Result::Invalid);
            if (!Read(p_.bank_path, Protocol::BROWSE_PATH_MAX))
                return result_;
            if (!detail::Path(p_.bank_path))
                return Fail(Result::Invalid);
            bank_ = true;
        } else if (h.chunk_id == 6) {
            if (voice_head_ || !current || h.payload_len != kVoiceMaskBytes)
                return Fail(Result::Invalid);
            if (!Read(b, kVoiceMaskBytes))
                return result_;
            for (uint8_t i = 0; i < kVoiceMaskBytes / 4; ++i)
                voice_mask_.SetWord(i, Wxcf::detail::ReadU32LE(b + i * 4));
            voice_head_ = true;
        } else if (h.chunk_id == 7) {
            if (preset_head_ || !current || h.payload_len != kPresetMaskBytes)
                return Fail(Result::Invalid);
            if (!Read(b, kPresetMaskBytes))
                return result_;
            for (uint8_t i = 0; i < kPresetMaskBytes / 4; ++i)
                preset_mask_[i] = Wxcf::detail::ReadU32LE(b + i * 4);
            preset_head_ = true;
        } else if (h.chunk_id >= 0x700 && h.chunk_id < 0x700 + kPresetPoolCapacity) {
            const auto i = static_cast<uint8_t>(h.chunk_id - 0x700);
            if (!preset_head_ || !current || h.payload_len != kPresetBytes || p_.presets[i].used ||
                !(preset_mask_[i / 32] & (uint32_t{1} << (i % 32))))
                return Fail(Result::Invalid);
            if (!Read(b, kPresetBytes))
                return result_;
            if (!detail::DecodePreset(b, p_.presets[i].preset))
                return Fail(Result::Invalid);
            p_.presets[i].used = true;
        } else if (h.chunk_id >= 0x600 && h.chunk_id < 0x600 + kVoicePoolCapacity) {
            const auto i = static_cast<uint8_t>(h.chunk_id - 0x600);
            if (!current || h.payload_len != Protocol::BROWSE_PATH_MAX || voices_read_.Test(i))
                return Fail(Result::Invalid);
            if (!Read(p_.voices[i].path, Protocol::BROWSE_PATH_MAX))
                return result_;
            if (!p_.voices[i].path[0] || !detail::Path(p_.voices[i].path))
                return Fail(Result::Invalid);
            voices_read_.Set(i);
        } else if (h.chunk_id == 4) {
            if (global_lfo_ || !current || h.payload_len != 8)
                return Fail(Result::Invalid);
            if (!Read(b, 8))
                return result_;
            p_.global_lfo.rate_hz = detail::Float(b);
            p_.global_lfo.wave = b[4];
            p_.global_lfo.sync_div = b[5];
            p_.global_lfo.restart = b[6];
            p_.global_lfo.reserved = b[7];
            if (!Protocol::IsValidGlobalLfoSettings(p_.global_lfo))
                return Fail(Result::Invalid);
            global_lfo_ = true;
        } else if (h.chunk_id == 5) {
            constexpr uint32_t bytes = kMaxTracks * sizeof(Arp::Config);
            if (arp_ || !current || h.payload_len != bytes)
                return Fail(Result::Invalid);
            if (!Read(b, bytes))
                return result_;
            for (uint8_t t = 0; t < kMaxTracks; ++t) {
                std::memcpy(&p_.tracks[t].arp, b + t * sizeof(Arp::Config), sizeof(Arp::Config));
                if (!Arp::Valid(p_.tracks[t].arp))
                    return Fail(Result::Invalid);
            }
            arp_ = true;
        } else if (h.chunk_id == 3) {
            if (samples_head_ || !current || h.payload_len != 2)
                return Fail(Result::Invalid);
            if (!Read(b, 2))
                return result_;
            p_.sample_count = detail::ReadU16LE(b);
            if (p_.sample_count > kMaxProjectSamples)
                return Fail(Result::Invalid);
            samples_head_ = true;
        } else if (h.chunk_id >= 0x500 && h.chunk_id < 0x500 + kMaxScenes) {
            auto& scene = p_.scenes[h.chunk_id - 0x500];
            if (scene.used || !current || h.payload_len != kSceneBytes)
                return Fail(Result::Invalid);
            if (!Read(b, kSceneBytes))
                return result_;
            std::memcpy(scene.name, b, sizeof(scene.name));
            scene.used = true;
            for (uint8_t t = 0; t < kMaxTracks; ++t) {
                auto& mix = scene.tracks[t];
                mix.gain = detail::Float(b + 24 + t * 12);
                mix.pan_offset = detail::Float(b + 28 + t * 12);
                if (b[32 + t * 12] > 1 || b[33 + t * 12] || b[34 + t * 12] || b[35 + t * 12])
                    return Fail(Result::Invalid);
                mix.mute = b[32 + t * 12] != 0;
            }
            if (!detail::Scene(scene))
                return Fail(Result::Invalid);
        } else if (h.chunk_id >= 0x1000 && h.chunk_id < 0x1000 + kMaxProjectSamples) {
            // Ordered, contiguous records make completeness and duplicate detection
            // independent of a large MCU-side bitmap. Paths remain the identity.
            if (!samples_head_ || !current || h.payload_len != kSampleBytes ||
                h.chunk_id != 0x1000 + samples_read_ || samples_read_ >= p_.sample_count)
                return Fail(Result::Invalid);
            if (!Read(p_.samples[samples_read_].path, Protocol::BROWSE_PATH_MAX))
                return result_;
            sample_pending_ = true;
        } else if (h.chunk_id >= 0x100 && h.chunk_id < 0x100 + kMaxTracks) {
            const uint8_t t = static_cast<uint8_t>(h.chunk_id - 0x100);
            if ((tracks_ & (1u << t)) || !current || h.payload_len != kTrackBytes)
                return Fail(Result::Invalid);
            if (!Read(b, kTrackBytes))
                return result_;
            auto& track = p_.tracks[t];
            track.preset = b[0];
            if (b[5] || b[6] || b[7])
                return Fail(Result::Invalid);
            track.midi_in = b[1];
            track.poly_limit = b[2];
            track.priority = b[3];
            track.program_change = b[4] != 0;
            track.mix.gain = detail::Float(b + 8);
            track.mix.pan_offset = detail::Float(b + 12);
            track.mix.mute = b[16] != 0;
            track.allocation.inherit = (b[17] & 0x80) != 0;
            track.allocation.policy = {static_cast<Allocation::PlayMode>(b[17] & 0x7f),
                                       b[18],
                                       static_cast<Allocation::StealFrom>(b[19])};
            if (b[4] > 1 || b[16] > 1 || !detail::Track(track))
                return Fail(Result::Invalid);
            tracks_ |= static_cast<uint16_t>(1u << t);
        } else if (h.chunk_id >= 0x200 && h.chunk_id < 0x200 + kMaxPatterns) {
            index_ = static_cast<uint8_t>(h.chunk_id - 0x200);
            auto& slot = p_.patterns[index_];
            auto& pattern = slot.pattern;
            const auto pattern_bytes = kPatternBytes;
            if (slot.used || !current || h.payload_len != pattern_bytes)
                return Fail(Result::Invalid);
            if (!Read(b, kPatternPrefixBytes))
                return result_;
            std::memcpy(slot.name, b, sizeof(slot.name));
            pattern.length = b[24];
            pattern.scale = static_cast<StepScale>(b[25]);
            pattern.swing = b[26];
            if (!PatternFile::ValidName(slot.name) || !pattern.length ||
                pattern.length > kMaxSteps || b[25] > 5 || b[26] < 50 || b[26] > 75 || b[27])
                return Fail(Result::Invalid);
            for (uint8_t t = 0; t < kMaxTracks; ++t) {
                if (b[28 + t] > 1)
                    return Fail(Result::Invalid);
                pattern.tracks[t].enabled = b[28 + t] != 0;
            }
            slot.used = true;
            song_ = false;
            record_ = 1;
        } else if (h.chunk_id >= 0x300 && h.chunk_id < 0x300 + kMaxSongs) {
            index_ = static_cast<uint8_t>(h.chunk_id - 0x300);
            auto& song = p_.songs[index_];
            if (song.used || !current || h.payload_len < kSongPrefixBytes)
                return Fail(Result::Invalid);
            if (!Read(b, kSongPrefixBytes))
                return result_;
            std::memcpy(song.name, b, sizeof(song.name));
            song.tempo_bpm_x100 = detail::ReadU16LE(b + 24);
            song.length = detail::ReadU16LE(b + 26);
            if (!PatternFile::ValidName(song.name) || !detail::Tempo(song.tempo_bpm_x100) ||
                !song.length || song.length > kMaxSongEntries ||
                h.payload_len != kSongPrefixBytes + song.length * 2u)
                return Fail(Result::Invalid);
            song.used = true;
            song_ = true;
            record_ = 1;
        } else
            skip_ = h.payload_len;
        return result_;
    }

   private:
    Result Fail(Result r) { return result_ = r; }
    bool Read(void* bytes, uint32_t count) {
        if (reader_.ReadPayload(bytes, count) == Wxcf::Result::Ok)
            return true;
        Fail(Result::IoError);
        return false;
    }
    bool PresetMaskMatches() const {
        for (uint8_t i = 0; i < kPresetMaskBytes / 4; ++i)
            if (preset_mask_[i] != detail::PresetMaskWord(p_, i))
                return false;
        return true;
    }
    bool voice_head_ = false;
    bool preset_head_ = false;
    uint32_t preset_mask_[kPresetMaskBytes / 4]{};
    VoiceSlotMask voice_mask_, voices_read_;
    bool arp_ = false;
    Wxcf::Reader reader_;
    Project& p_;
    uint32_t consumed_ = 12, skip_ = 0;
    uint16_t tracks_ = 0, record_ = 0, samples_read_ = 0;
    bool global_lfo_ = false;
    bool samples_head_ = false, sample_pending_ = false;
    uint8_t index_ = 0;
    bool started_ = false, head_ = false, bank_ = false, song_ = false;
    Result result_ = Result::More;
};
}  // namespace ProjectFile
}  // namespace WaveX
