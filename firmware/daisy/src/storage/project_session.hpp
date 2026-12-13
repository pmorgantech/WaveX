#pragma once
#include "audio/mixer_control_handoff.hpp"
#include "audio/sample_pool_stage.hpp"
#include "audio/sfz_loader.hpp"
#include "audio/stop_state.hpp"
#include "bank_session.hpp"
#include "project_file_job.hpp"
#include "project_patterns.hpp"
#include "project_songs.hpp"
#include "sequencer/pattern_exchange.hpp"
#include "wxcf/bank_file.hpp"

namespace WaveX::Storage {
// Single foreground session/file owner. All session mutations and competing SD
// jobs must be gated while Busy(). Keep this FIL-bearing object in AXI SRAM.
// The allocator owns both the retained Project and private transaction scratch.
//
// Project 4.0 (Voice/Preset roadmap Stage 7c): a Project is the sequence plus its
// sounds, an ordinary Bank file `<project folder>/sounds.wxb`.
//  - Save writes that Bank (the BankSession's whole-set export) and the Project
//    file, both to temporary names, then puts them in place. A failed write leaves
//    the previous Project untouched.
//  - Load checks the Project file and the Bank's index first, then runs the
//    BankSession's Replace complete set against the Bank (preflight, then the
//    outgoing sounds are released and the new ones loaded), then applies the
//    sequence. A missing or refused Bank, or a failed preflight, changes nothing.
//  - New clears the sequence and keeps the current sounds.
//  - Clear sounds (Stage 8a) empties both Pools and unbinds every Track, keeping the
//    sequence and every loaded sample; the sounds then show as unsaved.
// The Daisy owns the unsaved-changes state: Status().dirty compares digests of the
// sounds and of the sequence with those taken at the last Save / Load / New.
class ProjectSession {
   public:
    struct Boundary {
        // Stops every Track without blocking; called only after the callback
        // acknowledges the transport pause. Pending: ask again on a later pump.
        AudioEngine::StopState (*stop_voices)();
        void (*publish)();  // republish live bindings after commit or rollback
        Protocol::GlobalLfoSettings (*read_global_lfo)() = nullptr;
        void (*restore_global_lfo)(const Protocol::GlobalLfoSettings&) = nullptr;
        // Live counterpart to PatternExchange's captured revision and settings.
        const Sequencer::SequencerTransport* transport = nullptr;
    };
    ProjectSession(SampleMemMgr&,
                   AudioEngine::SamplePool&,
                   BankSession&,
                   Sequencer::PatternExchange&,
                   AudioEngine::MixerControlHandoff&,
                   uint8_t* io,
                   uint32_t bytes,
                   Boundary);
    ~ProjectSession();  // caller must drain any callback-owned exchange first
    // PROJECT_GET, PROJECT_SAVE_COPY (a new name), PROJECT_SAVE (overwrite the current
    // name), PROJECT_LOAD, PROJECT_NEW and PROJECT_CLEAR_SOUNDS. Load / New refuse with
    // PROJECT_UNSAVED when changes would be lost and the request does not carry
    // PROJECT_DISCARD_CHANGES; Clear sounds does so when the sounds are unsaved. Clear
    // sounds (Stage 8a) needs no job: it returns false like a refusal and the outcome
    // is in Status() (completed_op, error, dirty), now or, while its Track stop is
    // pending, from a later Pump() (the status shows it busy meanwhile).
    bool Request(const Protocol::ProjectOpMessage&, bool external_busy = false);
    bool RequestPattern(const Protocol::SeqSlotOpMessage&, bool external_busy = false);
    bool RequestSong(const Protocol::SeqSongOpMessage&, bool external_busy = false);
    bool RequestScene(const Protocol::SceneOpMessage&, bool external_busy = false);
    const Protocol::SceneStatusMessage& SceneStatus() const { return scene_status_; }
    bool SceneReplyPending() const { return scene_reply_; }
    void SceneReplySent() { scene_reply_ = false; }
    // Main-loop only. Scene definitions live in the retained Project and are
    // copied into the save candidate; Song playback loans that Project to the
    // callback, so it cannot be mutated until the loan ends.
    bool StoreScene(uint8_t slot, const char* name);
    ProjectSongs& Songs() { return songs_; }
    ProjectPatterns& Patterns() { return patterns_; }
    void Pump();
    // PROJECT_DIRTY_* bits: sounds / sequence changed since the last Save, Load or New.
    // Refreshed on every request and periodically from Pump(); the status carries it.
    uint8_t Dirty() {
        RefreshDirty();
        return status_.dirty;
    }
    void RefreshDirty();
    bool BlocksEdits() const {
        return status_.busy || patterns_.BlocksEdits() || songs_.BlocksEdits();
    }
    void SetRecoveryFailed(bool failed) { recovery_failed_ = failed; }
    bool Busy() const {
        return status_.busy || scene_status_.busy || patterns_.Busy() || songs_.Busy();
    }
    const Protocol::ProjectStatusMessage& Status() const { return status_; }
    bool ReplyPending() const { return reply_; }
    void ReplySent() { reply_ = false; }
    const Sequencer::Project* Current() const { return current_; }

