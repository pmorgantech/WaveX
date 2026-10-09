#pragma once
#include "audio/mixer_control_handoff.hpp"
#include "audio/sample_pool_stage.hpp"
#include "audio/sfz_loader.hpp"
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
class ProjectSession {
   public:
    struct Boundary {
        bool (*stop_voices)();  // called only after callback acknowledges transport pause
        void (*publish)();      // republish live bindings after commit or rollback
        Protocol::GlobalLfoSettings (*read_global_lfo)() = nullptr;
        void (*restore_global_lfo)(const Protocol::GlobalLfoSettings&) = nullptr;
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
    bool BlocksEdits() const {
        return status_.busy || patterns_.BlocksEdits() || songs_.BlocksEdits();
    }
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
        Snapshot,
        Save,
        Pause,
        Read,
        Stage,
        Bank,
        LoadTrack,
        SampleEdits,
        Commit,
        Install,
        Cleanup
    };
    struct Candidate {
        BankFile::Index bank;
        char bank_name[24]{};
        AudioEngine::VoicePool voices;
        AudioEngine::PresetPool presets;
        AudioEngine::Tracks tracks{&voices, &presets};
        AudioEngine::SamplePool::Record records[AudioEngine::SamplePool::kCapacity];
        AudioEngine::SamplePool pool{records};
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
    void SnapshotPath(uint8_t track, char* out, size_t size) const;
    bool Allocate(uint32_t bytes, wxsamp_t&, void**);
    uint8_t FileError() const;
    uint8_t VoiceError(uint8_t error) const;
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
    Candidate* candidate_ = nullptr;
    wxsamp_t current_mem_{}, scratch_mem_{}, candidate_mem_{};
    std::optional<AudioEngine::SamplePoolStage> pool_stage_;
    Protocol::ProjectOpMessage request_;
    Protocol::ProjectStatusMessage status_;
    Protocol::SceneStatusMessage scene_status_;
    Phase phase_ = Phase::Idle;
    uint32_t clone_offset_ = 0;
    uint16_t sample_ = 0;
    VoiceSlotMask owned_snapshots_;
    uint32_t voice_ids_[kVoicePoolCapacity]{};
    uint8_t track_ = 0, result_ = Protocol::PROJECT_OK;
    bool reply_ = false, owned_directory_ = false, paused_ = false, track_started_ = false;
    bool scene_reply_ = false;
    uint32_t scene_revision_ = 0;
    char directory_[96]{};
};
}  // namespace WaveX::Storage
