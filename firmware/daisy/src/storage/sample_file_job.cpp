#include "sample_file_job.hpp"

#include "dsp/basic_math_functions.h"
#include "dsp/statistics_functions.h"

#include "audio/mu_law.hpp"
#include "audio/rom_samples.hpp"
#include "audio/rom_waveforms.hpp"
#include "audio/sample_gain.hpp"
#include "audio/sample_load_info.hpp"
#include "audio/sample_loop.hpp"
#include "bss_static.hpp"
#include "card_space.hpp"
#include "fatfs_wav_reader.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#ifndef UNIT_TEST
#include "comm/log_ring.h"
#include "per/sdmmc.h"
extern "C" SD_HandleTypeDef hsd1;
#endif

namespace WaveX::Storage {
using namespace Protocol;
namespace {
BssStatic<FIL> reader_storage;
bool Read(void* file, void* out, size_t bytes) {
    UINT n = 0;
    return bytes < 512 &&
           f_read(static_cast<FIL*>(file), out, static_cast<UINT>(bytes), &n) == FR_OK &&
           n == bytes;
}
bool Eof(void* file) {
    return f_eof(static_cast<FIL*>(file));
}
bool Path(const char* path) {
    if (!path || !path[0])
        return false;
    for (size_t i = 0; i < BROWSE_PATH_MAX; ++i)
        if (!path[i])
            return true;
    return false;
}
bool Name(const char* name) {
    if (!name || !name[0] || name[0] == ' ')
        return false;
    for (size_t i = 0; i < FILE_NAME_MAX; ++i) {
        const char c = name[i];
        if (!c)
            return i && name[i - 1] != ' ';
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == ' ' || c == '-' || c == '_'))
            return false;
    }
    return false;
}
SampleSidecarResult ReadOne(const char* path,
                            const SampleFile::Document& geometry,
                            SampleFile::Document& out) {
    FIL& file = reader_storage.Get();
    const auto opened = f_open(&file, path, FA_READ);
    if (opened == FR_NO_FILE || opened == FR_NO_PATH)
        return SampleSidecarResult::Missing;
    if (opened != FR_OK)
        return SampleSidecarResult::IoError;
    const bool valid = SampleFile::Read({&file, Read, nullptr, Eof}, f_size(&file), out) &&
                       SampleFile::Matches(out, geometry);
    const bool io_error = f_error(&file) != FR_OK;
    if (f_close(&file) != FR_OK || io_error)
        return SampleSidecarResult::IoError;
    return valid ? SampleSidecarResult::Loaded : SampleSidecarResult::Invalid;
}
}  // namespace
bool ProbeSampleFile(const char* path, SampleFile::Document& geometry) {
    if (!Path(path))
        return false;
    FIL& file = reader_storage.Get();
    if (f_open(&file, path, FA_READ) != FR_OK)
        return false;
    Wav::WavInfo wav;
    FatFsWavReader reader(file);
    SampleFile::Document candidate;
    candidate.file_bytes = f_size(&file);
    const bool valid = Wav::ParseWavHeader(reader, wav) == Wav::ParseResult::Ok &&
                       AudioEngine::ValidatePcmWavPayload(wav, candidate.file_bytes, UINT32_MAX);
    if (f_close(&file) != FR_OK || !valid)
        return false;
    candidate.data_offset = wav.data_offset;
    auto& m = candidate.sample;
    m.sample_rate = wav.sample_rate;
    m.channels = static_cast<uint8_t>(wav.num_channels);
    m.bits_per_sample = static_cast<uint8_t>(wav.bits_per_sample);
    m.total_frames = wav.data_size / (wav.num_channels * (wav.bits_per_sample / 8u));
    m.Resolve();
    geometry = candidate;
    return true;
}
SampleSidecarResult ReadSampleSidecar(const char* path,
                                      const SampleFile::Document& geometry,
                                      SampleMetadata& metadata) {
    if (!Path(path))
        return SampleSidecarResult::Invalid;
    char sidecar[BROWSE_PATH_MAX + 12];
    std::snprintf(sidecar, sizeof(sidecar), "%s.wxs", path);
    SampleFile::Document candidate;
    const auto first = ReadOne(sidecar, geometry, candidate);
    if (first == SampleSidecarResult::IoError)
        return first;
    if (first == SampleSidecarResult::Loaded) {
        SampleFile::Apply(candidate, metadata);
        return first;
    }
    std::snprintf(sidecar, sizeof(sidecar), "%s.wxs.bak", path);
    const auto backup = ReadOne(sidecar, geometry, candidate);
    if (backup == SampleSidecarResult::Loaded)
        SampleFile::Apply(candidate, metadata);
    return backup == SampleSidecarResult::Missing ? first : backup;
}
bool SampleFileJob::Begin(const SampleFileOpMessage& request,
                          const char* source,
                          const SampleMetadata& metadata) {
    if (Busy())
        return false;
    error_ = SAMPLE_FILE_BAD_SAMPLE;
    card_io_failed_ = false;
    rom_ = false;
    if (!IsValidSampleFileOp(request) || request.op == SAMPLE_FILE_GET ||
        request.op == SAMPLE_FILE_CANCEL || !Path(source))
        return false;
    // A ROM waveform (Stage 8b) is read-only: it has no file to overwrite or to render
    // from, so only a plain copy (Save As) to the card is allowed.
    if (Audio::RomWaveforms::IsRomPath(source)) {
        if (Audio::RomWaveforms::ParsePath(source) < 0 || request.op != SAMPLE_FILE_COPY ||
            request.reserved)
            return false;
        rom_ = true;
#if WAVEX_ROM_BOOT_GENERATE
        // The SRAM debug image links no baked table: build this one into the (otherwise
        // unused, Save As never fades) weight buffer, which is exactly one table long.
        static_assert(sizeof(fade_weights_) == Audio::RomWaveforms::kTableBytes);
        AudioEngine::RomSamples::CopyTable(
            static_cast<uint8_t>(Audio::RomWaveforms::ParsePath(source)), fade_weights_);
#endif
    }
    render_trim_ = request.op == SAMPLE_FILE_RENDER_TRIM ||
                   request.op == SAMPLE_FILE_RENDER_TRIM_GAIN ||
                   request.op == SAMPLE_FILE_RENDER_TRIM_NORMALIZE;
    render_gain_ =
        request.op == SAMPLE_FILE_RENDER_GAIN || request.op == SAMPLE_FILE_RENDER_TRIM_GAIN;
    eii_prepare_ = (request.reserved & SAMPLE_FILE_FLAG_EII_PREPARE) != 0;
    normalize_ = request.op == SAMPLE_FILE_RENDER_NORMALIZE ||
                 request.op == SAMPLE_FILE_RENDER_TRIM_NORMALIZE || eii_prepare_;
    // EII preparation always uses the full code range. One peak across both
    // channels replaces saved input gain; later playback gain remains free.
    if (eii_prepare_)
        render_gain_ = false;
    render_fades_ = (request.reserved & SAMPLE_FILE_FLAG_PRINT_FADES) != 0;
    reverse_ = (request.reserved & SAMPLE_FILE_FLAG_REVERSE) != 0;
    render_loop_ = request.op == SAMPLE_FILE_RENDER_LOOP;
    render_ =
        render_trim_ || render_gain_ || normalize_ || render_fades_ || reverse_ || render_loop_;
    copy_ = request.op == SAMPLE_FILE_COPY || render_;
    if (copy_ && !Name(request.name)) {
        error_ = SAMPLE_FILE_BAD_NAME;
        return false;
    }
    std::strcpy(source_, source);
    if (rom_) {
        const int n = std::snprintf(
            destination_, sizeof(destination_), "0:/wavex/samples/%s.wav", request.name);
        if (n < 0 || size_t(n) >= sizeof(destination_)) {
            error_ = SAMPLE_FILE_BAD_NAME;
            return false;
        }
    } else if (copy_) {
        const char* slash = std::strrchr(source, '/');
        if (!slash) {
            error_ = SAMPLE_FILE_BAD_NAME;
            return false;
        }
        const int n = std::snprintf(destination_,
                                    sizeof(destination_),
                                    "%.*s%s.wav",
                                    static_cast<int>(slash - source + 1),
                                    source,
                                    request.name);
        if (n < 0 || size_t(n) >= sizeof(destination_)) {
            error_ = SAMPLE_FILE_BAD_NAME;
            return false;
        }
    } else
        std::strcpy(destination_, source);
    snapshot_ = {};
    snapshot_.sample = metadata;
    request_id_ = request.request_id;
    copied_ = scanned_ = 0;
    chunk_bytes_ = sizeof(block_);
    max_step_cycles_ = budget_overruns_ = 0;
    fast_steps_ = 0;
    normalize_peak_ = 0;
    normalize_scale_ = 32767;
    normalize_shift_ = 0;
    fade_ = {};
    copy_target_ = source_file_bytes_ = source_data_offset_ = source_start_frame_ = 0;
    loop_head_frame_ = loop_end_frame_ = loop_overlap_ = 0;
    error_ = SAMPLE_FILE_OK;
    phase_ = Phase::Probe;
    return true;
}
bool SampleFileJob::Write(void* context, const void* data, size_t bytes) {
    auto& self = *static_cast<SampleFileJob*>(context);
    UINT n = 0;
    return bytes < 512 && f_write(&self.output_, data, static_cast<UINT>(bytes), &n) == FR_OK &&
           n == bytes;
}
void SampleFileJob::Finish(uint8_t error) {
#ifndef UNIT_TEST
    // Capture the original peripheral failure before closing/cleaning owned
    // temporary files: those operations can replace the HAL error state.
    card_io_failed_ = error == SAMPLE_FILE_IO && HAL_SD_GetError(&hsd1) != HAL_SD_ERROR_NONE;
    if (error != SAMPLE_FILE_OK)
        Log::PrintLine(
            "SAMPLE_FILE: error=%u phase=%u copied=%lu input_fr=%u output_fr=%u "
            "hal_err=0x%08lX",
            unsigned(error),
            unsigned(phase_),
            static_cast<unsigned long>(copied_),
            input_open_ ? unsigned(f_error(&input_)) : 0u,
            output_open_ ? unsigned(f_error(&output_)) : 0u,
            static_cast<unsigned long>(HAL_SD_GetError(&hsd1)));
#endif
    if (input_open_ && f_close(&input_) != FR_OK)
        error = SAMPLE_FILE_IO;
    if (output_open_ && f_close(&output_) != FR_OK)
        error = SAMPLE_FILE_IO;
    input_open_ = output_open_ = false;
    if (temp_owned_ && f_unlink(temporary_) != FR_OK)
        error = SAMPLE_FILE_IO;
    if (wave_owned_ && f_unlink(wave_temp_) != FR_OK)
        error = SAMPLE_FILE_IO;
    if (wave_published_ && f_unlink(destination_) != FR_OK)
        error = SAMPLE_FILE_IO;
    temp_owned_ = wave_owned_ = wave_published_ = false;
    error_ = error;
    phase_ = Phase::Idle;
}
void SampleFileJob::Cancel() {
    if (Busy())
        Finish(SAMPLE_FILE_CANCELLED);
}
uint8_t SampleFileJob::Progress() const {
    if (!copy_ || !copy_target_)
        return 0;
    return normalize_ ? static_cast<uint8_t>(uint64_t(scanned_) * 45 / copy_target_ +
                                             uint64_t(copied_) * 50 / copy_target_)
                      : static_cast<uint8_t>(uint64_t(copied_) * 95 / copy_target_);
}
void SampleFileJob::ObserveStep(uint32_t cycles, uint32_t cycles_per_us) {
    if (!cycles_per_us)
        return;
    max_step_cycles_ = std::max(max_step_cycles_, cycles);
    if (cycles > cycles_per_us * 2000u) {
        ++budget_overruns_;
        chunk_bytes_ = std::max<uint32_t>(512u, chunk_bytes_ / 2u);
        fast_steps_ = 0;
    } else if (cycles < cycles_per_us * 1000u) {
        if (++fast_steps_ == 8u) {
            chunk_bytes_ = std::min<uint32_t>(sizeof(block_), chunk_bytes_ * 2u);
            fast_steps_ = 0;
        }
    } else {
        fast_steps_ = 0;
    }
}
// The ROM source's virtual WAV: a canonical 44-byte header, then the table's PCM16.
void SampleFileJob::ReadRomImage(uint32_t offset, uint8_t* out, uint32_t bytes) const {
    using namespace Audio::RomWaveforms;
    uint8_t header[44]{};
    std::memcpy(header, "RIFF", 4);
    Wxcf::detail::WriteU32LE(header + 4, 36 + kTableBytes);
    std::memcpy(header + 8, "WAVEfmt ", 8);
    Wxcf::detail::WriteU32LE(header + 16, 16);
    Wxcf::detail::WriteU16LE(header + 20, 1);
    Wxcf::detail::WriteU16LE(header + 22, 1);
    Wxcf::detail::WriteU32LE(header + 24, kSampleRateHz);
    Wxcf::detail::WriteU32LE(header + 28, kSampleRateHz * 2u);
    Wxcf::detail::WriteU16LE(header + 32, 2);
    Wxcf::detail::WriteU16LE(header + 34, 16);
    std::memcpy(header + 36, "data", 4);
    Wxcf::detail::WriteU32LE(header + 40, kTableBytes);
#if WAVEX_ROM_BOOT_GENERATE
    const auto* pcm = reinterpret_cast<const uint8_t*>(fade_weights_);  // built in Begin
#else
    const auto* pcm = reinterpret_cast<const uint8_t*>(Table(static_cast<uint8_t>(
        ParsePath(source_))));  // little-endian target and host: bytes as stored
#endif
    for (uint32_t i = 0; i < bytes; ++i) {
        const uint32_t at = offset + i;
        out[i] = at < 44 ? header[at] : pcm[at - 44];
    }
}
bool SampleFileJob::BlendLoop(uint32_t bytes) {
    if (!loop_overlap_)
        return true;
    const uint32_t channels = snapshot_.sample.channels;
    const uint32_t frame_bytes = channels * 2u;
    const uint32_t first = source_start_frame_ + copied_ / frame_bytes;
    const uint32_t blend_start = loop_end_frame_ - loop_overlap_;
    const uint32_t from = std::max(first, blend_start);
    const uint32_t to = std::min(first + bytes / frame_bytes, loop_end_frame_);
    if (from >= to)
        return true;
    // The standalone loop operation cannot print region fades. Reuse their
    // scratch for just this chunk's head, never allocating a whole-loop cache.
    const uint32_t head_offset =
        source_data_offset_ + (loop_head_frame_ + from - blend_start) * frame_bytes;
    const auto resume = f_tell(&input_);
    UINT read = 0;
    const UINT head_bytes = (to - from) * frame_bytes;
    if (f_lseek(&input_, head_offset) != FR_OK || f_tell(&input_) != head_offset ||
        f_read(&input_, fade_weights_, head_bytes, &read) != FR_OK || read != head_bytes ||
        f_lseek(&input_, resume) != FR_OK || f_tell(&input_) != resume)
        return false;
    auto* pcm = reinterpret_cast<int16_t*>(block_);
    const uint32_t step = SampleLoop::RampStep(loop_overlap_);
    for (uint32_t frame = from; frame < to; ++frame) {
        const uint32_t weight = SampleLoop::Weight(frame - blend_start, loop_overlap_, step);
        for (uint32_t channel = 0; channel < channels; ++channel) {
            const uint32_t index = (frame - first) * channels + channel;
            pcm[index] = SampleLoop::Mix(
                pcm[index], fade_weights_[(frame - from) * channels + channel], weight);
        }
    }
    return true;
}
void SampleFileJob::Pump() {
    switch (phase_) {
        case Phase::Idle:
            return;
        case Phase::Probe: {
            SampleFile::Document geometry;
            if (rom_) {
                // The virtual file is a canonical 44-byte WAV header plus the table.
                geometry.file_bytes = 44 + Audio::RomWaveforms::kTableBytes;
                geometry.data_offset = 44;
                auto& m = geometry.sample;
                m.sample_rate = Audio::RomWaveforms::kSampleRateHz;
                m.channels = 1;
                m.bits_per_sample = 16;
                m.total_frames = Audio::RomWaveforms::kTableFrames;
                m.Resolve();
            } else if (!ProbeSampleFile(source_, geometry)) {
                Finish(SAMPLE_FILE_IO);
                return;
            }
            snapshot_.file_bytes = geometry.file_bytes;
            snapshot_.data_offset = geometry.data_offset;
            if (!SampleFile::Matches(snapshot_, geometry)) {
                Finish(SAMPLE_FILE_CHANGED);
                return;
            }
            source_file_bytes_ = geometry.file_bytes;
            source_data_offset_ = geometry.data_offset;
            if (render_) {
                const auto source = snapshot_.sample;
                if (render_fades_ && source.loop_enabled && source.loop_crossfade_ms) {
                    Finish(SAMPLE_FILE_BAD_SAMPLE);
                    return;
                }
                if ((render_gain_ || normalize_ || render_fades_ || render_loop_) &&
                    source.bits_per_sample != 16) {
                    Finish(SAMPLE_FILE_BAD_SAMPLE);
                    return;
                }
                uint32_t end = render_trim_
                                   ? (source.end_frame ? source.end_frame : source.total_frames)
                                   : source.total_frames;
                if (render_fades_) {
                    const uint32_t fade_end =
                        source.end_frame ? source.end_frame : source.total_frames;
                    fade_ = AudioEngine::RegionFade::Prepare(
                        source.start_frame,
                        fade_end,
                        AudioEngine::FadeFrames(source.fade_in_ms, source.sample_rate),
                        AudioEngine::FadeFrames(source.fade_out_ms, source.sample_rate));
                }
                const uint64_t frame_bytes =
                    uint64_t(source.channels) * source.bits_per_sample / 8u;
                source_start_frame_ = render_trim_ ? source.start_frame : 0;
                if (render_loop_) {
                    loop_head_frame_ = source.loop_start;
                    loop_end_frame_ = source.loop_end    ? source.loop_end
                                      : source.end_frame ? source.end_frame
                                                         : source.total_frames;
                    if (!source.loop_enabled || loop_end_frame_ <= loop_head_frame_ ||
                        loop_end_frame_ - loop_head_frame_ < SampleLoop::kMinLoopFrames) {
                        Finish(SAMPLE_FILE_BAD_SAMPLE);
                        return;
                    }
                    loop_overlap_ = SampleLoop::CrossfadeFrames(source.loop_crossfade_ms,
                                                                source.sample_rate,
                                                                loop_end_frame_ - loop_head_frame_);
                    source_start_frame_ = loop_head_frame_ + loop_overlap_;
                    end = loop_end_frame_;
                }
                const uint64_t data_bytes = uint64_t(end - source_start_frame_) * frame_bytes;
                if (data_bytes > UINT32_MAX - 44u ||
                    uint64_t(source_data_offset_) + uint64_t(source_start_frame_) * frame_bytes >
                        UINT32_MAX) {
                    Finish(SAMPLE_FILE_BAD_SAMPLE);
                    return;
                }
                copy_target_ = static_cast<uint32_t>(data_bytes);
                gain_q13_ = render_gain_ ? AudioEngine::SampleGainQ13(source.gain_db_x10) : 8192;
                auto& output = snapshot_.sample;
                if (render_loop_) {
                    output.total_frames = end - source_start_frame_;
                    output.start_frame = output.loop_start = 0;
                    output.end_frame = output.loop_end = output.total_frames;
                    output.loop_crossfade_ms = 0;
                    output.fade_in_ms = output.fade_out_ms = 0;
                }
                if (render_trim_) {
                    const bool keep_loop = output.loop_enabled &&
                                           output.loop_start >= source_start_frame_ &&
                                           output.loop_end <= end;
                    output.total_frames = end - source_start_frame_;
                    output.start_frame = 0;
                    output.end_frame = output.total_frames;
                    output.loop_enabled = keep_loop;
                    output.loop_start = keep_loop ? output.loop_start - source_start_frame_ : 0;
                    output.loop_end =
                        keep_loop ? output.loop_end - source_start_frame_ : output.total_frames;
                    if (!keep_loop)
                        output.loop_crossfade_ms = 0;
                }
                if (reverse_) {
                    if (!render_trim_) {
                        output.start_frame =
                            source.total_frames -
                            (source.end_frame ? source.end_frame : source.total_frames);
                        output.end_frame = source.total_frames - source.start_frame;
                    }
                    if (!render_trim_ || output.loop_enabled) {
                        output.loop_start = end - source.loop_end;
                        output.loop_end = end - source.loop_start;
                    }
                    const uint16_t fade_in = output.fade_in_ms;
                    output.fade_in_ms = output.fade_out_ms;
                    output.fade_out_ms = fade_in;
                }
                if (render_gain_ || normalize_)
                    output.gain_db_x10 = 0;
                if (eii_prepare_)
                    output.flags |= SAMPLE_META_EII_PREPARED;
                if (render_fades_)
                    output.fade_in_ms = output.fade_out_ms = 0;
                snapshot_.data_offset = 44;
                snapshot_.file_bytes = 44 + copy_target_;
            } else if (copy_)
                copy_target_ = source_file_bytes_;
            std::snprintf(sidecar_, sizeof(sidecar_), "%s.wxs", destination_);
            std::snprintf(backup_, sizeof(backup_), "%s.bak", sidecar_);
            std::snprintf(temporary_,
                          sizeof(temporary_),
                          "%s-%08lx.tmp",
                          sidecar_,
                          static_cast<unsigned long>(request_id_));
            std::snprintf(wave_temp_,
                          sizeof(wave_temp_),
                          "%s-%08lx.tmp",
                          destination_,
                          static_cast<unsigned long>(request_id_));
            phase_ = Phase::Prepare;
            return;
        }
        case Phase::Prepare: {
            const uint64_t required =
                SampleFile::kFileBytes + (copy_ ? uint64_t(snapshot_.file_bytes) : 0);
            const auto space = required <= UINT32_MAX
                                   ? CheckSaveSpace(static_cast<uint32_t>(required))
                                   : SaveSpace::Full;
            if (space != SaveSpace::Ready) {
                Finish(space == SaveSpace::Full ? SAMPLE_FILE_NO_SPACE : SAMPLE_FILE_IO);
                return;
            }
            FILINFO info{};
            if (copy_) {
                const char* paths[] = {destination_, sidecar_, backup_};
                for (const auto* path: paths) {
                    const auto found = f_stat(path, &info);
                    if (found != FR_NO_FILE) {
                        Finish(found == FR_OK ? SAMPLE_FILE_EXISTS : SAMPLE_FILE_IO);
                        return;
                    }
                }
                if (!rom_) {
                    if (f_open(&input_, source_, FA_READ) != FR_OK) {
                        Finish(SAMPLE_FILE_IO);
                        return;
                    }
                    input_open_ = true;
                    if (f_size(&input_) != source_file_bytes_) {
                        Finish(SAMPLE_FILE_CHANGED);
                        return;
                    }
                }
                if (render_) {
                    const auto frame_bytes =
                        snapshot_.sample.channels * snapshot_.sample.bits_per_sample / 8u;
                    const uint32_t offset = source_data_offset_ + source_start_frame_ * frame_bytes;
                    if (f_lseek(&input_, offset) != FR_OK || f_tell(&input_) != offset) {
                        Finish(SAMPLE_FILE_IO);
                        return;
                    }
                }
                phase_ = normalize_ ? Phase::ScanPeak : Phase::OpenOutput;
            } else {
                // Restore a backup after a reset between the two publish renames.
                SampleFile::Document old;
                const auto current = ReadOne(sidecar_, snapshot_, old);
                if (current == SampleSidecarResult::Invalid ||
                    current == SampleSidecarResult::IoError) {
                    Finish(SAMPLE_FILE_CHANGED);
                    return;
                }
                const auto bak = f_stat(backup_, &info);
                if (bak != FR_OK && bak != FR_NO_FILE) {
                    Finish(SAMPLE_FILE_IO);
                    return;
                }
                if (bak == FR_OK) {
                    if (current == SampleSidecarResult::Loaded) {
                        if (f_unlink(backup_) != FR_OK) {
                            Finish(SAMPLE_FILE_IO);
                            return;
                        }
                    } else {
                        if (ReadOne(backup_, snapshot_, old) != SampleSidecarResult::Loaded ||
                            f_rename(backup_, sidecar_) != FR_OK) {
                            Finish(SAMPLE_FILE_IO);
                            return;
                        }
                    }
                }
                phase_ = Phase::WriteSidecar;
            }
            return;
        }
        case Phase::ScanPeak: {
            const uint32_t remaining = copy_target_ - scanned_;
            const UINT bytes = remaining < chunk_bytes_ ? remaining : chunk_bytes_;
            UINT read = 0;
            if (f_read(&input_, block_, bytes, &read) != FR_OK || read != bytes) {
                Finish(SAMPLE_FILE_IO);
                return;
            }
            q15_t peak = 0;
            arm_absmax_no_idx_q15(reinterpret_cast<const q15_t*>(block_), bytes / 2u, &peak);
            normalize_peak_ = std::max(normalize_peak_, peak);
            scanned_ += bytes;
            if (scanned_ == copy_target_) {
                const auto frame_bytes =
                    snapshot_.sample.channels * snapshot_.sample.bits_per_sample / 8u;
                const uint32_t offset = source_data_offset_ + source_start_frame_ * frame_bytes;
                if (f_lseek(&input_, offset) != FR_OK || f_tell(&input_) != offset) {
                    Finish(SAMPLE_FILE_IO);
                    return;
                }
                if (normalize_peak_) {
                    while ((uint32_t(normalize_peak_) << normalize_shift_) < 32767u &&
                           normalize_shift_ < 15)
                        ++normalize_shift_;
                    const uint32_t denominator = uint32_t(normalize_peak_) << normalize_shift_;
                    normalize_scale_ = static_cast<int16_t>(std::min<uint64_t>(
                        32767u, (uint64_t(32767) * 32768u + denominator / 2u) / denominator));
                }
                phase_ = Phase::OpenOutput;
            }
            return;
        }
        case Phase::OpenOutput: {
            const auto opened = f_open(&output_, wave_temp_, FA_WRITE | FA_CREATE_NEW);
            if (opened != FR_OK) {
                Finish(opened == FR_EXIST ? SAMPLE_FILE_EXISTS : SAMPLE_FILE_IO);
                return;
            }
            output_open_ = wave_owned_ = true;
            if (render_) {
                uint8_t header[44]{};
                std::memcpy(header, "RIFF", 4);
                Wxcf::detail::WriteU32LE(header + 4, snapshot_.file_bytes - 8);
                std::memcpy(header + 8, "WAVEfmt ", 8);
                Wxcf::detail::WriteU32LE(header + 16, 16);
                Wxcf::detail::WriteU16LE(header + 20, 1);
                Wxcf::detail::WriteU16LE(header + 22, snapshot_.sample.channels);
                Wxcf::detail::WriteU32LE(header + 24, snapshot_.sample.sample_rate);
                const uint32_t rate = snapshot_.sample.sample_rate * snapshot_.sample.channels *
                                      snapshot_.sample.bits_per_sample / 8u;
                Wxcf::detail::WriteU32LE(header + 28, rate);
                Wxcf::detail::WriteU16LE(
                    header + 32, snapshot_.sample.channels * snapshot_.sample.bits_per_sample / 8u);
                Wxcf::detail::WriteU16LE(header + 34, snapshot_.sample.bits_per_sample);
                std::memcpy(header + 36, "data", 4);
                Wxcf::detail::WriteU32LE(header + 40, copy_target_);
                UINT written = 0;
                if (f_write(&output_, header, sizeof(header), &written) != FR_OK ||
                    written != sizeof(header)) {
                    Finish(SAMPLE_FILE_IO);
                    return;
                }
            }
            phase_ = Phase::Copy;
            return;
        }
        case Phase::Copy: {
            const uint32_t remaining = copy_target_ - copied_;
            const uint32_t frame_bytes =
                snapshot_.sample.channels * snapshot_.sample.bits_per_sample / 8u;
            const UINT block_bytes =
                render_ ? chunk_bytes_ / frame_bytes * frame_bytes : chunk_bytes_;
            const UINT bytes = remaining < block_bytes ? remaining : block_bytes;
            UINT read = 0, written = 0;
            if (reverse_) {
                const uint32_t offset = source_data_offset_ + source_start_frame_ * frame_bytes +
                                        copy_target_ - copied_ - bytes;
                if (f_lseek(&input_, offset) != FR_OK || f_tell(&input_) != offset) {
                    Finish(SAMPLE_FILE_IO);
                    return;
                }
            }
            if (rom_) {
                ReadRomImage(copied_, block_, bytes);
                read = bytes;
            } else if (f_read(&input_, block_, bytes, &read) != FR_OK || read != bytes) {
                Finish(SAMPLE_FILE_IO);
                return;
            }
            if (render_loop_ && !BlendLoop(bytes)) {
                Finish(SAMPLE_FILE_IO);
                return;
            }
            if (render_gain_)
                AudioEngine::ApplySampleGain(
                    reinterpret_cast<int16_t*>(block_), bytes / 2u, gain_q13_);
            if (normalize_ && normalize_peak_)
                arm_scale_q15(reinterpret_cast<q15_t*>(block_),
                              normalize_scale_,
                              normalize_shift_,
                              reinterpret_cast<q15_t*>(block_),
                              bytes / 2u);
            if (eii_prepare_)
                Audio::MuLaw::Prepare(reinterpret_cast<int16_t*>(block_), bytes / 2u);
            if (render_fades_ && fade_.Active()) {
                const uint32_t channels = snapshot_.sample.channels;
                const uint32_t frames = bytes / (channels * sizeof(int16_t));
                const uint32_t first =
                    source_start_frame_ + (reverse_ ? copy_target_ - copied_ - bytes : copied_) /
                                              (channels * sizeof(int16_t));
                uint32_t run_start = frames;
                for (uint32_t frame = 0; frame < frames; ++frame) {
                    const auto weight =
                        static_cast<q15_t>(std::lround(fade_.Gain(first + frame) * 32767.0f));
                    if (weight == 32767) {
                        if (run_start != frames) {
                            auto* pcm = reinterpret_cast<q15_t*>(block_) + run_start * channels;
                            arm_mult_q15(pcm,
                                         fade_weights_ + run_start * channels,
                                         pcm,
                                         (frame - run_start) * channels);
                            run_start = frames;
                        }
                    } else {
                        if (run_start == frames)
                            run_start = frame;
                        for (uint32_t channel = 0; channel < channels; ++channel)
                            fade_weights_[frame * channels + channel] = weight;
                    }
                }
                if (run_start != frames) {
                    auto* pcm = reinterpret_cast<q15_t*>(block_) + run_start * channels;
                    arm_mult_q15(pcm,
                                 fade_weights_ + run_start * channels,
                                 pcm,
                                 (frames - run_start) * channels);
                }
            }
            if (reverse_) {
                const uint32_t frames = bytes / frame_bytes;
                for (uint32_t frame = 0; frame < frames / 2u; ++frame)
                    for (uint32_t byte = 0; byte < frame_bytes; ++byte)
                        std::swap(block_[frame * frame_bytes + byte],
                                  block_[(frames - 1u - frame) * frame_bytes + byte]);
            }
            if (f_write(&output_, block_, bytes, &written) != FR_OK || written != bytes) {
                Finish(SAMPLE_FILE_IO);
                return;
            }
            copied_ += bytes;
            if (copied_ == copy_target_) {
                const auto input_closed = input_open_ ? f_close(&input_) : FR_OK;
                const auto output_closed = f_close(&output_);
                input_open_ = output_open_ = false;
                if (input_closed != FR_OK || output_closed != FR_OK) {
                    Finish(SAMPLE_FILE_IO);
                    return;
                }
                phase_ = Phase::WriteSidecar;
            }
            return;
        }
        case Phase::WriteSidecar: {
            const auto opened = f_open(&output_, temporary_, FA_WRITE | FA_CREATE_NEW);
            if (opened != FR_OK) {
                Finish(opened == FR_EXIST ? SAMPLE_FILE_EXISTS : SAMPLE_FILE_IO);
                return;
            }
            output_open_ = temp_owned_ = true;
            if (!SampleFile::Write({this, nullptr, Write, nullptr}, snapshot_)) {
                Finish(SAMPLE_FILE_IO);
                return;
            }
            const auto closed = f_close(&output_);
            output_open_ = false;
            if (closed != FR_OK) {
                Finish(SAMPLE_FILE_IO);
                return;
            }
            phase_ = Phase::Publish;
            return;
        }
        case Phase::Publish: {
            if (copy_) {
                // The WAV first: a reset between the renames leaves a playable WAV,
                // never a sidecar with no WAV that blocks the name (Prepare refuses
                // either). Mount recovery removes the sidecar temp.
                if (f_rename(wave_temp_, destination_) != FR_OK) {
                    Finish(SAMPLE_FILE_IO);
                    return;
                }
                wave_owned_ = false;
                wave_published_ = true;
            } else {
                FILINFO info{};
                const auto found = f_stat(sidecar_, &info);
                if (found != FR_NO_FILE &&
                    (found != FR_OK || f_rename(sidecar_, backup_) != FR_OK)) {
                    Finish(SAMPLE_FILE_IO);
                    return;
                }
            }
            if (f_rename(temporary_, sidecar_) != FR_OK) {
                Finish(SAMPLE_FILE_IO);
                return;
            }
            temp_owned_ = wave_published_ = false;
            // Keep the old sidecar as a recovery copy until the next successful
            // save preflight validates the current one. No unlink/replace gap.
            Finish(SAMPLE_FILE_OK);
            return;
        }
    }
}
}  // namespace WaveX::Storage