   private:
    enum class Phase {
        Idle,
        Allocate,
        Clone,
        Capture,
        Assets,
        Sounds,   // Save: the BankSession writes the folder Bank
        Prepare,  // Save: the Project file written beside the old one, not yet in place
        Swap,     // Save: the new Bank takes the old one's place
        Save,     // the Project file
        Pause,
        StopVoices,  // Load / New: every Track stopped before the sounds change
        Read,
        Index,   // Load: decode the folder Bank's index
        Import,  // Load: the BankSession's Replace complete set
        Apply,   // Load / New: Tracks, sample edits, mixer and Pattern
        Install,
        Cleanup
    };
    // Load staging in the sample allocator (SDRAM), never AXI SRAM.
    struct SoundsStage {
        BankFile::Index index;
        char path[112]{};
    };
    static bool ReadBank(void*, void*, size_t);
    static bool BankEof(void*);
    void Finish(uint8_t error);
    void Complete();
    void Promote();
    void ReleaseScratch();
    void CaptureSession();
    void RefreshScenes();
    void PumpScene();
    void SoundsPath(char* out, size_t size, const char* leaf) const;
    void Baseline(bool sounds, bool sequence);
    uint32_t SoundsToken() const;
    uint32_t SequenceToken(bool captured = false) const;
    void ApplyTracksAndSequence();
    void ClearSounds();
    bool Allocate(uint32_t bytes, wxsamp_t&, void**);
    uint8_t FileError() const;
    uint8_t BankError(uint8_t error) const;
    SampleMemMgr& memory_;
    AudioEngine::SamplePool& pool_;
    BankSession& bank_;
    Sequencer::PatternExchange& exchange_;
    AudioEngine::MixerControlHandoff& mixer_;
    uint8_t* io_;
    uint32_t io_bytes_;
    Boundary boundary_;
    ProjectPatterns patterns_;
    ProjectSongs songs_;
    ProjectFileJob file_;
    FIL bank_file_{};
    bool bank_open_ = false;
    std::optional<BankFile::IndexDecoder> bank_decoder_;
    Sequencer::Project* current_ = nullptr;
    Sequencer::Project* scratch_ = nullptr;
    SoundsStage* stage_ = nullptr;
    wxsamp_t current_mem_{}, scratch_mem_{}, stage_mem_{};
    Protocol::ProjectOpMessage request_;
    Protocol::ProjectStatusMessage status_;
    Protocol::SceneStatusMessage scene_status_;
    Phase phase_ = Phase::Idle;
    uint32_t clone_offset_ = 0;
    uint16_t sample_ = 0;
    uint8_t result_ = Protocol::PROJECT_OK;
    bool reply_ = false, owned_directory_ = false, paused_ = false;
    bool partial_ = false;  // Load: sounds replaced, but some Voices or sample edits failed
    // Save bookkeeping, so a failure can put every file back: the new Bank still at
    // its temporary name; the new Bank in place; the previous Bank moved aside.
    bool sounds_temp_ = false, sounds_published_ = false, sounds_old_ = false;
    bool scene_reply_ = false;
    bool clearing_ = false;  // Clear sounds waits for its Track stop
    // Unsaved-changes digests: baselines taken at the last Save / Load / New.
    bool recovery_failed_ = false;
    uint32_t captured_sequence_ = 0;
    bool baseline_valid_ = false;
    uint32_t sounds_baseline_ = 0, sequence_baseline_ = 0, dirty_tick_ = 0;
    uint32_t scene_revision_ = 0, scene_edits_ = 0;
    char directory_[96]{};
};
}  // namespace WaveX::Storage
