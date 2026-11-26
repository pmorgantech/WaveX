#pragma once
#include "audio/sample_pool_stage.hpp"
#include "audio/sfz_loader.hpp"
#include "audio/stop_state.hpp"
#include "bank_file_job.hpp"

namespace WaveX::Storage {
// Foreground Bank owner. All competing storage/Pool/Track edits are excluded
// while Busy(). FIL windows stay in AXI SRAM; large import scratch uses the
// sample allocator. Files are immutable: Save as Bank and Save copy publish new
// named files. A Bank holds the Voice Pool and Preset Pool, or a selected subset
// of Presets with the Voices they name (Bank 4.0, Voice/Preset roadmap Stage 7c);
// the Voice and Preset Pools are the only live sets. A Project's folder Bank
// (sounds.wxb) is written and loaded through the same paths: ProjectSession
// drives BeginProjectExport / BeginProjectSounds.
class BankSession {
   public:
    struct Boundary {
        AudioEngine::StopState (*stop_tracks)(uint16_t);
        void (*publish)();
    };
    BankSession(SampleMemMgr&, AudioEngine::SamplePool&, uint8_t*, uint32_t, Boundary);
    ~BankSession();
    BankSession(const BankSession&) = delete;
    BankSession& operator=(const BankSession&) = delete;
    // BANK_GET (Preset slot readback), BANK_NEW, BANK_OPEN and BANK_SAVE_COPY.
    bool Request(const Protocol::BankOpMessage&, bool external_busy = false);
    // Copies selected Presets of the open Bank, with the Voices they reference,
    // into the Project's Preset Pool and Voice Pool (architecture.md §5.3). Add
    // places each Preset at its own slot number when free, else the first free
    // slot; Replace overwrites the same slot numbers (the Presets keep their
    // identity, so Tracks keep their slot numbers) and requires
    // BANK_CONFIRM_REPLACE; BANK_IMPORT_ALL replaces both whole pools. Voices
    // always go to free Voice Pool slots (no resident Voice is reused). Add and
    // Replace stage everything privately and commit all or nothing; every mode
    // preflights Voice and Preset slots, sample memory and Sample Pool records
    // before it changes anything.
    bool RequestImport(const Protocol::BankImportMessage&, bool external_busy = false);
    // Save as Bank: an empty selection writes the whole set (every Preset and every
    // Voice, referenced or not) and a selection writes those Presets with only the
    // Voices they name, all at their own slot numbers, into a new named Bank that
    // becomes the open Bank on success. Never replaces an existing file.
    // Status().omitted reports the live Voices the file does not hold.
    bool RequestExport(const Protocol::BankExportMessage&, bool external_busy = false);
    // Preset Pool slot the last accepted import placed Bank Preset `bank_slot`
    // into, or kNoPreset when that Preset was not imported.
    uint8_t ImportDestination(uint8_t bank_slot) const {
        return bank_slot < BankFile::kPresetSlots ? import_result_.destination[bank_slot]
                                                  : kNoPreset;
    }
    // One reply per completed import, sent after its status.
    bool ImportResultPending() const { return import_reply_ && !reply_; }
    void ImportResultSent() { import_reply_ = false; }
    const Protocol::BankImportResultMessage& ImportResult() const { return import_result_; }
    // Foreground only. Selects resident Preset slot `program` for every matching
    // Program-Change-enabled Track; no card access. Busy or unmatched events are
    // ignored. True when the Tracks play that slot. One whose Track stop is still
    // pending waits, its Tracks silent, and the latest such event runs again from
    // ResumeProgramChange.
    bool ProgramChange(const Protocol::MidiProgramMessage&, bool external_busy = false);
    void ResumeProgramChange(bool external_busy = false) {
        if (program_deferred_)
            ProgramChange(deferred_program_, external_busy);
    }
    // Main loop. A Project transaction's Bank job is pumped by ProjectSession instead
    // (PumpProject), so one pump per loop turn drives it.
    void Pump();
    bool Busy() const { return status_.busy != 0 || project_active_; }
    bool ReplyPending() const { return reply_; }
    void ReplySent() { reply_ = false; }
    const Protocol::BankStatusMessage& Status() const { return status_; }
    const char* StepName() const;

