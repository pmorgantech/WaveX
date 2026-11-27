#pragma once

#include "ff.h"

#include "audio/fade.hpp"
#include "wxcf/sample_file.hpp"

namespace WaveX::Storage {
enum class SampleSidecarResult { Missing, Loaded, Invalid, IoError };
// Foreground only. Uses one static AXI SRAM FIL; never reentrant or callback-safe.
bool ProbeSampleFile(const char* path, SampleFile::Document& geometry);
SampleSidecarResult ReadSampleSidecar(const char* path,
                                      const SampleFile::Document& geometry,
                                      Protocol::SampleMetadata& metadata);

class SampleFileJob {
   public:
    bool Begin(const Protocol::SampleFileOpMessage& request,
               const char* source,
               const Protocol::SampleMetadata& metadata);
    void Pump();
    // Foreground feedback after a non-idle Pump(), including its terminal step.
    void ObserveStep(uint32_t cycles, uint32_t cycles_per_us);
    void Cancel();
    bool Busy() const { return phase_ != Phase::Idle; }
    uint8_t Error() const { return error_; }
    bool CardIoFailed() const { return card_io_failed_; }
    /// Stage 8b: a `rom:` source is a flash table. It can only be copied to the
    /// card (Save As); it has no file to overwrite or render from.
    bool RomSource() const { return rom_; }
    uint8_t Progress() const;
    uint32_t MaxStepCycles() const { return max_step_cycles_; }
    uint32_t BudgetOverruns() const { return budget_overruns_; }
    uint32_t ChunkBytes() const { return chunk_bytes_; }
    const char* Destination() const { return destination_; }
    SampleFileJob() = default;
    SampleFileJob(const SampleFileJob&) = delete;
    SampleFileJob& operator=(const SampleFileJob&) = delete;

   private:
    enum class Phase { Idle, Probe, Prepare, ScanPeak, OpenOutput, Copy, WriteSidecar, Publish };
    void Finish(uint8_t error);
    bool BlendLoop(uint32_t bytes);
    void ReadRomImage(uint32_t offset, uint8_t* out, uint32_t bytes) const;
    static bool Write(void*, const void*, size_t);
    FIL input_{}, output_{};  // AXI SRAM, never place this object on the device stack
    alignas(32) uint8_t block_[4096]{};
    alignas(32) int16_t fade_weights_[2048]{};
    SampleFile::Document snapshot_;
    char source_[Protocol::BROWSE_PATH_MAX]{}, destination_[Protocol::BROWSE_PATH_MAX]{};
    char sidecar_[Protocol::BROWSE_PATH_MAX + 8]{}, backup_[Protocol::BROWSE_PATH_MAX + 12]{};
    char temporary_[Protocol::BROWSE_PATH_MAX + 24]{}, wave_temp_[Protocol::BROWSE_PATH_MAX + 24]{};
    uint32_t request_id_ = 0, copied_ = 0, scanned_ = 0, copy_target_ = 0;
    uint32_t chunk_bytes_ = 4096, max_step_cycles_ = 0, budget_overruns_ = 0;
    uint8_t fast_steps_ = 0;
    uint32_t source_file_bytes_ = 0, source_data_offset_ = 0, source_start_frame_ = 0;
    uint32_t loop_head_frame_ = 0, loop_end_frame_ = 0, loop_overlap_ = 0;
    int16_t gain_q13_ = 8192;
    int16_t normalize_peak_ = 0, normalize_scale_ = 32767;
    int8_t normalize_shift_ = 0;
    AudioEngine::RegionFade fade_;
    bool copy_ = false, render_ = false, render_trim_ = false, render_gain_ = false;
    bool normalize_ = false, render_fades_ = false, reverse_ = false, render_loop_ = false;
    bool eii_prepare_ = false;
    bool input_open_ = false, output_open_ = false, rom_ = false;
    bool temp_owned_ = false, wave_owned_ = false, wave_published_ = false;
    bool card_io_failed_ = false;
    uint8_t error_ = Protocol::SAMPLE_FILE_OK;
    Phase phase_ = Phase::Idle;
};
}  // namespace WaveX::Storage
