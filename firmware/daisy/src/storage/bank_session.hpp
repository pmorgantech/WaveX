#pragma once
#include "audio/bank_map.hpp"
#include "audio/sample_pool_stage.hpp"
#include "audio/sfz_loader.hpp"
#include "bank_file_job.hpp"

namespace WaveX::Storage {
// Foreground Bank owner. All competing storage/Pool/Track edits are excluded
// while Busy(). FIL windows stay in AXI SRAM; large recall scratch uses the
// sample allocator. Files are immutable: edits always publish named copies.
class BankSession {
   public:
    struct Boundary {
        bool (*stop_tracks)(uint16_t);
        void (*publish)();
    };
    BankSession(SampleMemMgr&, AudioEngine::SamplePool&, uint8_t*, uint32_t, Boundary);
    ~BankSession();
    BankSession(const BankSession&) = delete;
    BankSession& operator=(const BankSession&) = delete;
    bool Request(const Protocol::BankOpMessage&, bool external_busy = false);
    bool RequestSlotOperation(const Protocol::BankSlotOpMessage&, bool external_busy = false);
    // Copies selected occupied slots of the open Bank into the Instrument Pool
    // (architecture.md §5.3). Add places each sound at its own slot number when
    // free, else the first free slot; Replace uses the same numbers, retargets
    // the Tracks that used a replaced sound and requires BANK_CONFIRM_REPLACE.
    // Everything stages privately and commits all or nothing.
    bool RequestImport(const Protocol::BankImportMessage&, bool external_busy = false);
    // Save as Bank / Export selected: snapshots each selected occupied Pool slot
    // (empty selection: all) into the same slot number of a new named Bank,
    // which becomes the open Bank on success. Never replaces an existing file.
    bool RequestExport(const Protocol::BankExportMessage&, bool external_busy = false);
    // Pool slot the last accepted import placed Bank slot `bank_slot` into, or
    // kNoInstrument when that slot was not selected.
    uint8_t ImportDestination(uint8_t bank_slot) const {
        return bank_slot < BankFile::kSlots ? import_destination_[bank_slot] : kNoInstrument;
    }
    // One reply per completed import, sent after its status.
    bool ImportResultPending() const { return import_reply_ && !reply_; }
    void ImportResultSent() { import_reply_ = false; }
    const Protocol::BankImportResultMessage& ImportResult() const { return import_result_; }
    // Foreground only. No queue: busy or unmatched events are ignored.
    bool ProgramChange(const Protocol::MidiProgramMessage&, bool external_busy = false);
    void SelectBank(const Protocol::MidiCcMessage&, bool external_busy = false);
    void MapRequest(const Protocol::BankMapOpMessage&, bool external_busy = false);
    const Protocol::BankMapStatusMessage& MapStatus() const { return map_status_; }
    bool MapReplyPending() const { return map_reply_; }
    void MapReplySent() { map_reply_ = false; }
    void Pump();
    bool Busy() const { return status_.busy != 0; }
    bool ReplyPending() const { return reply_; }
    void ReplySent() { reply_ = false; }
    const Protocol::BankStatusMessage& Status() const { return status_; }
    const char* StepName() const;

   private:
    friend class ProjectSession;
    // Project transactions hold the foreground storage lease. Capture uses the
    // file identity, not the embedded display name. Restore cannot perform I/O
    // or fail: call only with a validated index/name at the Project commit.
    void CaptureProjectPath(char (&path)[Protocol::BROWSE_PATH_MAX]) const;
    static bool ProjectBankName(const char* path, char (&name)[24]);
    void RestoreProject(const char* name, const BankFile::Index& index);
    struct Candidate {
        Wxi::InstrumentFile document;
        AudioEngine::InstrumentPool instruments;
        AudioEngine::Tracks tracks{&instruments};
        AudioEngine::SamplePool::Record records[AudioEngine::SamplePool::kCapacity];
        AudioEngine::SamplePool pool{records};
        // Import preflight: path hashes of new samples already counted.
        uint32_t counted[AudioEngine::SamplePool::kCapacity]{};
        uint16_t counted_count = 0;
        // Resident samples the incoming sounds use; Replace complete set keeps them.
        uint32_t kept[AudioEngine::SamplePool::kCapacity]{};
        uint16_t kept_count = 0;
    };
    enum class Phase {
        Idle,
        Begin,
        File,
        Snapshot,
        Index,
        Stage,
        Load,
        Commit,
        PreloadNext,
        ImportProbeNext,
        ImportNext,
        ImportCommit,
        ExportFile,
        ExportNext,
        ExportSnapshot
    };
    static void CountProbedSample(void*, const char*, uint32_t, bool);
    bool BeginCompleteSetSound();
    void CompleteSetSoundFailed();
    bool IsImport() const;
    bool PlanImport(const Protocol::BankImportMessage&);
    bool BeginRequest(const Protocol::BankOpMessage&,
                      bool external_busy,
                      uint16_t targets,
                      int source_slot = -1);
    void Finish(uint8_t);
    void RefreshSlot();
    void Cleanup();
    uint8_t FileError() const;
    uint8_t InstrumentError(uint8_t) const;
    SampleMemMgr& memory_;
    AudioEngine::SamplePool& pool_;
    uint8_t* io_;
    uint32_t io_bytes_;
    Boundary boundary_;
    BankFileJob file_;
    BankFile::Index index_{};
    BankMap map_;
    Protocol::BankMapStatusMessage map_status_;
    uint16_t selected_bank_ = 0;
    bool bank_selected_ = false, map_reply_ = false;
    Candidate* candidate_ = nullptr;
    wxsamp_t candidate_mem_{};
    std::optional<AudioEngine::SamplePoolStage> stage_;
    Protocol::BankOpMessage request_;
    Protocol::BankStatusMessage status_;
    uint16_t preload_slot_ = 0, recall_targets_ = 0;
    InstrumentSlotMask import_slots_;  // destination Pool slots of the active import
    uint8_t import_destination_[BankFile::kSlots]{};
    uint8_t import_retarget_slot_[AudioEngine::kNumTracks]{};
    uint16_t import_retargeted_ = 0;
    Protocol::BankImportResultMessage import_result_;
    bool import_probing_ = false;
    uint64_t import_needed_ = 0;
    uint32_t import_available_ = 0;
    uint16_t import_new_samples_ = 0, import_free_samples_ = 0;
    bool import_counted_ = false, import_overflow_ = false;
    bool import_cleared_ = false;  // Replace complete set released the outgoing sounds
    uint8_t import_failures_ = 0;
    uint8_t import_track_slots_[AudioEngine::kNumTracks]{};
    InstrumentSlotMask export_slots_;
    uint16_t export_slot_ = 0;
    bool import_reply_ = false;
    uint32_t program_id_ = 0;
    int source_slot_ = -1;
    Phase phase_ = Phase::Idle;
    bool reply_ = false;
};
}  // namespace WaveX::Storage
