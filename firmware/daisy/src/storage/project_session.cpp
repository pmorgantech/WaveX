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
    if (candidate_) {
        if (SfzLoader::ProjectLoadActive()) {
            SfzLoader::CancelProjectTrack(candidate_->pool, memory_);
            SfzLoader::FinishProjectLoad(false);
        }
        pool_stage_.reset();  // releases only candidate-owned PCM on abort
        candidate_->~Candidate();
        candidate_ = nullptr;
    }
    memory_.release(&candidate_mem_);
    if (scratch_) {
        scratch_->~Project();
        scratch_ = nullptr;
    }
    memory_.release(&scratch_mem_);
}
bool ProjectSession::Request(const ProjectOpMessage& request, bool external_busy) {
    if (!IsValidProjectOp(request))
        return false;
    status_.request_id = request.request_id;
    reply_ = true;
    if (request.op == PROJECT_GET || request.request_id == status_.active_request_id ||
        request.request_id == status_.completed_request_id)
        return false;
    if (Busy() || bank_.Busy() || external_busy || exchange_.state() != Exchange::State::Idle) {
        status_.completed_request_id = request.request_id;
        status_.completed_op = request.op;
        status_.error = PROJECT_BUSY;
        return false;
    }
    request_ = request;
    if (request.op == PROJECT_NEW)
        request_.name[0] = 0;
    if (request.op != PROJECT_NEW && !PatternFile::ValidName(request.name)) {
        status_.completed_request_id = request.request_id;
        status_.completed_op = request.op;
        status_.error = PROJECT_BAD_NAME;
        return false;
    }
    status_.busy = 1;
    status_.active_request_id = request.request_id;
    status_.active_op = request.op;
    status_.progress = 0;
    status_.failed_track = 0xff;
    status_.error = PROJECT_OK;
    owned_directory_ = paused_ = track_started_ = false;
    owned_snapshots_.Clear();
    sample_ = track_ = 0;
    std::fill_n(voice_ids_, kVoicePoolCapacity, 0);
    phase_ = Phase::Allocate;
    return true;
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
uint8_t ProjectSession::VoiceError(uint8_t error) const {
    switch (error) {
        case VOICE_ERROR_NO_MEMORY:
            return PROJECT_NO_MEMORY;
        case VOICE_ERROR_NO_SPACE:
            return PROJECT_NO_SPACE;
        case VOICE_ERROR_IO:
            return PROJECT_IO;
        case VOICE_ERROR_EXISTS:
            return PROJECT_EXISTS;
        default:
            return PROJECT_DEPENDENCY;
    }
}
void ProjectSession::SnapshotPath(uint8_t track, char* out, size_t size) const {
    std::snprintf(out, size, "%s/voice%02u.wxv", directory_, track + 1);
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
    track_ = 0;
}
void ProjectSession::Complete() {
    status_.busy = 0;
    status_.active_request_id = 0;
    status_.active_op = PROJECT_GET;
    status_.completed_request_id = request_.request_id;
    status_.completed_op = request_.op;
    status_.error = result_;
    if (result_ == PROJECT_OK) {
        Protocol::detail::CopyWireString(status_.name, sizeof(status_.name), request_.name);
        status_.progress = 100;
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
    if (boundary_.read_global_lfo)
        scratch_->global_lfo = boundary_.read_global_lfo();
    exchange_.Retire();
    Protocol::detail::CopyWireString(scratch_->name, sizeof(scratch_->name), request_.name);
    bank_.CaptureProjectPath(scratch_->bank_path);
    const auto& mix = mixer_.Pending();
    scratch_->master_gain = mix.master_gain;
    std::snprintf(directory_, sizeof(directory_), "0:/wavex/projects/%s", request_.name);
    for (auto& voice: scratch_->voices)
        voice = {};
    if (const auto* pool = SfzLoader::WorkingVoices())
        for (uint8_t i = 0; i < kVoicePoolCapacity; ++i)
            if (pool->At(i).id)
                SnapshotPath(i, scratch_->voices[i].path, sizeof(scratch_->voices[i].path));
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
    // The Preset Pool (refs name Voice Pool slots). A ref to a slot that holds no
    // sound plays nothing and has no saved Voice to name, so the saved copy drops it.
    for (auto& slot: scratch_->presets)
        slot = {};
    if (const auto* presets = SfzLoader::WorkingPresets()) {
        const auto* voices = SfzLoader::WorkingVoices();
        for (uint8_t i = 0; i < kPresetPoolCapacity; ++i) {
            if (!presets->At(i).id)
                continue;
            auto& out = scratch_->presets[i];
            out.used = true;
            out.preset = presets->At(i).preset;
            for (uint8_t r = out.preset.count; r-- > 0;)
                if (!voices || !voices->At(out.preset.refs[r].voice).id)
                    PresetRemoveRef(out.preset, r);
        }
    }
    // Sample paths may be created by the Voice snapshot jobs. Capture their
    // immutable metadata only after all resident dependencies have durable paths.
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
    if (songs_.Busy()) {
        if (!current_ && exchange_.state() == Exchange::State::Captured) {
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
        if (!current_ && exchange_.state() == Exchange::State::Captured) {
            void* bytes = nullptr;
            if (Allocate(sizeof(Project), current_mem_, &bytes))
                current_ = new (bytes) Project();
        }
        patterns_.Pump(current_);
        return;
    }
    if (!Busy())
        return;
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
            if (request_.op == PROJECT_SAVE_COPY) {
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
            char destination[112];
            std::snprintf(destination, sizeof(destination), "%s.wxp", directory_);
            FILINFO info{};
            const auto existing = f_stat(destination, &info);
            if (existing != FR_NO_FILE) {
                Finish(existing == FR_OK ? PROJECT_EXISTS : PROJECT_IO);
                break;
            }
            const auto created = f_mkdir(directory_);
            if (created != FR_OK) {
                Finish(created == FR_EXIST ? PROJECT_EXISTS : PROJECT_IO);
                break;
            }
            owned_directory_ = true;
            track_ = 0;
            phase_ = Phase::Snapshot;
            break;
        }
        case Phase::Snapshot:
            if (track_started_) {
                SfzLoader::Pump(pool_, memory_, io_, io_bytes_);
                if (SfzLoader::Busy())
                    break;
                track_started_ = false;
                if (SfzLoader::ProjectSnapshotError() != VOICE_ERROR_NONE) {
                    status_.failed_track = track_;
                    Finish(VoiceError(SfzLoader::ProjectSnapshotError()));
                    break;
                }
                owned_snapshots_.Set(track_);
                ++track_;
            }
            while (track_ < kVoicePoolCapacity && !scratch_->voices[track_].path[0])
                ++track_;
            status_.progress = static_cast<uint8_t>(5 + track_ * 50 / kVoicePoolCapacity);
            if (track_ == kVoicePoolCapacity) {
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
                if (!file_.SaveCopy(*scratch_, request_.request_id))
                    Finish(FileError());
                else
                    phase_ = Phase::Save;
            } else if (!SfzLoader::BeginVoiceSnapshot(SfzLoader::WorkingVoices()->At(track_).id,
                                                      scratch_->voices[track_].path)) {
                status_.failed_track = track_;
                Finish(VoiceError(SfzLoader::ProjectSnapshotError()));
            } else
                track_started_ = true;
            break;
        case Phase::Save:
            file_.Pump();
            if (file_.Busy())
                break;
            if (file_.Status() != ProjectFileJob::Result::Saved) {
                Finish(FileError());
                break;
            }
            owned_directory_ = false;
            owned_snapshots_.Clear();  // published .wxp now owns its Voice copies
            Promote();
            Finish(PROJECT_OK);
            break;
        case Phase::Pause:
            if (exchange_.state() != Exchange::State::Paused)
                break;
            exchange_.Retire();
            paused_ = true;
            if (!boundary_.stop_voices()) {
                Finish(PROJECT_AUDIO_BUSY);
                break;
            }
            if (request_.op == PROJECT_LOAD) {
                if (!file_.Load(request_.name, *scratch_))
                    Finish(FileError());
                else
                    phase_ = Phase::Read;
            } else {
                std::strcpy(scratch_->name, "Untitled");
                scratch_->patterns[0].used = true;
                std::strcpy(scratch_->patterns[0].name, "Pattern 1");
                for (uint8_t t = 0; t < kNumTracks; ++t)
                    scratch_->tracks[t].midi_in = t + 1;
                phase_ = Phase::Stage;
            }
            break;
        case Phase::Read:
            file_.Pump();
            if (file_.Busy())
                break;
            if (file_.Status() != ProjectFileJob::Result::Loaded)
                Finish(FileError());
            else
                phase_ = Phase::Stage;
            break;
        case Phase::Stage: {
            if (scratch_->bank_path[0]) {
                FILINFO info{};
                if (f_stat(scratch_->bank_path, &info) != FR_OK || (info.fattrib & AM_DIR)) {
                    Finish(PROJECT_DEPENDENCY);
                    break;
                }
            }
            void* bytes = nullptr;
            if (!Allocate(sizeof(Candidate), candidate_mem_, &bytes)) {
                Finish(PROJECT_NO_MEMORY);
                break;
            }
            candidate_ = new (bytes) Candidate();
            if (!BankSession::ProjectBankName(scratch_->bank_path, candidate_->bank_name)) {
                Finish(PROJECT_DEPENDENCY);
                break;
            }
            pool_stage_.emplace(pool_, candidate_->pool, memory_);
            if (!pool_stage_->Begin() || !SfzLoader::BeginProjectLoad(candidate_->tracks)) {
                Finish(PROJECT_BUSY);
                break;
            }
            track_ = 0;
            phase_ = Phase::LoadTrack;
            if (scratch_->bank_path[0]) {
                if (f_open(&bank_file_, scratch_->bank_path, FA_READ) != FR_OK) {
                    Finish(PROJECT_DEPENDENCY);
                    break;
                }
                bank_open_ = true;
                bank_decoder_.emplace(Wxcf::IoContext{this, ReadBank, nullptr, BankEof},
                                      candidate_->bank);
                phase_ = Phase::Bank;
            }
            break;
        }
        case Phase::Bank: {
            auto result = BankFile::Result::More;
            for (unsigned i = 0; i < 8 && result == BankFile::Result::More; ++i)
                result = bank_decoder_->Advance();
            if (result == BankFile::Result::More)
                break;
            bank_decoder_.reset();
            const auto closed = f_close(&bank_file_);
            bank_open_ = false;
            if (closed != FR_OK || result != BankFile::Result::Done)
                Finish(PROJECT_DEPENDENCY);
            else
                phase_ = Phase::LoadTrack;
            break;
        }
        case Phase::LoadTrack:
            if (track_started_) {
                SfzLoader::PumpProjectLoad(candidate_->pool, memory_, io_, io_bytes_);
                if (SfzLoader::ProjectTrackBusy())
                    break;
                track_started_ = false;
                if (SfzLoader::ProjectTrackError() != VOICE_ERROR_NONE) {
                    status_.failed_track = track_;
                    Finish(VoiceError(SfzLoader::ProjectTrackError()));
                    break;
                }
                voice_ids_[track_] = SfzLoader::ProjectVoiceId();
                ++track_;
            }
            while (track_ < kVoicePoolCapacity && !scratch_->voices[track_].path[0])
                ++track_;
            status_.progress = static_cast<uint8_t>(10 + track_ * 70 / kVoicePoolCapacity);
            if (track_ == kVoicePoolCapacity) {
                // Presets return to their own numbers; their refs name Voice slots, which
                // were just loaded at the same numbers. A Preset that no longer
                // flattens into a Track is refused, never truncated.
                for (uint8_t i = 0; i < kPresetPoolCapacity; ++i) {
                    if (!scratch_->presets[i].used)
                        continue;
                    auto* record = candidate_->presets.CreateAt(i);
                    if (!record) {
                        Finish(PROJECT_DEPENDENCY);
                        return;
                    }
                    record->preset = scratch_->presets[i].preset;
                    if (FlattenedKeyCount(record->preset, candidate_->voices) > kMaxPresetKeys) {
                        Finish(PROJECT_DEPENDENCY);
                        return;
                    }
                }
                for (uint8_t t = 0; t < kNumTracks; ++t) {
                    const auto ref = scratch_->tracks[t].preset;
                    const auto id = ref == kNoPreset ? 0 : candidate_->presets.At(ref).id;
                    if (!candidate_->tracks.Assign(t, id)) {
                        Finish(PROJECT_DEPENDENCY);
                        return;
                    }
                }
                SfzLoader::RefreshProjectOwnership(candidate_->pool);
                sample_ = 0;
                phase_ = Phase::SampleEdits;
            } else if (!SfzLoader::BeginProjectVoice(scratch_->voices[track_].path, track_)) {
                status_.failed_track = track_;
                Finish(VoiceError(SfzLoader::ProjectTrackError()));
            } else
                track_started_ = true;
            break;
        case Phase::SampleEdits:
            if (sample_ < scratch_->sample_count) {
                const auto& saved = scratch_->samples[sample_++];
                auto* record = candidate_->pool.FindByPath(saved.path);
                if (!record || !record->voice_owners.Any() ||
                    !ApplyProjectSample(saved, record->payload))
                    Finish(PROJECT_DEPENDENCY);
                break;
            }
            {
                uint16_t referenced = 0;
                candidate_->pool.ForEach([&](SamplePool::Record& r) {
                    if (!r.voice_owners.Any())
                        return;
                    ++referenced;
                });
                if (referenced != scratch_->sample_count)
                    Finish(PROJECT_DEPENDENCY);
                else
                    phase_ = Phase::Commit;
            }
            break;
        case Phase::Commit: {
            for (uint8_t t = 0; t < kNumTracks; ++t) {
                auto& target = candidate_->tracks.At(t);
                const auto& source = scratch_->tracks[t];
                target.midi_in = source.midi_in;
                target.allocation = source.allocation;
                target.arp = source.arp;
                target.poly_limit = source.poly_limit;
                target.priority = source.priority;
                target.program_change = source.program_change;
            }
            // No fallible I/O/allocation after this point. Playback stays gated
            // until the callback installs the Pattern/settings and acknowledges.
            pool_stage_->Commit();
            SfzLoader::FinishProjectLoad(true);
            bank_.RestoreProject(candidate_->bank_name, candidate_->bank);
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
                Finish(PROJECT_OK);
            }
            break;
        case Phase::Cleanup:
            while (track_ < kVoicePoolCapacity && !owned_snapshots_.Test(track_))
                ++track_;
            if (track_ < kVoicePoolCapacity) {
                char path[128];
                SnapshotPath(track_++, path, sizeof(path));
                if (f_unlink(path) != FR_OK)
                    result_ = PROJECT_IO;
                break;
            }
            if (owned_directory_) {
                if (f_unlink(directory_) != FR_OK)
                    result_ = PROJECT_IO;
                owned_directory_ = false;
            }
            Complete();
            break;
    }
}
}  // namespace WaveX::Storage
