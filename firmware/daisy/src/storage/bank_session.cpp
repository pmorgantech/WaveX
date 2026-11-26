#include "bank_session.hpp"

#include <algorithm>
#include <cstdio>
#include <new>

namespace WaveX::Storage {
using namespace Protocol;
using namespace AudioEngine;
using R = BankFileJob::Result;
BankSession::BankSession(
    SampleMemMgr& memory, SamplePool& pool, uint8_t* io, uint32_t bytes, Boundary boundary)
    : memory_(memory), pool_(pool), io_(io), io_bytes_(bytes), boundary_(boundary) {}
BankSession::~BankSession() {
    file_.Cancel();
    Cleanup();
}
void BankSession::Cleanup() {
    if (candidate_) {
        if (SfzLoader::ProjectLoadActive()) {
            SfzLoader::CancelProjectTrack(candidate_->pool, memory_);
            SfzLoader::FinishProjectLoad(false);
        }
        stage_.reset();
        candidate_->~Candidate();
        candidate_ = nullptr;
    }
    memory_.release(&candidate_mem_);
}
void BankSession::RefreshSlot() {
    const auto& slot = index_.presets[status_.slot];
    status_.occupied = status_.loaded && slot.used();
    Protocol::detail::CopyWireString(
        status_.preset, sizeof(status_.preset), status_.occupied ? slot.name : "");
    status_.preset_type = status_.occupied ? slot.type : 0;
    status_.preset_refs = status_.occupied ? slot.refs : 0;
    status_.presets = status_.loaded ? static_cast<uint8_t>(index_.PresetCount()) : 0;
    status_.voices = status_.loaded ? static_cast<uint8_t>(index_.VoiceCount()) : 0;
}
bool BankSession::Request(const BankOpMessage& request, bool external_busy) {
    if (!IsValidBankOp(request))
        return false;
    return BeginRequest(request, external_busy);
}
// Each new file counts once across the whole selection, keyed like the Pool.
void BankSession::CountProbedSample(void* context,
                                    const char* path,
                                    uint32_t bytes,
                                    bool resident) {
    auto& self = *static_cast<BankSession*>(context);
    auto& c = *self.candidate_;
    const uint32_t hash = Audio::HashSamplePath(path);
    if (resident) {
        for (uint16_t i = 0; i < c.kept_count; ++i)
            if (c.kept[i] == hash)
                return;
        if (c.kept_count < SamplePool::kCapacity)
            c.kept[c.kept_count++] = hash;
        return;
    }
    for (uint16_t i = 0; i < c.counted_count; ++i)
        if (c.counted[i] == hash)
            return;
    if (c.counted_count == SamplePool::kCapacity) {
        self.import_overflow_ = true;
        return;
    }
    c.counted[c.counted_count++] = hash;
    self.import_needed_ += bytes;
    ++self.import_new_samples_;
}
// A Bank import reads each new sample's markers from its sidecar. A Project Load takes
// them from the Project's own edits (applied after the Voices land), so an external
// sidecar, even a corrupt one, cannot change or fail a Project.
AudioEngine::SfzLoader::SampleMetadataAuthority BankSession::Authority() const {
    return project_kind_ ? SfzLoader::SampleMetadataAuthority::ProjectSnapshot
                         : SfzLoader::SampleMetadataAuthority::AssetSidecar;
}
bool BankSession::IsImport() const {
    return request_.op == BANK_IMPORT_ADD || request_.op == BANK_IMPORT_REPLACE ||
           request_.op == BANK_IMPORT_ALL;
}
bool BankSession::Selected(uint16_t bank_slot) const {
    return bank_slot < BankFile::kPresetSlots &&
           import_result_.destination[bank_slot] != BANK_IMPORT_NONE;
}
// Replace complete set loads each Voice as its own additive transaction into
// the emptied Voice Pool, so one failure never takes the others with it. The
// candidate must hold no Voices when a project load begins; it is re-copied
// from the live pools by BeginProjectLoad.
bool BankSession::BeginCompleteSetSound() {
    auto& voices = candidate_->voices;
    for (uint8_t slot = 0; slot < VoicePool::kCapacity; ++slot)
        if (const uint32_t id = voices.At(slot).id)
            voices.Remove(id);
    stage_.emplace(pool_, candidate_->pool, memory_);
    return stage_->BeginAdditions() &&
           SfzLoader::BeginProjectLoad(candidate_->tracks, Authority(), true);
}
void BankSession::CompleteSetSoundFailed() {
    if (SfzLoader::ProjectLoadActive()) {
        SfzLoader::CancelProjectTrack(candidate_->pool, memory_);
        SfzLoader::FinishProjectLoad(false);
    }
    stage_.reset();  // releases only this Voice's newly staged PCM
    voice_map_[import_cursor_] = kNoVoice;
    ++import_failures_;
    ++import_cursor_;
    phase_ = Phase::ImportNext;
}
// Preset destinations are decided at the request, before any card work; the
// Preset Pool cannot change while this owner is busy. Add reserves every free
// own number first, so a moved Preset never takes the number a later selection
// would have kept. Replace and Replace complete set keep the Bank's numbers.
// Returns 0, or the refusal.
uint8_t BankSession::PlanPresets(const BankImportMessage& request, bool all) {
    std::fill_n(import_result_.destination, BankFile::kPresetSlots, BANK_IMPORT_NONE);
    const auto* live = SfzLoader::WorkingPresets();
    if (!live)
        return BANK_NO_MEMORY;
    const auto selected = [&](uint16_t slot) {
        return all ? Idx().presets[slot].used()
                   : ((request.selection[slot / 32] >> (slot % 32)) & 1u) != 0;
    };
    unsigned count = 0;
    for (uint16_t slot = 0; slot < BankFile::kPresetSlots; ++slot)
        count += selected(slot);
    import_presets_needed_ = static_cast<uint8_t>(count);
    const bool adds = request.op == BANK_IMPORT_ADD;
    import_presets_free_ = adds ? static_cast<uint8_t>(PresetPool::kCapacity - live->Count())
                                : static_cast<uint8_t>(PresetPool::kCapacity);
    if (request.destination != BANK_IMPORT_NONE) {
        // One selected Bank Preset into the chosen empty Preset Pool slot.
        for (uint16_t slot = 0; slot < BankFile::kPresetSlots; ++slot)
            if (selected(slot))
                import_result_.destination[slot] = request.destination;
        return 0;
    }
    if (!adds) {
        for (uint16_t slot = 0; slot < BankFile::kPresetSlots; ++slot)
            if (selected(slot))
                import_result_.destination[slot] = static_cast<uint8_t>(slot);
        return 0;
    }
    if (count > import_presets_free_)
        return BANK_PRESET_FULL;
    bool taken[PresetPool::kCapacity];
    for (uint8_t slot = 0; slot < PresetPool::kCapacity; ++slot)
        taken[slot] = live->At(slot).id != 0;
    for (uint16_t slot = 0; slot < BankFile::kPresetSlots; ++slot)
        if (selected(slot) && slot < PresetPool::kCapacity && !taken[slot]) {
            taken[slot] = true;
            import_result_.destination[slot] = static_cast<uint8_t>(slot);
        }
    uint8_t next = 0;
    for (uint16_t slot = 0; slot < BankFile::kPresetSlots; ++slot) {
        if (!selected(slot) || import_result_.destination[slot] != BANK_IMPORT_NONE)
            continue;
        while (next < PresetPool::kCapacity && taken[next])
            ++next;
        if (next == PresetPool::kCapacity)
            return BANK_PRESET_FULL;
        taken[next] = true;
        import_result_.destination[slot] = next;
    }
    return 0;
}
// Voice destinations, once the selected Presets are read and the Voices to bring
// are known (those the Presets name, or every Bank Voice for a complete-set
// replace or BANK_IMPORT_ALL_VOICES). Voices always take free slots (ascending); a
// complete-set replace puts Bank Voice slot n at Voice slot n. Nothing is reused
// or changed.
uint8_t BankSession::PlanVoices() {
    const auto* live = SfzLoader::WorkingVoices();
    if (!live)
        return BANK_NO_MEMORY;
    std::fill_n(voice_map_, BankFile::kVoiceEntries, kNoVoice);
    import_slots_.Clear();
    unsigned needed = 0;
    for (uint16_t entry = 0; entry < BankFile::kVoiceEntries; ++entry)
        needed += (voice_needed_[entry / 32] >> (entry % 32)) & 1u;
    const bool all = request_.op == BANK_IMPORT_ALL;
    import_voices_needed_ = static_cast<uint8_t>(needed);
    import_voices_free_ = all ? static_cast<uint8_t>(VoicePool::kCapacity)
                              : static_cast<uint8_t>(VoicePool::kCapacity - live->Count());
    if (needed > import_voices_free_)
        return BANK_POOL_FULL;
    uint8_t next = 0;
    for (uint16_t entry = 0; entry < BankFile::kVoiceEntries; ++entry) {
        if (!((voice_needed_[entry / 32] >> (entry % 32)) & 1u))
            continue;
        if (!all) {
            while (next < VoicePool::kCapacity && live->At(next).id)
                ++next;
            if (next == VoicePool::kCapacity)
                return BANK_POOL_FULL;
        }
        const uint8_t slot = all ? static_cast<uint8_t>(entry) : next++;
        voice_map_[entry] = slot;
        import_slots_.Set(slot);
    }
    return 0;
}
uint8_t BankSession::NextNeededVoice() {
    while (import_cursor_ < BankFile::kVoiceEntries &&
           !((voice_needed_[import_cursor_ / 32] >> (import_cursor_ % 32)) & 1u))
        ++import_cursor_;
    return import_cursor_ < BankFile::kVoiceEntries ? static_cast<uint8_t>(import_cursor_) : 0xFF;
}
// The Preset just read into candidate_->incoming[import_cursor_] names Bank Voice
// slots; record them so those Voices are copied.
bool BankSession::AbsorbPreset() {
    const auto& preset = candidate_->incoming[import_cursor_];
    for (uint8_t i = 0; i < preset.count; ++i) {
        const uint8_t entry = preset.refs[i].voice;
        if (entry >= BankFile::kVoiceEntries)
            return false;
        voice_needed_[entry / 32] |= uint32_t{1} << (entry % 32);
    }
    return true;
}
// Writes the selected Bank Presets, refs remapped to the Voice Pool slots their
// Voices landed in, into the candidate Preset Pool. A record already at the
// destination keeps its identity (so the Tracks that play it keep their slot
// number) and gets a new revision. A complete-set replace removes the Presets
// the Bank has no slot for. `retargeted` collects the Tracks whose Preset
// changed. Fails, changing nothing live, when a Preset would not flatten.
bool BankSession::InstallPresets(uint16_t& retargeted) {
    auto& c = *candidate_;
    const bool all = request_.op == BANK_IMPORT_ALL;
    retargeted = 0;
    for (uint16_t bank = 0; bank < BankFile::kPresetSlots; ++bank) {
        if (!Selected(bank))
            continue;
        const uint8_t dest = import_result_.destination[bank];
        if (dest >= PresetPool::kCapacity)
            return false;
        const Preset& source = c.incoming[bank];
        Preset out = source;
        out.count = 0;
        for (auto& ref: out.refs)
            ref = VoiceRef{};
        for (uint8_t i = 0; i < source.count; ++i) {
            const uint8_t voice = voice_map_[source.refs[i].voice];
            if (voice == kNoVoice) {  // its Voice failed to load (complete-set replace)
                ++import_failures_;
                continue;
            }
            out.refs[out.count] = source.refs[i];
            out.refs[out.count++].voice = voice;
        }
        if (source.count && !out.count) {
            // Every Voice this Preset stacks failed to load: there is nothing left to
            // play, so the slot is left as the failure it is (not placed).
            import_result_.destination[bank] = BANK_IMPORT_NONE;
            continue;
        }
        if (!PresetCheck::Valid(out) || FlattenedKeyCount(out, c.voices) > kMaxPresetKeys)
            return false;
        auto& record = c.presets.At(dest);
        if (record.id && request_.op == BANK_IMPORT_ADD)
            return false;  // Add only fills empty slots
        if (record.id) {
            retargeted |= c.tracks.PresetUsers(record.id);
            record.preset = out;
            PresetPool::Changed(record);
        } else {
            auto* created = c.presets.CreateAt(dest);
            if (!created)
                return false;
            created->preset = out;
        }
    }
    if (all) {
        for (uint8_t slot = 0; slot < PresetPool::kCapacity; ++slot) {
            const auto& record = c.presets.At(slot);
            if (record.id && !Selected(slot))
                c.tracks.RemovePreset(record.id);
        }
        retargeted = 0xFFFF;  // every Track is stopped and rebinds by slot number
    }
    return true;
}
bool BankSession::RequestImport(const BankImportMessage& request, bool external_busy) {
    if (!IsValidBankImport(request))
        return false;
    status_.request_id = request.request_id;
    status_.blocked = external_busy;
    RefreshSlot();
    reply_ = true;
    if ((request.request_id == status_.active_request_id && request.op == status_.active_op) ||
        (request.request_id == status_.completed_request_id && request.op == status_.completed_op))
        return false;
    const auto reject = [&](uint8_t error) {
        status_.completed_request_id = request.request_id;
        status_.completed_op = request.op;
        status_.error = error;
        return false;
    };
    if (Busy() || external_busy)
        return reject(BANK_BUSY);
    if (request.revision != status_.revision)
        return reject(BANK_STALE);
    if (!status_.loaded)
        return reject(BANK_NO_BANK);
    const bool all = request.op == BANK_IMPORT_ALL;
    if (all && !index_.PresetCount() && !index_.VoiceCount())
        return reject(BANK_EMPTY_SLOT);  // an empty Bank would clear both pools
    for (uint16_t slot = 0; slot < BankFile::kPresetSlots; ++slot)
        if (((request.selection[slot / 32] >> (slot % 32)) & 1u) && !index_.presets[slot].used())
            return reject(BANK_EMPTY_SLOT);
    if (request.op != BANK_IMPORT_ADD && !(request.flags & BANK_CONFIRM_REPLACE))
        return reject(BANK_CONFIRM_REQUIRED);
    // The chooser saw this Preset slot empty; a Preset there now means its view is stale.
    if (request.destination != BANK_IMPORT_NONE && SfzLoader::WorkingPresets() &&
        SfzLoader::WorkingPresets()->At(request.destination).id)
        return reject(BANK_STALE);
    import_result_ = BankImportResultMessage{};
    import_voices_needed_ = import_voices_free_ = 0;
    const uint8_t refusal = PlanPresets(request, all);
    if (refusal) {
        // A size report: what the selection needs against what is free.
        import_result_.request_id = request.request_id;
        import_result_.op = request.op;
        import_result_.error = refusal;
        import_result_.presets_needed = import_presets_needed_;
        import_result_.presets_free = import_presets_free_;
        std::fill_n(import_result_.destination, BankFile::kPresetSlots, BANK_IMPORT_NONE);
        import_reply_ = true;
        return reject(refusal);
    }
    request_ = BankOpMessage{};
    request_.request_id = request.request_id;
    request_.revision = request.revision;
    request_.op = request.op;
    request_.flags = request.flags;
    import_cursor_ = 0;
    import_counted_ = import_cleared_ = false;
    import_failures_ = 0;
    import_skipped_ = 0;
    std::memset(voice_needed_, 0, sizeof(voice_needed_));
    status_.busy = 1;
    status_.active_request_id = request.request_id;
    status_.active_op = request.op;
    phase_ = Phase::Begin;
    return true;
}
// Which Presets and Voices a Save as Bank writes. An empty selection is the whole
// set: every occupied Preset and every occupied Voice, referenced or not. A
// selection writes those Presets and only the Voices they name (an empty Voice slot
// a Preset still names is dropped from the written copy). False when a selected
// Preset slot is empty or there is nothing to write (a Project may save no sounds).
bool BankSession::PlanExport(const BankExportMessage& request, bool allow_empty) {
    const auto* presets = SfzLoader::WorkingPresets();
    const auto* voices = SfzLoader::WorkingVoices();
    if (!presets || !voices)
        return false;
    const bool whole = !(request.selection[0] | request.selection[1] | request.selection[2] |
                         request.selection[3]);
    export_wanted_.Clear();
    export_voices_.Clear();
    for (uint16_t slot = 0; slot < BankFile::kPresetSlots; ++slot) {
        const bool selected = whole || ((request.selection[slot / 32] >> (slot % 32)) & 1u);
        if (!selected)
            continue;
        const auto& record = presets->At(static_cast<uint8_t>(slot));
        if (!record.id) {
            if (!whole)
                return false;
            continue;
        }
        export_wanted_.Set(static_cast<uint8_t>(slot));
        for (uint8_t i = 0; i < record.preset.count; ++i) {
            const uint8_t voice = record.preset.refs[i].voice;
            if (voice < VoicePool::kCapacity && voices->At(voice).id)
                export_voices_.Set(voice);
        }
    }
    if (whole)
        for (uint8_t slot = 0; slot < VoicePool::kCapacity; ++slot)
            if (voices->At(slot).id)
                export_voices_.Set(slot);
    return allow_empty || export_wanted_.Any() || export_voices_.Any();
}
bool BankSession::RequestExport(const BankExportMessage& request, bool external_busy) {
    if (!IsValidBankExport(request))
        return false;
    status_.request_id = request.request_id;
    status_.blocked = external_busy;
    RefreshSlot();
    reply_ = true;
    if ((request.request_id == status_.active_request_id && status_.active_op == BANK_EXPORT) ||
        (request.request_id == status_.completed_request_id && status_.completed_op == BANK_EXPORT))
        return false;
    const auto reject = [&](uint8_t error) {
        status_.completed_request_id = request.request_id;
        status_.completed_op = BANK_EXPORT;
        status_.error = error;
        return false;
    };
    if (Busy() || external_busy)
        return reject(BANK_BUSY);
    if (request.revision != status_.revision)
        return reject(BANK_STALE);
    if (!BankFile::ValidName(request.name))
        return reject(BANK_BAD_NAME);
    if (!SfzLoader::WorkingPresets() || !SfzLoader::WorkingVoices())
        return reject(BANK_NO_MEMORY);
    if (!PlanExport(request))
        return reject(BANK_EMPTY_SLOT);
    request_ = BankOpMessage{};
    request_.request_id = request.request_id;
    request_.revision = request.revision;
    request_.op = BANK_EXPORT;
    std::memcpy(request_.name, request.name, sizeof(request_.name));
    import_cursor_ = 0;
    status_.omitted = 0;
    status_.busy = 1;
    status_.active_request_id = request.request_id;
    status_.active_op = BANK_EXPORT;
    phase_ = Phase::Begin;
    return true;
}
// Project Save: the whole set into `temporary`, then hand the closed file back.
bool BankSession::BeginProjectExport(const char* temporary,
                                     const char* label,
                                     uint32_t request_id) {
    if (Busy() || !request_id || !temporary || !BankFile::ValidName(label) ||
        !SfzLoader::WorkingPresets() || !SfzLoader::WorkingVoices())
        return false;
    if (!PlanExport(BankExportMessage{}, true))
        return false;
    request_ = BankOpMessage{};
    request_.request_id = request_id;
    request_.op = BANK_EXPORT;
    std::memcpy(request_.name, label, std::min(sizeof(request_.name) - 1, std::strlen(label)));
    import_cursor_ = 0;
    project_kind_ = 1;
    project_active_ = true;
    project_done_ = false;
    project_error_ = BANK_OK;
    // The file job takes the path now; nothing here keeps it.
    if (!file_.ComposeAt(temporary,
                         request_.name,
                         request_id,
                         static_cast<uint16_t>(export_wanted_.Count()),
                         static_cast<uint16_t>(export_voices_.Count()))) {
        project_active_ = false;
        project_kind_ = 0;
        return false;
    }
    phase_ = Phase::ExportFile;
    return true;
}
// Project Load: Replace complete set from the Project folder's Bank.
bool BankSession::BeginProjectSounds(const char* path,
                                     const BankFile::Index* index,
                                     uint32_t request_id) {
    if (Busy() || !request_id || !path || !index || !SfzLoader::WorkingPresets() ||
        !SfzLoader::WorkingVoices())
        return false;
    ext_index_ = index;
    file_.SourceOverride(path);
    BankImportMessage plan;
    plan.op = BANK_IMPORT_ALL;
    plan.flags = BANK_CONFIRM_REPLACE;
    import_result_ = BankImportResultMessage{};
    import_voices_needed_ = import_voices_free_ = 0;
    if (const uint8_t refusal = PlanPresets(plan, true)) {
        ext_index_ = nullptr;
        file_.SourceOverride(nullptr);
        project_error_ = refusal;
        project_done_ = true;
        return true;  // the refusal is the outcome; nothing was started
    }
    request_ = BankOpMessage{};
    request_.request_id = request_id;
    request_.op = BANK_IMPORT_ALL;
    request_.flags = BANK_CONFIRM_REPLACE;
    import_cursor_ = 0;
    import_counted_ = import_cleared_ = false;
    import_failures_ = 0;
    import_skipped_ = 0;
    std::memset(voice_needed_, 0, sizeof(voice_needed_));
    project_kind_ = 2;
    project_active_ = true;
    project_done_ = false;
    project_error_ = BANK_OK;
    phase_ = Phase::Begin;
    return true;
}
// Program Change selects a resident Preset Pool slot (Voice/Preset roadmap
// Stage 6a): program n is Preset slot n + 1 as numbered in the UI, for every
// matching Program-Change-enabled Track. There is no card access, so it applies
// at once or not at all; a busy owner, an unmatched channel or an invalid event
// is ignored without a queue.
bool BankSession::ProgramChange(const MidiProgramMessage& message, bool external_busy) {
    // A Program Change waiting for its stop revoked its Tracks' maps; whatever
    // this one does, it restores them unless it waits in turn.
    const bool retry = program_deferred_;
    program_deferred_ = false;
    const auto ignore = [&] {
        if (retry && boundary_.publish)
            boundary_.publish();
        return false;
    };
    if (!IsValidMidiProgram(message) || Busy() || external_busy || SfzLoader::Busy())
        return ignore();  // never defer an event across storage/routing changes
    uint8_t tracks[kNumTracks];
    const uint8_t count = SfzLoader::TracksForMidiChannel(message.channel, tracks, kNumTracks);
    uint16_t targets = 0;
    for (uint8_t i = 0; i < count; ++i)
        if (SfzLoader::TrackProgramChange(tracks[i]))
            targets |= static_cast<uint16_t>(1u << tracks[i]);
    if (!targets)
        return ignore();
    const auto* live = SfzLoader::WorkingPresets();
    const auto* record =
        live && message.program < PresetPool::kCapacity ? &live->At(message.program) : nullptr;
    uint16_t changing = 0;
    if (record && record->id)
        for (uint8_t t = 0; t < kNumTracks; ++t)
            if ((targets & (1u << t)) && SfzLoader::TrackPresetId(t) != record->id)
                changing |= static_cast<uint16_t>(1u << t);
    // Stop first: a wait changes nothing, not even the status.
    StopState stop = StopState::Stopped;
    if (changing) {
        stop = boundary_.stop_tracks ? boundary_.stop_tracks(changing) : StopState::Refused;
        if (stop == StopState::Pending) {
            deferred_program_ = message;
            program_deferred_ = true;
            return false;
        }
    }
    do {
        if (++program_id_ == 0)
            ++program_id_;
    } while (program_id_ == status_.completed_request_id);
    status_.request_id = status_.completed_request_id = program_id_;
    status_.completed_op = BANK_PROGRAM_RECALL;
    reply_ = true;
    if (!record || !record->id) {
        status_.error = BANK_EMPTY_SLOT;  // the Tracks keep their current Preset
        return ignore();
    }
    if (stop == StopState::Refused) {
        if (boundary_.publish)
            boundary_.publish();
        status_.error = BANK_AUDIO_BUSY;
        return false;
    }
    bool assigned = true;
    for (uint8_t t = 0; t < kNumTracks; ++t)
        if (changing & (1u << t))  // the Tracks' previous Presets stay in the pool
            assigned &= SfzLoader::AssignPreset(pool_, t, record->id, record->revision) ==
                        Protocol::PRESET_OK;
    if ((changing || retry) && boundary_.publish)
        boundary_.publish();
    status_.error = assigned ? BANK_OK : BANK_DEPENDENCY;
    return assigned;
}
bool BankSession::BeginRequest(const BankOpMessage& request, bool external_busy) {
    status_.request_id = request.request_id;
    status_.slot = request.slot;
    status_.blocked = external_busy;
    RefreshSlot();
    reply_ = true;
    if (request.op == BANK_GET ||
        (request.request_id == status_.active_request_id && request.op == status_.active_op) ||
        (request.request_id == status_.completed_request_id && request.op == status_.completed_op))
        return false;
    const auto reject = [&](uint8_t error) {
        status_.completed_request_id = request.request_id;
        status_.completed_op = request.op;
        status_.error = error;
        return false;
    };
    if (Busy() || external_busy)
        return reject(BANK_BUSY);
    if (request.revision != status_.revision)
        return reject(BANK_STALE);
    if (!BankFile::ValidName(request.name))
        return reject(BANK_BAD_NAME);
    if (request.op == BANK_SAVE_COPY && !status_.loaded)
        return reject(BANK_NO_BANK);
    request_ = request;
    status_.busy = 1;
    status_.active_request_id = request.request_id;
    status_.active_op = request.op;
    phase_ = Phase::Begin;
    return true;
}
uint8_t BankSession::FileError() const {
    switch (file_.Status()) {
        case R::BadName:
            return BANK_BAD_NAME;
        case R::Exists:
            return BANK_EXISTS;
        case R::NoSpace:
            return BANK_NO_SPACE;
        case R::MissingSample:
            return BANK_DEPENDENCY;
        case R::NotFound:
            return BANK_NOT_FOUND;
        case R::EmptySlot:
            return BANK_EMPTY_SLOT;
        case R::Invalid:
            return BANK_BAD_FILE;
        default:
            return BANK_IO;
    }
}
uint8_t BankSession::VoiceError(uint8_t error) const {
    if (error == VOICE_ERROR_NO_MEMORY || error == VOICE_ERROR_TOO_LARGE)
        return BANK_NO_MEMORY;
    if (error == VOICE_ERROR_IO)
        return BANK_IO;
    return BANK_DEPENDENCY;
}
void BankSession::Finish(uint8_t error) {
    file_.Cancel();
    Cleanup();
    if (project_kind_) {
        // A Project transaction: the outcome goes to the Project session, never to
        // the Bank status, revision or import-result messages.
        project_error_ = error;
        project_done_ = true;
        project_active_ = false;
        project_kind_ = 0;
        ext_index_ = nullptr;
        file_.SourceOverride(nullptr);
        phase_ = Phase::Idle;
        return;
    }
    if (IsImport()) {
        const bool placed = error == BANK_OK || error == BANK_PARTIAL;
        import_result_.request_id = request_.request_id;
        import_result_.op = request_.op;
        import_result_.error = error;
        import_result_.moved = 0;
        import_result_.voices = 0;
        for (uint16_t slot = 0; slot < BankFile::kPresetSlots; ++slot) {
            uint8_t& destination = import_result_.destination[slot];
            if (destination == BANK_IMPORT_NONE)
                continue;
            if (!placed)
                destination = BANK_IMPORT_NONE;  // a failed import places nothing
            else
                import_result_.moved += destination != slot;
        }
        for (uint16_t entry = 0; placed && entry < BankFile::kVoiceEntries; ++entry)
            if (((voice_needed_[entry / 32] >> (entry % 32)) & 1u) && voice_map_[entry] != kNoVoice)
                ++import_result_.voices;
        if (import_counted_) {
            import_result_.needed_bytes =
                import_needed_ > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(import_needed_);
            import_result_.available_bytes = import_available_;
            import_result_.new_samples = import_new_samples_;
            import_result_.free_samples = import_free_samples_;
        }
        import_result_.voices_needed = import_voices_needed_;
        import_result_.voices_free = import_voices_free_;
        import_result_.presets_needed = import_presets_needed_;
        import_result_.presets_free = import_presets_free_;
        import_result_.voices_skipped = placed ? import_skipped_ : uint8_t{0};
        import_reply_ = true;
    }
    if (request_.op == BANK_EXPORT && error == BANK_OK) {
        const auto* voices = SfzLoader::WorkingVoices();
        const unsigned live = voices ? voices->Count() : 0;
        const unsigned written = export_voices_.Count();
        status_.omitted = static_cast<uint8_t>(live > written ? live - written : 0);
    }
    status_.busy = 0;
    status_.active_request_id = 0;
    status_.active_op = BANK_GET;
    status_.completed_request_id = request_.request_id;
    status_.completed_op = request_.op;
    status_.error = error;
    RefreshSlot();
    phase_ = Phase::Idle;
    reply_ = true;
}
const char* BankSession::StepName() const {
    switch (phase_) {
        case Phase::File:
        case Phase::Index:
            return file_.StepName();
        case Phase::Idle:
            return "idle";
        case Phase::Begin:
            return "begin";
        case Phase::Stage:
            return "stage";
        case Phase::Load:
            return "load";
        case Phase::ImportPresetNext:
            return "import_preset_next";
        case Phase::ImportProbeNext:
            return "import_probe_next";
        case Phase::ImportNext:
            return "import_next";
        case Phase::ImportClear:
            return "import_clear";
        case Phase::ImportCommit:
            return "import_commit";
        case Phase::ImportCommitStop:
            return "import_commit_stop";
        case Phase::ImportFinish:
            return "import_finish";
        case Phase::ExportFile:
            return file_.StepName();
        case Phase::ExportPresetNext:
            return "export_preset_next";
        case Phase::ExportNext:
            return "export_next";
        case Phase::ExportSnapshot:
            return "export_snapshot";
    }
    return "unknown";
}
void BankSession::Pump() {
    if (!project_kind_)
        Advance();
}
void BankSession::Advance() {
    if (!Busy())
        return;
    if (project_kind_ && phase_ == Phase::Idle)
        return;
    switch (phase_) {
        case Phase::Begin:
            if (request_.op == BANK_EXPORT) {
                if (!file_.Compose(request_.name,
                                   request_.request_id,
                                   static_cast<uint16_t>(export_wanted_.Count()),
                                   static_cast<uint16_t>(export_voices_.Count()))) {
                    Finish(FileError());
                    break;
                }
                phase_ = Phase::ExportFile;
            } else if (IsImport()) {
                void* storage = nullptr;
                if (!memory_.alloc(sizeof(Candidate), &candidate_mem_) ||
                    !memory_.ptr(candidate_mem_, &storage)) {
                    Finish(BANK_NO_MEMORY);
                    break;
                }
                candidate_ = new (storage) Candidate{};
                // Voices only ever go to free slots, so an import never retires
                // live PCM: no outgoing sound is replaced until the complete-set
                // path clears the pool behind its own stop fence.
                stage_.emplace(pool_, candidate_->pool, memory_);
                if (!stage_->BeginAdditions() ||
                    !SfzLoader::BeginProjectLoad(candidate_->tracks, Authority(), true)) {
                    Finish(BANK_DEPENDENCY);
                    break;
                }
                import_cursor_ = 0;
                phase_ = Phase::ImportPresetNext;
            } else if (request_.op == BANK_SAVE_COPY && (request_.flags & BANK_WITH_SAMPLES)) {
                void* storage = nullptr;
                if (!memory_.alloc(sizeof(Candidate), &candidate_mem_) ||
                    !memory_.ptr(candidate_mem_, &storage)) {
                    Finish(BANK_NO_MEMORY);
                    break;
                }
                candidate_ = new (storage) Candidate{};
                if (!file_.SaveCopy(request_.name,
                                    request_.request_id,
                                    status_.name,
                                    true,
                                    &candidate_->document)) {
                    Finish(FileError());
                    break;
                }
                phase_ = Phase::File;
            } else {
                const bool accepted =
                    request_.op == BANK_OPEN
                        ? file_.LoadIndex(request_.name)
                        : file_.SaveCopy(request_.name,
                                         request_.request_id,
                                         request_.op == BANK_NEW ? nullptr : status_.name);
                if (!accepted) {
                    Finish(FileError());
                    break;
                }
                status_.omitted = 0;
                phase_ = Phase::File;
            }
            break;
        case Phase::File:
            file_.Pump();
            if (file_.Busy())
                break;
            if (file_.Status() == R::Saved) {
                if (!file_.LoadIndex(request_.name)) {
                    Finish(FileError());
                    break;
                }
                phase_ = Phase::Index;
            } else if (file_.Status() == R::Indexed) {
                index_ = file_.Index();
                status_.loaded = 1;
                Protocol::detail::CopyWireString(status_.name, sizeof(status_.name), request_.name);
                if (++status_.revision == 0)
                    ++status_.revision;
                Finish(BANK_OK);
            } else if (file_.Status() == R::VoiceRead)
                phase_ = Phase::Stage;
            else if (file_.Status() == R::PresetRead) {
                if (!AbsorbPreset())
                    Finish(BANK_BAD_FILE);
                else {
                    ++import_cursor_;
                    phase_ = Phase::ImportPresetNext;
                }
            } else if (import_cleared_)
                CompleteSetSoundFailed();
            else
                Finish(FileError());
            break;
        case Phase::Index:
            file_.Pump();
            if (file_.Busy())
                break;
            if (file_.Status() != R::Indexed) {
                Finish(FileError());
                break;
            }
            index_ = file_.Index();
            status_.loaded = 1;
            Protocol::detail::CopyWireString(status_.name, sizeof(status_.name), request_.name);
            if (++status_.revision == 0)
                ++status_.revision;
            Finish(BANK_OK);
            break;
        case Phase::Stage:
            if (IsImport()) {
                if (import_probing_ ? !SfzLoader::BeginProjectDocumentProbe(candidate_->document)
                                    : !SfzLoader::BeginProjectDocumentAt(
                                          candidate_->document, voice_map_[import_cursor_])) {
                    if (import_cleared_)
                        CompleteSetSoundFailed();
                    else
                        Finish(BANK_DEPENDENCY);
                    break;
                }
                phase_ = Phase::Load;
                break;
            }
            Finish(BANK_DEPENDENCY);  // only imports stage documents
            break;
        case Phase::Load:
            SfzLoader::PumpProjectLoad(candidate_->pool, memory_, io_, io_bytes_);
            if (SfzLoader::ProjectTrackBusy())
                break;
            if (SfzLoader::ProjectTrackError() != VOICE_ERROR_NONE) {
                if (import_cleared_)
                    CompleteSetSoundFailed();
                else
                    Finish(VoiceError(SfzLoader::ProjectTrackError()));
                break;
            }
            if (import_cleared_) {
                // Presets keep their slot numbers and are installed once every Voice
                // has landed. Each Voice commits on its own, so one failure never
                // takes the others with it.
                const uint8_t slot = voice_map_[import_cursor_];
                SfzLoader::RefreshProjectOwnership(candidate_->pool);
                VoiceSlotMask landed;
                landed.Set(slot);
                if (!SfzLoader::FinishPoolImport(true, landed, 0)) {
                    CompleteSetSoundFailed();
                    break;
                }
                stage_->Commit();
                stage_.reset();
                ++import_cursor_;
                phase_ = Phase::ImportNext;
                break;
            }
            if (import_probing_) {
                if (SfzLoader::ProbedMissingOrInvalid()) {
                    Finish(BANK_DEPENDENCY);
                    break;
                }
                SfzLoader::ForEachProbedSample(this, CountProbedSample);
            }
            ++import_cursor_;
            phase_ = import_probing_ ? Phase::ImportProbeNext : Phase::ImportNext;
            break;
        case Phase::ImportPresetNext:
            // At most 128 selected Presets; one record is read per pump.
            while (import_cursor_ < BankFile::kPresetSlots && !Selected(import_cursor_))
                ++import_cursor_;
            if (import_cursor_ < BankFile::kPresetSlots) {
                if (!file_.ReadPreset(SourceName(),
                                      static_cast<uint8_t>(import_cursor_),
                                      candidate_->incoming[import_cursor_],
                                      &Idx()))
                    Finish(FileError());
                else
                    phase_ = Phase::File;
                break;
            }
            // Every selected Preset is known, so the Voices it names are too. A
            // complete-set replace brings the whole Bank's Voices, named or not, and
            // so does BANK_IMPORT_ALL_VOICES; otherwise an unnamed Voice stays behind
            // and the result reports how many.
            {
                const bool every_voice =
                    request_.op == BANK_IMPORT_ALL || (request_.flags & BANK_IMPORT_ALL_VOICES);
                unsigned skipped = 0;
                for (uint16_t entry = 0; entry < BankFile::kVoiceEntries; ++entry) {
                    if (!Idx().VoiceUsed(static_cast<uint8_t>(entry)))
                        continue;
                    if (every_voice)
                        voice_needed_[entry / 32] |= uint32_t{1} << (entry % 32);
                    else if (!((voice_needed_[entry / 32] >> (entry % 32)) & 1u))
                        ++skipped;
                }
                import_skipped_ = static_cast<uint8_t>(skipped);
            }
            if (const uint8_t refusal = PlanVoices()) {
                Finish(refusal);
                break;
            }
            // Preflight first: estimate the selection's new sample audio against
            // what is free now, before any PCM is staged.
            import_probing_ = true;
            import_counted_ = import_overflow_ = false;
            import_needed_ = 0;
            import_new_samples_ = 0;
            import_available_ = SfzLoader::FreeSampleBytes(memory_);
            import_free_samples_ = static_cast<uint16_t>(SamplePool::kCapacity - pool_.Count());
            import_cursor_ = 0;
            phase_ = Phase::ImportProbeNext;
            break;
        case Phase::ImportProbeNext: {
            if (NextNeededVoice() != 0xFF) {
                if (!file_.ReadVoice(SourceName(),
                                     static_cast<uint8_t>(import_cursor_),
                                     candidate_->document,
                                     &Idx()))
                    Finish(FileError());
                else
                    phase_ = Phase::File;
                break;
            }
            import_counted_ = true;
            if (request_.op == BANK_IMPORT_ALL) {
                // Credit what releasing the outgoing set frees, except samples
                // the incoming set uses: those stay resident throughout.
                uint16_t records = 0;
                const uint64_t bytes = SfzLoader::ReclaimableWorkingSet(
                    pool_, candidate_->kept, candidate_->kept_count, records);
                const uint64_t available = import_available_ + bytes;
                import_available_ =
                    available > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(available);
                import_free_samples_ = static_cast<uint16_t>(import_free_samples_ + records);
            }
            // An estimate: allocator granularity can still refuse while staging.
            if (import_overflow_ || import_needed_ > import_available_ ||
                import_new_samples_ > import_free_samples_) {
                Finish(BANK_NO_MEMORY);
                break;
            }
            import_probing_ = false;
            import_cursor_ = 0;
            phase_ = Phase::ImportNext;
            if (request_.op != BANK_IMPORT_ALL)
                break;
            // Point of no return: end the probe lease, then stop every Track and
            // release the outgoing set.
            SfzLoader::FinishProjectLoad(false);
            stage_.reset();
            phase_ = Phase::ImportClear;
        } break;
        case Phase::ImportClear: {
            // Nothing has changed if the stop is refused.
            const StopState stop =
                boundary_.stop_tracks ? boundary_.stop_tracks(0xFFFF) : StopState::Refused;
            if (stop == StopState::Pending)
                break;  // the callback answers within a block
            if (stop == StopState::Refused) {
                if (boundary_.publish)
                    boundary_.publish();
                Finish(BANK_AUDIO_BUSY);
                break;
            }
            uint8_t track_slots[kNumTracks];
            if (!SfzLoader::ClearWorkingSet(
                    pool_, memory_, candidate_->kept, candidate_->kept_count, track_slots)) {
                if (boundary_.publish)
                    boundary_.publish();
                Finish(BANK_DEPENDENCY);
                break;
            }
            import_cleared_ = true;
            phase_ = Phase::ImportNext;
        } break;
        case Phase::ImportNext:
            // At most 128 Voices; documents and PCM load cooperatively.
            if (NextNeededVoice() == 0xFF) {
                phase_ = import_cleared_ ? Phase::ImportFinish : Phase::ImportCommit;
                break;
            }
            if (import_cleared_ && !BeginCompleteSetSound())
                CompleteSetSoundFailed();
            else if (!file_.ReadVoice(SourceName(),
                                      static_cast<uint8_t>(import_cursor_),
                                      candidate_->document,
                                      &Idx())) {
                if (import_cleared_)
                    CompleteSetSoundFailed();
                else
                    Finish(FileError());
            } else
                phase_ = Phase::File;
            break;
        case Phase::ImportFinish: {
            // Every Voice that could land has; now the Bank's Presets replace the
            // outgoing ones at the same slot numbers, so Tracks keep theirs.
            uint16_t retargeted = 0;
            if (!BeginCompleteSetSound() || !InstallPresets(retargeted)) {
                if (boundary_.publish)
                    boundary_.publish();
                Finish(BANK_DEPENDENCY);
                break;
            }
            SfzLoader::RefreshProjectOwnership(candidate_->pool);
            if (!SfzLoader::FinishPoolImport(true, VoiceSlotMask{}, retargeted)) {
                if (boundary_.publish)
                    boundary_.publish();
                Finish(BANK_DEPENDENCY);
                break;
            }
            stage_->Commit();
            stage_.reset();
            SfzLoader::ReleaseUnownedSamples(
                pool_, memory_, candidate_->kept, candidate_->kept_count);
            if (boundary_.publish)
                boundary_.publish();
            Finish(import_failures_ ? BANK_PARTIAL : BANK_OK);
        } break;
        case Phase::ImportCommit: {
            // Presets keep their slot numbers: a replaced Preset keeps its identity,
            // so each Track that played it plays the imported one in that slot.
            uint16_t retargeted = 0;
            if (!InstallPresets(retargeted)) {
                Finish(BANK_DEPENDENCY);
                break;
            }
            SfzLoader::RefreshProjectOwnership(candidate_->pool);
            retargeted_ = retargeted;
            phase_ = Phase::ImportCommitStop;
        }
            [[fallthrough]];
        case Phase::ImportCommitStop: {
            const StopState stop = !retargeted_            ? StopState::Stopped
                                   : boundary_.stop_tracks ? boundary_.stop_tracks(retargeted_)
                                                           : StopState::Refused;
            if (stop == StopState::Pending)
                break;  // the callback answers within a block
            if (stop == StopState::Refused) {
                if (boundary_.publish)
                    boundary_.publish();
                Finish(BANK_AUDIO_BUSY);
                break;
            }
            // No fallible I/O or allocation after the stop fence.
            if (!SfzLoader::FinishPoolImport(true, import_slots_, retargeted_)) {
                if (boundary_.publish)
                    boundary_.publish();
                Finish(BANK_DEPENDENCY);
                break;
            }
            stage_->Commit();
            if (boundary_.publish)
                boundary_.publish();
            Finish(BANK_OK);
        } break;
        case Phase::ExportFile:
            file_.Pump();
            if (file_.ComposeReady())
                phase_ = Phase::ExportPresetNext;
            else if (!file_.Busy())
                Finish(FileError());
            break;
        case Phase::ExportPresetNext: {
            // Ascending slots, one Preset per pump. A ref to a Voice slot that holds no
            // sound is dropped: there is nothing to store for it.
            while (import_cursor_ < BankFile::kPresetSlots &&
                   !export_wanted_.Test(static_cast<uint8_t>(import_cursor_)))
                ++import_cursor_;
            const auto* presets = SfzLoader::WorkingPresets();
            const auto* voices = SfzLoader::WorkingVoices();
            if (import_cursor_ == BankFile::kPresetSlots) {
                import_cursor_ = 0;  // now the Voices, in slot order
                phase_ = Phase::ExportNext;
                break;
            }
            const auto& record = presets->At(static_cast<uint8_t>(import_cursor_));
            if (!record.id) {
                Finish(BANK_STALE);
                break;
            }
            Preset out = record.preset;
            out.count = 0;
            for (auto& ref: out.refs)
                ref = VoiceRef{};
            for (uint8_t i = 0; i < record.preset.count; ++i) {
                const VoiceRef& ref = record.preset.refs[i];
                if (ref.voice >= VoicePool::kCapacity || !voices->At(ref.voice).id)
                    continue;
                out.refs[out.count++] = ref;
            }
            if (!file_.AppendPreset(static_cast<uint8_t>(import_cursor_), out)) {
                Finish(FileError());
                break;
            }
            ++import_cursor_;
        } break;
        case Phase::ExportNext: {
            // Voice slots in ascending order; each Voice is snapshotted with its card
            // dependency checks.
            while (import_cursor_ < BankFile::kVoiceEntries &&
                   !export_voices_.Test(static_cast<uint8_t>(import_cursor_)))
                ++import_cursor_;
            if (import_cursor_ == BankFile::kVoiceEntries) {
                if (!file_.FinishCompose())
                    Finish(FileError());
                else if (project_kind_)
                    Finish(BANK_OK);  // the closed file stays for the Project to rename
                else
                    phase_ = Phase::File;  // publish, then open the new Bank's index
                break;
            }
            const auto* live = SfzLoader::WorkingVoices();
            const uint32_t id = live ? live->At(static_cast<uint8_t>(import_cursor_)).id : 0;
            if (!id || !SfzLoader::BeginBankSnapshotId(id)) {
                Finish(id ? BANK_DEPENDENCY : BANK_EMPTY_SLOT);
                break;
            }
            phase_ = Phase::ExportSnapshot;
        } break;
        case Phase::ExportSnapshot:
            SfzLoader::Pump(pool_, memory_, io_, io_bytes_);
            if (SfzLoader::Busy())
                break;
            if (SfzLoader::ProjectSnapshotError() != VOICE_ERROR_NONE) {
                Finish(VoiceError(SfzLoader::ProjectSnapshotError()));
                break;
            }
            if (!file_.AppendVoice(static_cast<uint8_t>(import_cursor_),
                                   SfzLoader::BankSnapshot())) {
                Finish(FileError());
                break;
            }
            ++import_cursor_;
            phase_ = Phase::ExportNext;
            break;
        case Phase::Idle:
            break;
    }
}
}  // namespace WaveX::Storage