   private:
    friend class ProjectSession;
    // Project transactions hold the foreground storage lease and pump this owner
    // through Pump() like any Bank job; none of it touches the open Bank, its
    // revision or the status messages.
    //
    // Project Save: writes the whole set as a Bank 4.0 file at `temporary` (a full
    // path in the Project's folder) and leaves the closed file there for the caller
    // to rename into place. Done when ProjectDone().
    bool BeginProjectExport(const char* temporary, const char* label, uint32_t request_id);
    // Project Load: Replace complete set from the Bank file at `path` (kept alive by
    // the caller), whose already decoded `index` the caller also keeps alive. Same
    // preflight and point of no return as BANK_IMPORT_ALL; an empty Bank is valid and
    // clears the sounds. ProjectResult() is a BankError: BANK_OK, BANK_PARTIAL
    // (the outgoing sounds were released, some Voices or Presets failed) or a
    // refusal that changed nothing.
    bool BeginProjectSounds(const char* path, const BankFile::Index* index, uint32_t request_id);
    void PumpProject() { Advance(); }
    bool ProjectDone() const { return project_done_; }
    uint8_t ProjectResult() const { return project_error_; }
    void ProjectReleased() { project_done_ = false; }
    // Staging lives in the sample allocator (SDRAM), never in AXI SRAM.
    struct Candidate {
        Wxv::VoiceFile document;
        AudioEngine::VoicePool voices;
        AudioEngine::PresetPool presets;
        AudioEngine::Tracks tracks{&voices, &presets};
        // The selected Bank Presets as read, indexed by Bank slot. Their refs
        // are the Bank's Voice slot numbers until the commit remaps them.
        Preset incoming[BankFile::kPresetSlots];
        AudioEngine::SamplePool::Record records[AudioEngine::SamplePool::kCapacity];
        AudioEngine::SamplePool pool{records};
        // Import preflight: path hashes of new samples already counted.
        uint32_t counted[AudioEngine::SamplePool::kCapacity]{};
        uint16_t counted_count = 0;
        // Resident samples the incoming Voices use; Replace complete set keeps them.
        uint32_t kept[AudioEngine::SamplePool::kCapacity]{};
        uint16_t kept_count = 0;
    };
    enum class Phase {
        Idle,
        Begin,
        File,
        Index,
        Stage,
        Load,
        ImportPresetNext,
        ImportProbeNext,
        ImportClear,  // Replace complete set: stop every Track, release the outgoing set
        ImportNext,
        ImportCommit,
        ImportCommitStop,  // Add / Replace: stop the retargeted Tracks, then commit
        ImportFinish,
        ExportFile,
        ExportPresetNext,
        ExportNext,
        ExportSnapshot
    };
    static void CountProbedSample(void*, const char*, uint32_t, bool);
    bool BeginCompleteSetSound();
    void CompleteSetSoundFailed();
    bool IsImport() const;
    void Advance();
    AudioEngine::SfzLoader::SampleMetadataAuthority Authority() const;
    const BankFile::Index& Idx() const { return ext_index_ ? *ext_index_ : index_; }
    // The Bank label the file job validates; with a source override it is only a label.
    const char* SourceName() const { return ext_index_ ? "Sounds" : status_.name; }
    bool PlanExport(const Protocol::BankExportMessage&, bool allow_empty = false);
    // Planning: Preset destinations at the request, Voice destinations once the
    // selected Presets are read. Both leave the live pools untouched.
    uint8_t PlanPresets(const Protocol::BankImportMessage&, bool all);
    uint8_t PlanVoices();
    bool Selected(uint16_t bank_slot) const;
    uint8_t NextNeededVoice();
    bool AbsorbPreset();
    bool InstallPresets(uint16_t& retargeted);
    bool BeginRequest(const Protocol::BankOpMessage&, bool external_busy);
    void Finish(uint8_t);
    void RefreshSlot();
    void Cleanup();
    uint8_t FileError() const;
    uint8_t VoiceError(uint8_t) const;
    SampleMemMgr& memory_;
    AudioEngine::SamplePool& pool_;
    uint8_t* io_;
    uint32_t io_bytes_;
    Boundary boundary_;
    BankFileJob file_;
    BankFile::Index index_{};
    const BankFile::Index* ext_index_ = nullptr;  // a Project Load's sounds Bank index
    Candidate* candidate_ = nullptr;
    wxsamp_t candidate_mem_{};
    std::optional<AudioEngine::SamplePoolStage> stage_;
    Protocol::BankOpMessage request_;
    Protocol::BankStatusMessage status_;
    uint16_t import_cursor_ = 0;  // next Bank Preset slot or Voice-table entry of the active job
    VoiceSlotMask import_slots_;  // destination Voice Pool slots of the active import
    // Import: Bank Voice slot -> destination Voice Pool slot (kNoVoice if none or
    // failed).
    uint8_t voice_map_[BankFile::kVoiceEntries]{};
    uint32_t voice_needed_[4]{};  // import: Bank Voice slots to bring (named or all)
    Protocol::BankImportResultMessage import_result_;  // also holds the Preset plan
    bool import_probing_ = false;
    uint64_t import_needed_ = 0;
    uint32_t import_available_ = 0;
    uint16_t import_new_samples_ = 0, import_free_samples_ = 0;
    uint8_t import_voices_needed_ = 0, import_voices_free_ = 0;
    uint8_t import_presets_needed_ = 0, import_presets_free_ = 0;
    bool import_counted_ = false, import_overflow_ = false;
    bool import_cleared_ = false;  // Replace complete set released the outgoing sounds
    uint16_t import_failures_ = 0;
    VoiceSlotMask export_wanted_;  // export: Preset slots selected (bit n = Preset slot n)
    VoiceSlotMask export_voices_;  // export: Voice Pool slots written (bit n = Voice slot n)
    bool project_active_ = false, project_done_ = false;
    uint8_t project_kind_ = 0;  // 0 none, 1 Project Save export, 2 Project Load import
    uint8_t project_error_ = 0;
    uint8_t import_skipped_ = 0;  // Bank Voices the last import did not bring
    bool import_reply_ = false;
    uint32_t program_id_ = 0;
    Protocol::MidiProgramMessage deferred_program_{};
    bool program_deferred_ = false;  // its changing Tracks' maps are revoked
    uint16_t retargeted_ = 0;        // Add / Replace: Tracks whose Preset the commit replaces
    Phase phase_ = Phase::Idle;
    bool reply_ = false;
};
}  // namespace WaveX::Storage
