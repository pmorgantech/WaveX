#pragma once
#include "audio/sample_pool_stage.hpp"
#include "audio/sfz_loader.hpp"
#include "bank_file_job.hpp"

namespace WaveX::Storage {
// Foreground Bank owner. All competing storage/Pool/Track edits are excluded
// while Busy(). FIL windows stay in AXI SRAM; large import scratch uses the
// sample allocator. Files are immutable: Save as Bank and Save copy publish new
// named files. A Bank holds Presets plus the Voices they reference (Bank 3.0,
// Voice/Preset roadmap Stage 6c); the Voice and Preset Pools are the only live
// sets.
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
    // Save as Bank: writes the occupied Preset slots (empty selection: all) at
    // their own numbers plus each Voice they reference once, into a new named
    // Bank that becomes the open Bank on success. Never replaces an existing
    // file. Status().omitted reports the Voices no saved Preset references.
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
    // Program-Change-enabled Track, synchronously; no card access. No queue:
    // busy or unmatched events are ignored. True when the Tracks play that slot.
    bool ProgramChange(const Protocol::MidiProgramMessage&, bool external_busy = false);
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
    // Staging lives in the sample allocator (SDRAM), never in AXI SRAM.
    struct Candidate {
        Wxv::VoiceFile document;
        AudioEngine::VoicePool voices;
        AudioEngine::PresetPool presets;
        AudioEngine::Tracks tracks{&voices, &presets};
        // The selected Bank Presets as read, indexed by Bank slot. Their refs
        // are Voice-table indices until the commit remaps them.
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
        ImportNext,
        ImportCommit,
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
    Candidate* candidate_ = nullptr;
    wxsamp_t candidate_mem_{};
    std::optional<AudioEngine::SamplePoolStage> stage_;
    Protocol::BankOpMessage request_;
    Protocol::BankStatusMessage status_;
    uint16_t import_cursor_ = 0;  // next Bank Preset slot or Voice-table entry of the active job
    VoiceSlotMask import_slots_;  // destination Voice Pool slots of the active import
    // Import: Voice-table entry -> destination Voice Pool slot (kNoVoice if none
    // or failed). Export: table entry -> the working Voice Pool slot it saves.
    uint8_t voice_map_[BankFile::kVoiceEntries]{};
    uint32_t voice_needed_[4]{};  // import: Voice-table entries the selected Presets name
    uint8_t export_count_ = 0;    // export: table entries assigned so far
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
    bool import_reply_ = false;
    uint32_t program_id_ = 0;
    Phase phase_ = Phase::Idle;
    bool reply_ = false;
};
}  // namespace WaveX::Storage
