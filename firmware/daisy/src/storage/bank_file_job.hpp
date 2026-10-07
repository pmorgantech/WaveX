#pragma once

#include "ff.h"

#include "wxcf/bank_file.hpp"
#include <optional>

namespace WaveX::Storage {
// Foreground-only SD transactions, not a runtime Bank/Track owner. Place this
// FIL-bearing object in AXI SRAM. The caller serializes card jobs and preserves
// the source file and borrowed WXI document until Busy() becomes false.
// ReadInstrument needs private scratch; never decode into a live Track.
class BankFileJob {
   public:
    enum class Result {
        Idle,
        Working,
        Saved,
        Indexed,
        InstrumentRead,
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
    // No source creates an empty Bank. edit_slot -1 copies unchanged; a selected
    // slot with nullptr document clears it. A document must be validated WXI.
    bool SaveCopy(const char* name,
                  uint32_t request_id,
                  const char* source = nullptr,
                  int edit_slot = -1,
                  const Wxi::InstrumentFile* document = nullptr,
                  bool with_samples = false,
                  Wxi::InstrumentFile* scratch = nullptr);
    // Transfers the serialized document into a new Bank; never edits the source file.
    bool TransferCopy(const char* name,
                      uint32_t request_id,
                      const char* source,
                      uint8_t source_slot,
                      uint8_t destination_slot,
                      bool move);
    // Compose a new Bank from documents supplied one at a time (Save as Bank).
    // After ComposeReady(), AppendDocument() writes each validated WXI in
    // ascending slot order; FinishCompose() publishes through the same
    // temporary file, checked close and rename as SaveCopy. Free space is
    // admitted for the Bank size cap, since sizes are known only per append.
    bool Compose(const char* name, uint32_t request_id);
    bool ComposeReady() const { return result_ == Result::Working && phase_ == Phase::ComposeWait; }
    bool AppendDocument(uint8_t slot, const Wxi::InstrumentFile& document);
    bool FinishCompose();
    bool LoadIndex(const char* name);
    bool ReadInstrument(const char* name, uint8_t slot, Wxi::InstrumentFile& scratch);
    void Pump();
    void Cancel();
    bool Busy() const { return result_ == Result::Working; }
    Result Status() const { return result_; }
    // Only usable after Indexed or InstrumentRead. Working/failure never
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
    int SourceSlot(uint8_t output_slot) const;
    bool ReadSourceDocument(uint8_t slot);
    bool SamplePath(uint8_t flat, char* path, size_t bytes) const;
    void CloseSampleFiles(bool discard_partial);
    void Finish(Result result);
    bool CloseFiles();
    static bool Read(void*, void*, size_t);
    static bool Write(void*, const void*, size_t);
    static bool Eof(void*);
    FIL input_{}, output_{};
    FIL sample_input_{}, sample_output_{};
    BankFile::Index index_{};
    std::optional<BankFile::IndexDecoder> decoder_;
    std::optional<BankFile::Encoder> encoder_;
    const Wxi::InstrumentFile* document_ = nullptr;
    Wxi::InstrumentFile* scratch_ = nullptr;
    Wxi::InstrumentFile* portable_doc_ = nullptr;
    char name_[24]{}, source_[96]{}, destination_[96]{}, temporary_[112]{};
    char sample_destination_[Wxi::kPathBytes]{};
    alignas(32) uint8_t sample_block_[4096]{};
    uint64_t sample_bytes_ = 0;
    uint16_t sample_files_ = 0;
    uint16_t scan_slot_ = 0;
    uint8_t flat_zone_ = 0;
    uint32_t bytes_ = 0;
    int edit_slot_ = -1, source_slot_ = -1, destination_slot_ = -1;
    bool move_slot_ = false;
    bool compose_ = false;
    int composed_slot_ = -1;
    uint16_t slot_ = 0;
    bool saving_ = false, input_open_ = false, output_open_ = false;
    bool with_samples_ = false, sample_input_open_ = false, sample_output_open_ = false;
    bool owned_temp_ = false, io_failed_ = false;
    Phase phase_ = Phase::OpenSource;
    Result result_ = Result::Idle;
};
}  // namespace WaveX::Storage
