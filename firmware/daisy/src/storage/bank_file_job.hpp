#pragma once

#include "ff.h"

#include "wxcf/bank_file.hpp"
#include <optional>

namespace WaveX::Storage {
// Foreground-only SD transactions, not a runtime Bank/Track owner. Place this
// FIL-bearing object in AXI SRAM. The caller serializes card jobs and preserves
// the source file and borrowed WXV document until Busy() becomes false.
// ReadVoice needs private scratch; never decode into a live Track.
class BankFileJob {
   public:
    enum class Result {
        Idle,
        Working,
        Saved,
        Indexed,
        VoiceRead,
        PresetRead,
        Cancelled,
        BadName,
        Exists,
        NoSpace,
        MissingSample,
        NotFound,
        EmptySlot,
        Invalid,
        IoError
    };
    // No source creates an empty Bank. With a source, the new Bank copies it
    // (Presets and Voices, Voice documents byte for byte). with_samples also
    // copies each Voice's WAVs beside the new Bank and rewrites their paths; it
    // needs `scratch` for one decoded Voice.
    bool SaveCopy(const char* name,
                  uint32_t request_id,
                  const char* source = nullptr,
                  bool with_samples = false,
                  Wxv::VoiceFile* scratch = nullptr);
    // Compose a new Bank from records supplied one at a time (Save as Bank).
    // After ComposeReady(), AppendPreset() writes each Preset in ascending slot
    // order (its Voice references are Voice Pool slot numbers), AppendVoice() each
    // validated WXV in ascending slot order; FinishCompose() publishes
    // through the same temporary file, checked close and rename as SaveCopy.
    // Free space is admitted for an estimate from the record counts (a Voice's
    // size is known only once it is snapshotted); a write that outgrows the card
    // fails with an I/O or no-space error and removes its temporary file.
    bool Compose(const char* name, uint32_t request_id, uint16_t presets, uint16_t voices);
    // The same, but into a caller-chosen directory entry (a Project folder's
    // sounds Bank): `temporary` is the full path of the new file, `name` the Bank's
    // label. Nothing is created but that file, and FinishCompose() leaves the
    // closed file in place, Result::Saved, for the caller to rename into position
    // (the caller owns it from then on).
    bool ComposeAt(const char* temporary,
                   const char* name,
                   uint32_t request_id,
                   uint16_t presets,
                   uint16_t voices);
    // Read from `path` (a full card path; the caller keeps it alive) instead of
    // banks/<name>.wxb for every LoadIndex / ReadPreset / ReadVoice until cleared
    // with nullptr. Used by a Project Load, whose sounds Bank is not in the Banks
    // folder. The name passed to those calls is then only a label.
    void SourceOverride(const char* path) { source_override_ = path; }
    bool ComposeReady() const { return result_ == Result::Working && phase_ == Phase::ComposeWait; }
    bool AppendPreset(uint8_t slot, const Preset& preset);
    bool AppendVoice(uint8_t entry, const Wxv::VoiceFile& document);
    bool FinishCompose();
    bool LoadIndex(const char* name);
    // Decode one Voice (by Voice slot number) / one Preset slot of the named Bank
    // into private scratch. A Preset keeps Voice slot numbers in its refs.
    // With `known`, the caller's already-published index for the same Bank is
    // used instead of scanning the whole file again for every record; the
    // record framing is still validated at its offset.
    bool ReadVoice(const char* name,
                   uint8_t entry,
                   Wxv::VoiceFile& scratch,
                   const BankFile::Index* known = nullptr);
    bool ReadPreset(const char* name,
                    uint8_t slot,
                    Preset& out,
                    const BankFile::Index* known = nullptr);
    void Pump();
    void Cancel();
    bool Busy() const { return result_ == Result::Working; }
    Result Status() const { return result_; }
    // Only usable after Indexed, VoiceRead or PresetRead. Working/failure never
    // authorizes publication; the session owner keeps its old index separately.
    const BankFile::Index& Index() const { return index_; }
    uint32_t FileBytes() const { return bytes_; }
    // Foreground diagnostic label for the next Pump; not a wire enum.
    const char* StepName() const;
    BankFileJob() = default;
    BankFileJob(const BankFileJob&) = delete;
    BankFileJob& operator=(const BankFileJob&) = delete;

   private:
    enum class Phase {
        OpenSource,
        Scan,
        Prepare,
        PreflightSamples,
        CheckSpace,
        MakeRoot,
        MakeBanks,
        CheckDestination,
        MakeSampleRoot,
        MakeSampleDir,
        OpenSave,
        Write,
        Copy,
        CopySampleOpen,
        CopySampleChunk,
        Publish,
        ReadSlot,
        ComposeWait
    };
    bool Begin(const char* name);
    bool ReadSourceVoice(uint8_t entry);
    bool SamplePath(uint8_t flat, char* path, size_t bytes) const;
    void CloseSampleFiles(bool discard_partial);
    void Finish(Result result);
    bool CloseFiles();
    bool Seek(uint32_t offset);
    static bool Read(void*, void*, size_t);
    static bool Write(void*, const void*, size_t);
    static bool Eof(void*);
    FIL input_{}, output_{};
    FIL sample_input_{}, sample_output_{};
    BankFile::Index index_{};
    std::optional<BankFile::IndexDecoder> decoder_;
    std::optional<BankFile::Encoder> encoder_;
    Wxv::VoiceFile* scratch_ = nullptr;
    Wxv::VoiceFile* portable_doc_ = nullptr;
    Preset* preset_out_ = nullptr;
    char name_[24]{}, source_[96]{}, destination_[96]{}, temporary_[112]{};
    char sample_destination_[Wxv::kPathBytes]{};
    alignas(32) uint8_t sample_block_[4096]{};
    uint64_t sample_bytes_ = 0;
    uint16_t sample_files_ = 0;
    uint16_t scan_slot_ = 0;
    uint8_t flat_zone_ = 0;
    uint32_t bytes_ = 0;
    bool compose_ = false, keep_temp_ = false;
    const char* source_override_ = nullptr;  // caller-owned; see SourceOverride()
    int composed_preset_ = -1, composed_voice_ = -1;
    uint16_t slot_ = 0;  // 0..127 Presets, then 128..255 Voice-table entries
    uint8_t read_entry_ = 0;
    bool saving_ = false, input_open_ = false, output_open_ = false;
    bool with_samples_ = false, sample_input_open_ = false, sample_output_open_ = false;
    bool owned_temp_ = false, io_failed_ = false, index_known_ = false;
    Phase phase_ = Phase::OpenSource;
    Result result_ = Result::Idle;
};
}  // namespace WaveX::Storage
