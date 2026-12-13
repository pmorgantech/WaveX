#include "project_session.hpp"

#include "audio/project_sample_edits.hpp"
#include "bss_static.hpp"
#include "card_space.hpp"
#include "pattern_store.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <type_traits>

namespace WaveX::Storage {
using namespace Protocol;
using namespace AudioEngine;
using Sequencer::Project;
using Exchange = Sequencer::PatternExchange;
ProjectSession::ProjectSession(SampleMemMgr& memory,
                               SamplePool& pool,
                               BankSession& bank,
                               Exchange& exchange,
                               MixerControlHandoff& mixer,
                               uint8_t* io,
                               uint32_t bytes,
                               Boundary boundary)
    : memory_(memory),
      pool_(pool),
      bank_(bank),
      exchange_(exchange),
      mixer_(mixer),
      io_(io),
      io_bytes_(bytes),
      boundary_(boundary),
      patterns_(exchange),
      songs_(exchange) {}
ProjectSession::~ProjectSession() {
    file_.Cancel();
    file_.Discard();
    ReleaseScratch();
    if (current_)
        current_->~Project();
    memory_.release(&current_mem_);
}
bool ProjectSession::Allocate(uint32_t bytes, wxsamp_t& handle, void** out) {
    if (memory_.alloc(bytes, &handle) && memory_.ptr(handle, out))
        return true;
    memory_.release(&handle);
    return false;
}
bool ProjectSession::ReadBank(void* ctx, void* out, size_t bytes) {
    auto& self = *static_cast<ProjectSession*>(ctx);
    UINT read = 0;
    return bytes < 512 && f_read(&self.bank_file_, out, static_cast<UINT>(bytes), &read) == FR_OK &&
           read == bytes;
}
bool ProjectSession::BankEof(void* ctx) {
    return f_eof(&static_cast<ProjectSession*>(ctx)->bank_file_);
}
void ProjectSession::ReleaseScratch() {
    bank_decoder_.reset();
    if (bank_open_) {
        f_close(&bank_file_);
        bank_open_ = false;
    }
    if (stage_) {
        stage_->~SoundsStage();
        stage_ = nullptr;
    }
    memory_.release(&stage_mem_);
    if (scratch_) {
        scratch_->~Project();
        scratch_ = nullptr;
    }
    memory_.release(&scratch_mem_);
}
void ProjectSession::SoundsPath(char* out, size_t size, const char* leaf) const {
    std::snprintf(out, size, "%s/%s", directory_, leaf);
}
// The unsaved-changes digests (see the class comment). The sounds digest covers the
// Voice and Preset Pools and the sample edits a Project saves; the sequence digest
// covers the Tracks' records, the mixer, the global LFO, the transport settings, the
// working Pattern, and the retained Project's Pattern slots, Songs and Scenes.
uint32_t ProjectSession::SoundsToken() const {
    return SfzLoader::SoundsEditToken(pool_);
}
uint32_t ProjectSession::SequenceToken(bool captured) const {
    uint32_t hash = 2166136261u;
    const auto mix = [&hash](uint32_t word) { hash = (hash ^ word) * 16777619u; };
    mix(SfzLoader::TracksEditToken());
    mix(mixer_.Revision());
    // The Scene revision excludes master gain and Solo. Only master is saved.
    uint32_t gain;
    std::memcpy(&gain, &mixer_.Pending().master_gain, sizeof(gain));
    mix(gain);
    mix(patterns_.Edits());
    mix(songs_.Edits());
    mix(scene_edits_);
    if (const auto* transport = boundary_.transport) {
        const auto settings =
            captured ? exchange_.capturedSettings() : transport->SessionSettings();
        mix(captured ? exchange_.capturedEditRevision() : transport->EditRevision());
        mix(settings.tempo_bpm_x100 | (static_cast<uint32_t>(settings.clock_source) << 16) |
            (static_cast<uint32_t>(settings.input_mode) << 24));
        mix(settings.quantize);
    }
    if (boundary_.read_global_lfo) {
        const auto lfo = boundary_.read_global_lfo();
        uint32_t bits;
        std::memcpy(&bits, &lfo.rate_hz, sizeof(bits));
        mix(bits);
        mix(lfo.wave | (static_cast<uint32_t>(lfo.sync_div) << 8) |
            (static_cast<uint32_t>(lfo.restart) << 16));
    }
    return hash ? hash : 1;
}
void ProjectSession::Baseline(bool sounds, bool sequence) {
    if (sounds || !baseline_valid_)
        sounds_baseline_ = SoundsToken();
    if (sequence || !baseline_valid_)
        sequence_baseline_ = SequenceToken();
    baseline_valid_ = true;
}
void ProjectSession::RefreshDirty() {
    if (Busy() || bank_.Busy())
        return;  // a transaction is in flight: keep the last answer
    if (!baseline_valid_)
        Baseline(true, true);
    uint8_t dirty = 0;
    if (SoundsToken() != sounds_baseline_)
        dirty |= PROJECT_DIRTY_SOUNDS;
    if (SequenceToken() != sequence_baseline_)
        dirty |= PROJECT_DIRTY_SEQUENCE;
    if (dirty != status_.dirty) {
        status_.dirty = dirty;
        reply_ = true;
    }
}
bool ProjectSession::Request(const ProjectOpMessage& request, bool external_busy) {
    if (!IsValidProjectOp(request))
        return false;
    status_.request_id = request.request_id;
    reply_ = true;
    RefreshDirty();
    if (request.op == PROJECT_GET || request.request_id == status_.active_request_id ||
        request.request_id == status_.completed_request_id)
        return false;
    const auto reject = [&](uint8_t error) {
        status_.completed_request_id = request.request_id;
        status_.completed_op = request.op;
        status_.error = error;
        return false;
    };
    if (Busy() || bank_.Busy() || external_busy || exchange_.state() != Exchange::State::Idle)
        return reject(PROJECT_BUSY);
    // A second Save could leave two competing backups for the same Bank.
    if (recovery_failed_ && (request.op == PROJECT_LOAD || request.op == PROJECT_SAVE ||
                             request.op == PROJECT_SAVE_COPY))
        return reject(PROJECT_IO);
    request_ = request;
    if (request.op == PROJECT_NEW || request.op == PROJECT_CLEAR_SOUNDS)
        request_.name[0] = 0;
    if (request.op != PROJECT_NEW && request.op != PROJECT_CLEAR_SOUNDS &&
        !PatternFile::ValidName(request.name))
        return reject(PROJECT_BAD_NAME);
    // Save overwrites the Project the session is: only its own name is accepted.
    if (request.op == PROJECT_SAVE &&
        (!status_.name[0] || std::strncmp(request.name, status_.name, sizeof(status_.name)) != 0))
        return reject(PROJECT_BAD_NAME);
    // Load and New replace what is in memory; unsaved work needs an explicit answer.
    if ((request.op == PROJECT_LOAD || request.op == PROJECT_NEW) &&
        !(request.flags & PROJECT_DISCARD_CHANGES) && status_.dirty)
        return reject(PROJECT_UNSAVED);
    // Clear all sounds drops the sounds only, so only unsaved sounds need an answer.
    if (request.op == PROJECT_CLEAR_SOUNDS) {
        if (!(request.flags & PROJECT_DISCARD_CHANGES) && (status_.dirty & PROJECT_DIRTY_SOUNDS))
            return reject(PROJECT_UNSAVED);
        ClearSounds();
        return false;  // synchronous: the status carries the outcome, no job is running
    }
    status_.busy = 1;
    status_.active_request_id = request.request_id;
    status_.active_op = request.op;
    status_.progress = 0;
    status_.failed_track = 0xff;
    status_.error = PROJECT_OK;
    owned_directory_ = paused_ = partial_ = false;
    sounds_temp_ = sounds_published_ = sounds_old_ = false;
    sample_ = 0;
    directory_[0] = 0;
    if (request.op != PROJECT_NEW)
        std::snprintf(directory_, sizeof(directory_), "0:/wavex/projects/%s", request_.name);
    phase_ = Phase::Allocate;
    return true;
}
// Stage 8a (decision 23): foreground only, no card access. Every Track stops through the
// usual boundary before anything changes; the callback then sees only the republished
// (empty) voice maps. Samples stay loaded: Unload is the user's explicit choice.
void ProjectSession::ClearSounds() {
    uint8_t error = PROJECT_OK;
    const StopState stop = boundary_.stop_voices ? boundary_.stop_voices() : StopState::Refused;
    if (stop == StopState::Pending) {
        // Nothing has changed: Pump() asks again once the callback has had a block.
        clearing_ = true;
        status_.busy = 1;
        status_.active_request_id = request_.request_id;
        status_.active_op = PROJECT_CLEAR_SOUNDS;
        return;
    }
    if (clearing_) {
        clearing_ = false;
        status_.busy = 0;
        status_.active_request_id = 0;
        status_.active_op = PROJECT_GET;
        reply_ = true;
    }
    if (stop == StopState::Refused)
        error = PROJECT_AUDIO_BUSY;
    else if (!SfzLoader::ClearAllSounds(pool_))
        error = SfzLoader::Busy() ? PROJECT_BUSY : PROJECT_NO_MEMORY;
    if (boundary_.publish)
        boundary_.publish();  // the emptied maps, or the stopped Tracks' maps on a refusal
    status_.completed_request_id = request_.request_id;
    status_.completed_op = PROJECT_CLEAR_SOUNDS;
    status_.error = error;
    RefreshDirty();  // the sounds (and the Track bindings) now differ from the last save
}
uint8_t ProjectSession::FileError() const {
    switch (file_.Status()) {
        case ProjectFileJob::Result::NoSpace:
            return PROJECT_NO_SPACE;
        case ProjectFileJob::Result::Exists:
            return PROJECT_EXISTS;
        case ProjectFileJob::Result::NotFound:
            return PROJECT_NOT_FOUND;
        case ProjectFileJob::Result::BadName:
            return PROJECT_BAD_NAME;
        case ProjectFileJob::Result::Invalid:
            return PROJECT_BAD_FILE;
        default:
            return PROJECT_IO;
    }
}
uint8_t ProjectSession::BankError(uint8_t error) const {
    switch (error) {
        case BANK_NO_MEMORY:
        case BANK_POOL_FULL:
            return PROJECT_NO_MEMORY;
        case BANK_NO_SPACE:
            return PROJECT_NO_SPACE;
        case BANK_AUDIO_BUSY:
            return PROJECT_AUDIO_BUSY;
        case BANK_EXISTS:
            return PROJECT_EXISTS;
        case BANK_BAD_FILE:
            return PROJECT_SOUNDS_REFUSED;
        case BANK_NOT_FOUND:
            return PROJECT_SOUNDS_MISSING;
        case BANK_BUSY:
            return PROJECT_BUSY;
        case BANK_IO:
            return PROJECT_IO;
        default:
            return PROJECT_DEPENDENCY;
    }
}
void ProjectSession::Finish(uint8_t error) {
    result_ = error;
    file_.Cancel();
    ReleaseScratch();
    exchange_.Retire();
    if (paused_)
        boundary_.publish();  // old session on failure, installed session on success
    paused_ = false;
    phase_ = Phase::Cleanup;
}
void ProjectSession::Complete() {
    const bool loaded = result_ == PROJECT_OK || result_ == PROJECT_PARTIAL;
    status_.busy = 0;
    status_.active_request_id = 0;
    status_.active_op = PROJECT_GET;
    status_.completed_request_id = request_.request_id;
    status_.completed_op = request_.op;
    status_.error = result_;
    if (loaded) {
        Protocol::detail::CopyWireString(status_.name, sizeof(status_.name), request_.name);
        status_.progress = 100;
        const bool saved = request_.op == PROJECT_SAVE || request_.op == PROJECT_SAVE_COPY;
        Baseline(request_.op != PROJECT_NEW, !saved);
        // A live note release can extend a recorded gate during the card write.
        if (saved)
            sequence_baseline_ = captured_sequence_;
        RefreshDirty();
    }
    reply_ = true;
    phase_ = Phase::Idle;
}
void ProjectSession::Promote() {
    if (current_)
        current_->~Project();
    memory_.release(&current_mem_);
    current_ = scratch_;
    current_mem_ = scratch_mem_;
    scratch_ = nullptr;
    scratch_mem_ = {};
}
void ProjectSession::CaptureSession() {
    const auto& settings = exchange_.capturedSettings();
    auto& slot = scratch_->patterns[scratch_->active_pattern];
    slot.used = true;
    slot.pattern = exchange_.foreground();
    const char* name = PatternStore::CurrentName();
    Protocol::detail::CopyWireString(slot.name, sizeof(slot.name), name[0] ? name : "Pattern 1");
    scratch_->tempo_bpm_x100 = settings.tempo_bpm_x100;
    scratch_->clock_source = settings.clock_source;
    scratch_->input_mode = settings.input_mode;
    scratch_->quantize = settings.quantize;
    captured_sequence_ = SequenceToken(true);
    if (boundary_.read_global_lfo)
        scratch_->global_lfo = boundary_.read_global_lfo();
    exchange_.Retire();
    Protocol::detail::CopyWireString(scratch_->name, sizeof(scratch_->name), request_.name);
    std::snprintf(scratch_->sounds, sizeof(scratch_->sounds), "%s", Sequencer::kDefaultSoundsFile);
    const auto& mix = mixer_.Pending();
    scratch_->master_gain = mix.master_gain;
    for (uint8_t t = 0; t < kNumTracks; ++t) {
        auto& target = scratch_->tracks[t];
        target.midi_in = SfzLoader::TrackMidiIn(t);
        target.allocation = SfzLoader::TrackAllocation(t);
        target.arp = SfzLoader::ReadArpState(t).value;
        target.poly_limit = SfzLoader::TrackPolyLimit(t);
        target.priority = SfzLoader::TrackPriority(t);
        target.program_change = SfzLoader::TrackProgramChange(t);
        target.mix = mix.tracks[t];
        target.preset = SfzLoader::TrackPresetSlot(t);  // kNoPreset when none
    }
    // The Voices and Presets are not in this document: the folder Bank holds them.
    phase_ = Phase::Assets;
}
bool ProjectSession::RequestPattern(const SeqSlotOpMessage& request, bool external_busy) {
    const auto position = exchange_.SongPosition();
    const auto slot =
        static_cast<uint8_t>(songs_.Busy() && (position & (1u << 24)) ? position & 0x7f : 0xff);
    return patterns_.Request(request,
                             current_,
                             external_busy || status_.busy || scene_status_.busy || songs_.Busy(),
                             slot);
}
bool ProjectSession::RequestSong(const SeqSongOpMessage& request, bool external_busy) {
    return songs_.Request(
        request, current_, external_busy || status_.busy || scene_status_.busy || patterns_.Busy());
}
bool ProjectSession::StoreScene(uint8_t slot, const char* name) {
    if (slot >= Sequencer::kMaxScenes || !name || !PatternFile::ValidName(name) || Busy() ||
        bank_.Busy() || exchange_.state() != Exchange::State::Idle)
        return false;
    if (!current_) {
        void* bytes = nullptr;
        if (!Allocate(sizeof(Project), current_mem_, &bytes))
            return false;
        current_ = new (bytes) Project();
    }
    if (scene_status_.active_scene == slot)
        scene_status_.active_scene = SCENE_NONE;
    ++scene_edits_;
    auto& scene = current_->scenes[slot];
    scene.used = true;
    Protocol::detail::CopyWireString(scene.name, sizeof(scene.name), name);
    const auto& mix = mixer_.Pending();
    for (uint8_t track = 0; track < Sequencer::kMaxTracks; ++track)
        scene.tracks[track] = mix.tracks[track];
    return true;
}
void ProjectSession::PumpScene() {
    bool applied = false;
    if (scene_status_.busy && mixer_.FinishRecall(applied)) {
        scene_status_.completed_request_id = scene_status_.active_request_id;
        scene_status_.completed_op = SCENE_RECALL;
        scene_status_.error = applied ? SCENE_OK : SCENE_CANCELLED;
        if (applied) {
            scene_status_.active_scene = scene_status_.queued_scene;
            scene_revision_ = mixer_.Revision();
        }
        scene_status_.busy = 0;
        scene_status_.active_request_id = 0;
        scene_status_.queued_scene = SCENE_NONE;
        scene_reply_ = true;
        // After scene_revision_: an edit made during the recall modifies the scene.
        mixer_.ApplyDeferredEdits();
    }
    if (scene_status_.active_scene != SCENE_NONE && scene_revision_ != mixer_.Revision()) {
        scene_status_.active_scene = SCENE_NONE;
        scene_reply_ = true;
    }
}
void ProjectSession::RefreshScenes() {
    PumpScene();
    scene_status_.used_mask = 0;
    for (uint8_t slot = 0; slot < Sequencer::kMaxScenes; ++slot) {
        const auto* scene = current_ ? &current_->scenes[slot] : nullptr;
        if (scene && scene->used)
            scene_status_.used_mask |= static_cast<uint8_t>(1u << slot);
        Protocol::detail::CopyWireString(scene_status_.names[slot],
                                         sizeof(scene_status_.names[slot]),
                                         scene && scene->used ? scene->name : "");
    }
}
bool ProjectSession::RequestScene(const SceneOpMessage& request, bool external_busy) {
    if (!IsValidSceneOp(request))
        return false;
    scene_status_.request_id = request.request_id;
    scene_reply_ = true;
    RefreshScenes();
    if (request.op == SCENE_GET || request.request_id == scene_status_.active_request_id ||
        request.request_id == scene_status_.completed_request_id)
        return false;
    uint8_t error = SCENE_OK;
    if (Busy() || external_busy || bank_.Busy() || exchange_.state() != Exchange::State::Idle)
        error = SCENE_BUSY;
    else if (request.op == SCENE_STORE) {
        if (!PatternFile::ValidName(request.name))
            error = SCENE_BAD_NAME;
        else if (!StoreScene(request.slot, request.name))
            error = SCENE_NO_MEMORY;
    } else if (request.op == SCENE_RECALL) {
        if (!current_ || !current_->scenes[request.slot].used)
            error = SCENE_EMPTY;
        else if (!mixer_.BeginRecall(current_->scenes[request.slot].tracks))
            error = SCENE_BUSY;
        else {
            scene_status_.busy = 1;
            scene_status_.active_request_id = request.request_id;
            scene_status_.queued_scene = request.slot;
            return true;
        }
    } else if (request.op == SCENE_CLEAR) {
        if (!current_ || !current_->scenes[request.slot].used)
            error = SCENE_EMPTY;
        else {
            ++scene_edits_;
            current_->scenes[request.slot] = {};
            if (scene_status_.active_scene == request.slot)
                scene_status_.active_scene = SCENE_NONE;
        }
    } else
        error = SCENE_NOT_READY;
    scene_status_.completed_request_id = request.request_id;
    scene_status_.completed_op = request.op;
    scene_status_.error = error;
    RefreshScenes();
    return error == SCENE_OK;
}
void ProjectSession::Pump() {
    PumpScene();
    if ((++dirty_tick_ & 0xff) == 0)
        RefreshDirty();
    const auto exchange_state = exchange_.state();
    // Capture can finish in the IRQ between the allocation check and the
    // consumer's state read. Defer both until this pump observes completion;
    // otherwise a successful capture can be reported as NO_MEMORY before we
    // have tried to allocate the first Project.
    if (exchange_state == Exchange::State::Capture && (songs_.Busy() || patterns_.Busy()))
        return;
    if (songs_.Busy()) {
        if (!current_ && exchange_state == Exchange::State::Captured) {
            void* bytes = nullptr;
            if (Allocate(sizeof(Project), current_mem_, &bytes))
                current_ = new (bytes) Project();
        }
        songs_.Pump(current_);
        return;
    }
    if (patterns_.Busy()) {
        // Wait for ownership return before allocating or reporting allocation
        // failure; never retire a callback-owned capture buffer.
        if (!current_ && exchange_state == Exchange::State::Captured) {
            void* bytes = nullptr;
            if (Allocate(sizeof(Project), current_mem_, &bytes))
                current_ = new (bytes) Project();
        }
        patterns_.Pump(current_);
        return;
    }
    if (!Busy())
        return;
    if (clearing_) {
        ClearSounds();
        return;
    }
    switch (phase_) {
        case Phase::Idle:
            break;
        case Phase::Allocate: {
            void* bytes = nullptr;
            if (!Allocate(sizeof(Project), scratch_mem_, &bytes)) {
                Finish(PROJECT_NO_MEMORY);
                break;
            }
            scratch_ = new (bytes) Project();  // foreground placement construction; no stack copy
            if (request_.op == PROJECT_SAVE_COPY || request_.op == PROJECT_SAVE) {
                clone_offset_ = 0;
                phase_ = Phase::Clone;
            } else {
                if (!exchange_.Pause()) {
                    Finish(PROJECT_CAPTURE_BUSY);
                    break;
                }
                phase_ = Phase::Pause;
            }
            break;
        }
        case Phase::Clone: {
            static_assert(std::is_trivially_copyable<Project>::value, "bounded Project copy");
            if (current_ && clone_offset_ < sizeof(Project)) {
                const auto n = std::min<size_t>(4096, sizeof(Project) - clone_offset_);
                std::memcpy(reinterpret_cast<uint8_t*>(scratch_) + clone_offset_,
                            reinterpret_cast<const uint8_t*>(current_) + clone_offset_,
                            n);
                clone_offset_ += n;
                break;
            }
            if (!exchange_.Capture())
                Finish(PROJECT_CAPTURE_BUSY);
            else
                phase_ = Phase::Capture;
            break;
        }
        case Phase::Capture:
            if (exchange_.state() == Exchange::State::Captured)
                CaptureSession();
            else if (exchange_.state() == Exchange::State::Failed)
                Finish(PROJECT_CAPTURE_BUSY);
            break;
        case Phase::Assets: {
            const auto space = CheckSaveSpace(0);
            if (space != SaveSpace::Ready) {
                Finish(space == SaveSpace::Full ? PROJECT_NO_SPACE : PROJECT_IO);
                break;
            }
            for (const char* parent: {"0:/wavex", "0:/wavex/projects"}) {
                const auto r = f_mkdir(parent);
                if (r != FR_OK && r != FR_EXIST) {
                    Finish(PROJECT_IO);
                    return;
                }
            }
            const bool replace = request_.op == PROJECT_SAVE;
            char destination[112];
            std::snprintf(destination, sizeof(destination), "%s.wxp", directory_);
            FILINFO info{};
            const auto existing = f_stat(destination, &info);
            if (existing != FR_NO_FILE && !(replace && existing == FR_OK)) {
                Finish(existing == FR_OK ? PROJECT_EXISTS : PROJECT_IO);
                break;
            }
            // A folder with no Project file beside it is what a Save As cut off before
            // its .wxp leaves behind: reuse it. Swap moves aside any Bank it holds.
            FILINFO folder{};
            const auto present = f_stat(directory_, &folder);
            const bool reuse = present == FR_OK && (folder.fattrib & AM_DIR);
            if (present != FR_NO_FILE && !reuse) {
                Finish(present == FR_OK ? PROJECT_EXISTS : PROJECT_IO);  // a file has the name
                break;
            }
            if (!reuse) {
                const auto created = f_mkdir(directory_);
                if (created != FR_OK) {
                    Finish(created == FR_EXIST ? PROJECT_EXISTS : PROJECT_IO);
                    break;
                }
            }
            owned_directory_ = !reuse;
            // The folder Bank, written to a temporary name beside its final one.
            char temporary[128];
            char leaf[40];
            std::snprintf(leaf,
                          sizeof(leaf),
                          ".sounds-%08lx.tmp",
                          static_cast<unsigned long>(request_.request_id));
            SoundsPath(temporary, sizeof(temporary), leaf);
            if (!bank_.BeginProjectExport(temporary, request_.name, request_.request_id)) {
                Finish(PROJECT_BUSY);
                break;
            }
            status_.progress = 5;
            phase_ = Phase::Sounds;
            break;
        }
        case Phase::Sounds: {
            bank_.PumpProject();
            if (!bank_.ProjectDone())
                break;
            const uint8_t error = bank_.ProjectResult();
            bank_.ProjectReleased();
            if (error != BANK_OK) {
                Finish(BankError(error));  // the Bank job removed its own temporary file
                break;
            }
            sounds_temp_ = true;
            status_.progress = 60;
            // Edits for every sample a Voice uses. The Voices' own paths are in the
            // Bank, and unsaved resident audio got its durable path while it was written.
            scratch_->sample_count = 0;
            bool valid = true;
            pool_.ForEach([&](const SamplePool::Record& record) {
                if (!record.voice_owners.Any() || !valid)
                    return;
                if (scratch_->sample_count == Sequencer::kMaxProjectSamples ||
                    !CaptureProjectSample(record.payload,
                                          scratch_->samples[scratch_->sample_count])) {
                    valid = false;
                    return;
                }
                ++scratch_->sample_count;
            });
            if (!valid) {
                Finish(PROJECT_DEPENDENCY);
                break;
            }
            // The Project file is written in full before either Bank moves, and its
            // temporary stays until the end: mount recovery (save_recovery.hpp) puts
            // the previous Bank back for any Save whose temporary is still there.
            if (!file_.SaveCopy(
                    *scratch_, request_.request_id, request_.op == PROJECT_SAVE, true)) {
                Finish(FileError());
                break;
            }
            phase_ = Phase::Prepare;
            break;
        }
        case Phase::Prepare:
            file_.Pump();
            if (file_.Busy())
                break;
            if (file_.Status() != ProjectFileJob::Result::Prepared) {
                Finish(FileError());
                break;
            }
            phase_ = Phase::Swap;
            break;
        case Phase::Swap: {
            // The new Bank takes the old one's place; the old one waits aside until the
            // Project file is in place too, so a failure can put it back.
            char temporary[128], final_path[128], old[128], leaf[40];
            std::snprintf(leaf,
                          sizeof(leaf),
                          ".sounds-%08lx.tmp",
                          static_cast<unsigned long>(request_.request_id));
            SoundsPath(temporary, sizeof(temporary), leaf);
            SoundsPath(final_path, sizeof(final_path), Sequencer::kDefaultSoundsFile);
            std::snprintf(leaf,
                          sizeof(leaf),
                          ".sounds-%08lx.old",
                          static_cast<unsigned long>(request_.request_id));
            SoundsPath(old, sizeof(old), leaf);
            FILINFO info{};
            const auto found = f_stat(final_path, &info);
            if (found == FR_OK) {
                if (f_rename(final_path, old) != FR_OK) {
                    Finish(PROJECT_IO);
                    break;
                }
                sounds_old_ = true;
            } else if (found != FR_NO_FILE) {
                Finish(PROJECT_IO);
                break;
            }
            if (f_rename(temporary, final_path) != FR_OK) {
                Finish(PROJECT_IO);
                break;
            }
            sounds_temp_ = false;
            sounds_published_ = true;
            file_.Commit();  // Prepared: the rename that publishes it consumes the temporary
            phase_ = Phase::Save;
            break;
        }
        case Phase::Save:
            file_.Pump();
            if (file_.Busy())
                break;
            if (file_.Status() != ProjectFileJob::Result::Saved) {
                Finish(FileError());
                break;
            }
            if (sounds_old_) {
                char old[128], leaf[40];
                std::snprintf(leaf,
                              sizeof(leaf),
                              ".sounds-%08lx.old",
                              static_cast<unsigned long>(request_.request_id));
                SoundsPath(old, sizeof(old), leaf);
                f_unlink(old);  // best effort: the new Project no longer needs it
            }
            sounds_old_ = sounds_published_ = false;
            owned_directory_ = false;
            Promote();
            Finish(PROJECT_OK);
            break;
        case Phase::Pause:
            if (exchange_.state() != Exchange::State::Paused)
                break;
            exchange_.Retire();
            paused_ = true;
            phase_ = Phase::StopVoices;
            [[fallthrough]];
        case Phase::StopVoices: {
            const StopState stop = boundary_.stop_voices();
            if (stop == StopState::Pending)
                break;  // the callback answers within a block
            if (stop == StopState::Refused) {
                Finish(PROJECT_AUDIO_BUSY);
                break;
            }
            if (request_.op == PROJECT_LOAD) {
                if (!file_.Load(request_.name, *scratch_))
                    Finish(FileError());
                else
                    phase_ = Phase::Read;
            } else {
                // New: an empty sequence over the sounds already in memory.
                std::strcpy(scratch_->name, "Untitled");
                std::snprintf(scratch_->sounds,
                              sizeof(scratch_->sounds),
                              "%s",
                              Sequencer::kDefaultSoundsFile);
                scratch_->patterns[0].used = true;
                std::strcpy(scratch_->patterns[0].name, "Pattern 1");
                for (uint8_t t = 0; t < kNumTracks; ++t)
                    scratch_->tracks[t].midi_in = t + 1;
                phase_ = Phase::Apply;
            }
        } break;
        case Phase::Read: {
            file_.Pump();
            if (file_.Busy())
                break;
            if (file_.Status() != ProjectFileJob::Result::Loaded) {
                Finish(FileError());
                break;
            }
            // The folder Bank: it must exist and be readable before anything changes.
            void* bytes = nullptr;
            if (!Allocate(sizeof(SoundsStage), stage_mem_, &bytes)) {
                Finish(PROJECT_NO_MEMORY);
                break;
            }
            stage_ = new (bytes) SoundsStage();
            SoundsPath(stage_->path, sizeof(stage_->path), scratch_->sounds);
            FILINFO info{};
            const auto found = f_stat(stage_->path, &info);
            if (found == FR_NO_FILE || found == FR_NO_PATH ||
                (found == FR_OK && (info.fattrib & AM_DIR))) {
                Finish(PROJECT_SOUNDS_MISSING);
                break;
            }
            if (found != FR_OK || f_open(&bank_file_, stage_->path, FA_READ) != FR_OK) {
                Finish(PROJECT_IO);
                break;
            }
            bank_open_ = true;
            bank_decoder_.emplace(Wxcf::IoContext{this, ReadBank, nullptr, BankEof}, stage_->index);
            phase_ = Phase::Index;
            break;
        }
        case Phase::Index: {
            auto result = BankFile::Result::More;
            for (unsigned i = 0; i < 8 && result == BankFile::Result::More; ++i)
                result = bank_decoder_->Advance();
            if (result == BankFile::Result::More)
                break;
            bank_decoder_.reset();
            const auto closed = f_close(&bank_file_);
            bank_open_ = false;
            if (result != BankFile::Result::Done) {
                Finish(PROJECT_SOUNDS_REFUSED);  // damaged, truncated or an older Bank version
                break;
            }
            if (closed != FR_OK) {
                Finish(PROJECT_IO);
                break;
            }
            // Every Preset a Track plays must be in the Bank.
            for (const auto& track: scratch_->tracks)
                if (track.preset != kNoPreset && !stage_->index.presets[track.preset].used()) {
                    Finish(PROJECT_DEPENDENCY);
                    return;
                }
            if (!bank_.BeginProjectSounds(stage_->path, &stage_->index, request_.request_id)) {
                Finish(PROJECT_BUSY);
                break;
            }
            status_.progress = 10;
            phase_ = Phase::Import;
            break;
        }
        case Phase::Import: {
            bank_.PumpProject();
            if (!bank_.ProjectDone())
                break;
            const uint8_t error = bank_.ProjectResult();
            bank_.ProjectReleased();
            if (error != BANK_OK && error != BANK_PARTIAL) {
                Finish(BankError(error));
                break;
            }
            partial_ = error == BANK_PARTIAL;
            status_.progress = 85;
            phase_ = Phase::Apply;
            break;
        }
        case Phase::Apply: {
            // The sounds are in place (or, for New, untouched). Bind the Tracks, restore
            // the sample edits, then the mixer and the working Pattern.
            SfzLoader::ProjectTrackState tracks[kNumTracks];
            for (uint8_t t = 0; t < kNumTracks; ++t) {
                const auto& source = scratch_->tracks[t];
                tracks[t] = {source.preset,
                             source.allocation,
                             source.arp,
                             source.midi_in,
                             source.poly_limit,
                             source.priority,
                             source.program_change};
            }
            if (!SfzLoader::ApplyProjectTracks(pool_, tracks)) {
                Finish(PROJECT_DEPENDENCY);
                break;
            }
            // A sample whose file changed since the save keeps its current markers; the
            // Load still completes, reporting it.
            for (uint16_t i = 0; request_.op == PROJECT_LOAD && i < scratch_->sample_count; ++i) {
                const auto& saved = scratch_->samples[i];
                auto* record = pool_.FindByPath(saved.path);
                if (!record || !record->voice_owners.Any() ||
                    !ApplyProjectSample(saved, record->payload))
                    partial_ = true;
            }
            MixerControlHandoff::Controls mix;
            mix.master_gain = scratch_->master_gain;
            for (uint8_t t = 0; t < kNumTracks; ++t)
                mix.tracks[t] = scratch_->tracks[t].mix;
            mixer_.Restore(mix);
            if (boundary_.restore_global_lfo)
                boundary_.restore_global_lfo(scratch_->global_lfo);
            const auto& pattern = scratch_->patterns[scratch_->active_pattern];
            exchange_.foreground() = pattern.pattern;
            PatternStore::SetProjectPatternName(pattern.name);
            boundary_.publish();
            SeqTransportMessage settings{SEQ_TRANSPORT_STOP,
                                         scratch_->clock_source,
                                         scratch_->input_mode,
                                         static_cast<uint8_t>(scratch_->quantize),
                                         scratch_->tempo_bpm_x100,
                                         0};
            exchange_.InstallSession(settings, scratch_->active_pattern);
            phase_ = Phase::Install;
            status_.progress = 95;
            break;
        }
        case Phase::Install:
            if (exchange_.state() == Exchange::State::Installed) {
                exchange_.Retire();
                Promote();
                Finish(partial_ ? PROJECT_PARTIAL : PROJECT_OK);
            }
            break;
        case Phase::Cleanup: {
            // Put the files back after a failed Save, one step per pump: the temporary
            // Bank, then a new Bank already in place, then the previous Bank, then the
            // Project file's temporary, then a folder this request created.
            char path[128], leaf[40];
            if (sounds_temp_) {
                std::snprintf(leaf,
                              sizeof(leaf),
                              ".sounds-%08lx.tmp",
                              static_cast<unsigned long>(request_.request_id));
                SoundsPath(path, sizeof(path), leaf);
                if (f_unlink(path) != FR_OK)
                    result_ = PROJECT_IO;
                sounds_temp_ = false;
                break;
            }
            if (sounds_published_) {
                SoundsPath(path, sizeof(path), Sequencer::kDefaultSoundsFile);
                if (f_unlink(path) != FR_OK)
                    result_ = PROJECT_IO;
                sounds_published_ = false;
                break;
            }
            if (sounds_old_) {
                char old[128];
                std::snprintf(leaf,
                              sizeof(leaf),
                              ".sounds-%08lx.old",
                              static_cast<unsigned long>(request_.request_id));
                SoundsPath(old, sizeof(old), leaf);
                SoundsPath(path, sizeof(path), Sequencer::kDefaultSoundsFile);
                if (f_rename(old, path) != FR_OK) {
                    file_.LeaveForRecovery();
                    recovery_failed_ = true;
                    result_ = PROJECT_IO;
                }
                sounds_old_ = false;
                break;
            }
            // The Project file's temporary goes last (see Phase::Prepare).
            if (!file_.Discard())
                result_ = PROJECT_IO;
            if (owned_directory_) {
                if (f_unlink(directory_) != FR_OK)
                    result_ = PROJECT_IO;
                owned_directory_ = false;
            }
            Complete();
            break;
        }
    }
}
}  // namespace WaveX::Storage
