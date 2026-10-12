// ROM waveforms as Sample Pool entries (Voice/Preset roadmap Stage 8b,
// decision 22; tables and paths: shared/audio/rom_waveforms.hpp).
//
// A `rom:/<wave>/<zone>` Sample is an ordinary resident Pool entry whose PCM
// was copied from the const flash table into the SDRAM arena. Every path
// resolver (WXV/Bank/Project load, SFZ probe, the direct WAV loader) asks this
// header instead of the card when it meets a `rom:` path, and registration is
// idempotent, so a later reference re-registers a table the user unloaded.
//
// Main loop only; the copy is one bounded 4 KiB memcpy per table.
//
// The SRAM debug image (WAVEX_ROM_BOOT_GENERATE, set with WAVEX_SRAM_DEBUG) does not link
// the baked tables: they would overflow its .text. There each table is built into the
// destination by audio/rom_waveform_generator.hpp (same algorithm as the script) from a
// 48 KB workspace in the image's SDRAM runtime block. Paths, zones and Samples are
// identical.
#pragma once

#include "audio/rom_waveforms.hpp"
#include "sample_pool.hpp"
#include "wxcf/sample_file.hpp"
#include <cstdint>
#include <cstring>

#ifndef WAVEX_ROM_BOOT_GENERATE
#define WAVEX_ROM_BOOT_GENERATE 0
#endif
#if WAVEX_ROM_BOOT_GENERATE
#include "audio/rom_waveform_generator.hpp"
#endif

namespace WaveX {
namespace AudioEngine {
namespace RomSamples {

namespace Rom = WaveX::Audio::RomWaveforms;

/// Geometry of a table as a resident sample (mono PCM16, one cycle).
inline ResidentSampleInfo ResidentOf() {
    ResidentSampleInfo resident;
    resident.data_size = Rom::kTableBytes;
    resident.sample_rate = Rom::kSampleRateHz;
    resident.total_frames = Rom::kTableFrames;
    resident.channels = 1;
    resident.bit_depth = 16;
    return resident;
}

/// The playback record every ROM table carries: the whole cycle in a forward
/// loop, with the click-fades off (the cycle wraps seamlessly and the Voice's
/// amp envelope owns the attack).
inline void ApplyPlaybackRecord(Protocol::SampleMetadata& meta) {
    meta.start_frame = 0;
    meta.end_frame = Rom::kTableFrames;
    meta.loop_enabled = 1;
    meta.loop_start = 0;
    meta.loop_end = Rom::kTableFrames;
    meta.loop_crossfade_ms = 0;
    meta.fade_in_ms = meta.fade_out_ms = 0;
    meta.gain_db_x10 = 0;
}

/// The sidecar-shaped document a load path passes to SampleFile::Apply.
inline SampleFile::Document Document() {
    SampleFile::Document saved;
    saved.file_bytes = Rom::kTableBytes;
    saved.data_offset = 0;
    saved.sample.sample_rate = Rom::kSampleRateHz;
    saved.sample.total_frames = Rom::kTableFrames;
    saved.sample.channels = 1;
    saved.sample.bits_per_sample = 16;
    saved.sample.Resolve();
    ApplyPlaybackRecord(saved.sample);
    return saved;
}

#if WAVEX_ROM_BOOT_GENERATE
/// The generator's workspace: 48 KB of the SRAM debug image's SDRAM runtime block, defined
/// in audio_engine.cpp. Main loop only, so one workspace serves every caller.
Rom::Generator::Workspace& SharedWorkspace();

/// Builds table `index` into `destination` (kTableBytes bytes).
inline void CopyTable(uint8_t index, void* destination) {
    Rom::Generator::Generate(index, static_cast<int16_t*>(destination), SharedWorkspace());
}
#else
/// Copies table `index` into `destination` (kTableBytes bytes).
inline void CopyTable(uint8_t index, void* destination) {
    std::memcpy(destination, Rom::Table(index), Rom::kTableBytes);
}
#endif

/// Registers table `index` as a resident Sample (or returns the id of the
/// resident one). 0 when the path cannot be admitted or the arena is full;
/// nothing is left half registered.
inline uint16_t Register(SamplePool& pool, SampleMemMgr& memory, uint8_t index) {
    char path[Rom::kMaxPathBytes];
    if (!Rom::FormatPath(index, path, sizeof(path)))
        return 0;
    SamplePool::Record* record = nullptr;
    const auto admit = pool.AdmitPath(path, &record);
    if (admit == SamplePool::Admit::AlreadyResident)
        return record->sample_id;
    if (admit != SamplePool::Admit::Ok)
        return 0;
    wxsamp_t handle{};
    void* pcm = nullptr;
    if (!memory.alloc(Rom::kTableBytes, &handle) || !memory.ptr(handle, &pcm) || !pcm) {
        memory.release(&handle);
        pool.Remove(record->sample_id);
        return 0;
    }
    CopyTable(index, pcm);
    FillLoadedSample(record->payload, record->sample_id, path, ResidentOf(), handle);
    ApplyPlaybackRecord(record->payload.meta);
    return record->sample_id;
}

/// Boot: registers every table. Returns how many are resident afterwards.
inline uint8_t RegisterAll(SamplePool& pool, SampleMemMgr& memory) {
    uint8_t resident = 0;
    for (uint8_t index = 0; index < Rom::kTableCount; ++index)
        if (Register(pool, memory, index))
            ++resident;
    return resident;
}

/// The Pool id of table `index`, or 0 if it is not resident.
inline uint16_t IdOf(SamplePool& pool, uint8_t index) {
    char path[Rom::kMaxPathBytes];
    if (!Rom::FormatPath(index, path, sizeof(path)))
        return 0;
    const auto* record = pool.FindByPath(path);
    return record ? record->sample_id : 0;
}

}  // namespace RomSamples
}  // namespace AudioEngine
}  // namespace WaveX
