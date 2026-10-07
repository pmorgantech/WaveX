#include "bank_session.hpp"

#include <algorithm>
#include <cstdio>
#include <new>

namespace WaveX::Storage {
using namespace Protocol;
using namespace AudioEngine;
using R = BankFileJob::Result;
namespace {
bool IsSlotTransfer(uint8_t op) {
    return op == BANK_COPY_SLOT || op == BANK_MOVE_SLOT;
}
bool IsRecall(uint8_t op) {
    return op == BANK_RECALL || op == BANK_PROGRAM_RECALL;
}
}  // namespace
BankSession::BankSession(
    SampleMemMgr& memory, SamplePool& pool, uint8_t* io, uint32_t bytes, Boundary boundary)
    : memory_(memory), pool_(pool), io_(io), io_bytes_(bytes), boundary_(boundary) {}
BankSession::~BankSession() {
    file_.Cancel();
    Cleanup();
}
void BankSession::CaptureProjectPath(char (&path)[BROWSE_PATH_MAX]) const {
    path[0] = 0;
    if (status_.loaded)
        std::snprintf(path, sizeof(path), "0:/wavex/banks/%s.wxb", status_.name);
}
bool BankSession::ProjectBankName(const char* path, char (&name)[24]) {
    name[0] = 0;
    if (!path[0])
        return true;
    constexpr char prefix[] = "0:/wavex/banks/";
    constexpr size_t prefix_bytes = sizeof(prefix) - 1;
    const auto bytes = std::strlen(path);
    if (bytes <= prefix_bytes + 4 || bytes >= prefix_bytes + sizeof(name) + 4 ||
        std::strncmp(path, prefix, prefix_bytes) != 0 || std::strcmp(path + bytes - 4, ".wxb") != 0)
        return false;
    const auto name_bytes = bytes - prefix_bytes - 4;
    std::memcpy(name, path + prefix_bytes, name_bytes);
    name[name_bytes] = 0;
    return BankFile::ValidName(name);
}
void BankSession::RestoreProject(const char* name, const BankFile::Index& index) {
    index_ = index;
    selected_bank_ = 0;
    bank_selected_ = false;
    status_.loaded = name[0] != 0;
    Protocol::detail::CopyWireString(status_.name, sizeof(status_.name), name);
    if (++status_.revision == 0)
        ++status_.revision;
    RefreshSlot();
    reply_ = true;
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
    const auto& slot = index_.slots[status_.slot];
    status_.occupied = status_.loaded && slot.used();
    Protocol::detail::CopyWireString(
        status_.instrument, sizeof(status_.instrument), status_.occupied ? slot.name : "");
}
bool BankSession::Request(const BankOpMessage& request, bool external_busy) {
    if (!IsValidBankOp(request))
        return false;
    return BeginRequest(request, external_busy, static_cast<uint16_t>(1u << request.track));
}
bool BankSession::RequestSlotOperation(const BankSlotOpMessage& message, bool external_busy) {
    if (!IsValidBankSlotOp(message))
        return false;
    BankOpMessage request;
    request.request_id = message.request_id;
    request.revision = message.revision;
    request.op = message.op;
    request.slot = message.destination_slot;
    request.flags = message.flags;
    std::memcpy(request.name, message.name, sizeof(request.name));
    return BeginRequest(request, external_busy, 0, message.source_slot);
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
bool BankSession::IsImport() const {
    return request_.op == BANK_IMPORT_ADD || request_.op == BANK_IMPORT_REPLACE ||
           request_.op == BANK_IMPORT_ALL;
}
// Replace complete set loads each sound as its own additive transaction into
// the emptied Pool, so one failure never takes the others with it.
bool BankSession::BeginCompleteSetSound() {
    auto& instruments = candidate_->instruments;
    for (uint8_t slot = 0; slot < InstrumentPool::kCapacity; ++slot)
        if (const uint32_t id = instruments.At(slot).id)
            instruments.Remove(id);
    stage_.emplace(pool_, candidate_->pool, memory_);
    return stage_->BeginAdditions() &&
           SfzLoader::BeginProjectLoad(
               candidate_->tracks, SfzLoader::SampleMetadataAuthority::AssetSidecar, true);
}
void BankSession::CompleteSetSoundFailed() {
    if (SfzLoader::ProjectLoadActive()) {
        SfzLoader::CancelProjectTrack(candidate_->pool, memory_);
        SfzLoader::FinishProjectLoad(false);
    }
    stage_.reset();  // releases only this sound's newly staged PCM
    import_destination_[preload_slot_] = kNoInstrument;
    ++import_failures_;
    ++preload_slot_;
    phase_ = Phase::ImportNext;
}
// Destinations are decided before any card work; the Pool cannot change while
// this owner is busy. Add reserves every free own number first, so a moved
// sound never takes the number a later selection would have kept.
bool BankSession::PlanImport(const BankImportMessage& request) {
    std::fill_n(import_destination_, BankFile::kSlots, kNoInstrument);
    import_slots_.Clear();
    const auto* live = SfzLoader::WorkingInstruments();
    if (!live)
        return false;
    const auto selected = [&](uint16_t slot) {
        return ((request.selection[slot / 32] >> (slot % 32)) & 1u) != 0;
    };
    const auto place = [&](uint16_t source, uint8_t destination) {
        import_destination_[source] = destination;
        import_slots_.Set(destination);
    };
    if (request.op == BANK_IMPORT_REPLACE) {
        for (uint16_t slot = 0; slot < BankFile::kSlots; ++slot)
            if (selected(slot)) {
                if (slot >= InstrumentPool::kCapacity)
                    return false;
                place(slot, static_cast<uint8_t>(slot));
            }
        return true;
    }
    InstrumentSlotMask taken;
    for (uint8_t slot = 0; slot < InstrumentPool::kCapacity; ++slot)
        taken.Set(slot, live->At(slot).id != 0);
    for (uint16_t slot = 0; slot < BankFile::kSlots; ++slot)
        if (selected(slot) && slot < InstrumentPool::kCapacity &&
            !taken.Test(static_cast<uint8_t>(slot))) {
            taken.Set(static_cast<uint8_t>(slot));
            place(slot, static_cast<uint8_t>(slot));
        }
    uint8_t next = 0;
    for (uint16_t slot = 0; slot < BankFile::kSlots; ++slot) {
        if (!selected(slot) || import_destination_[slot] != kNoInstrument)
            continue;
        while (next < InstrumentPool::kCapacity && taken.Test(next))
            ++next;
        if (next == InstrumentPool::kCapacity)
            return false;
        taken.Set(next);
        place(slot, next);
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
    BankImportMessage plan = request;
    if (request.op == BANK_IMPORT_ALL) {
        // The whole Bank: every occupied slot at its own number.
        for (uint16_t slot = 0; slot < BankFile::kSlots; ++slot)
            if (index_.slots[slot].used())
                plan.selection[slot / 32] |= 1u << (slot % 32);
        if (!(plan.selection[0] | plan.selection[1] | plan.selection[2] | plan.selection[3]))
            return reject(BANK_EMPTY_SLOT);
        plan.op = BANK_IMPORT_REPLACE;
    }
    for (uint16_t slot = 0; slot < BankFile::kSlots; ++slot)
        if (((plan.selection[slot / 32] >> (slot % 32)) & 1u) && !index_.slots[slot].used())
            return reject(BANK_EMPTY_SLOT);
    if (request.op != BANK_IMPORT_ADD && !(request.flags & BANK_CONFIRM_REPLACE))
        return reject(BANK_CONFIRM_REQUIRED);
    if (!PlanImport(plan))
        return reject(BANK_POOL_FULL);
    request_ = BankOpMessage{};
    request_.request_id = request.request_id;
    request_.revision = request.revision;
    request_.op = request.op;
    request_.flags = request.flags;
    preload_slot_ = 0;
    recall_targets_ = import_retargeted_ = 0;
    import_counted_ = import_cleared_ = false;
    import_failures_ = 0;
    status_.busy = 1;
    status_.active_request_id = request.request_id;
    status_.active_op = request.op;
    phase_ = Phase::Begin;
    return true;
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
    const auto* live = SfzLoader::WorkingInstruments();
    if (!live)
        return reject(BANK_NO_MEMORY);
    const bool all = !(request.selection[0] | request.selection[1] | request.selection[2] |
                       request.selection[3]);
    export_slots_.Clear();
    for (uint16_t slot = 0; slot < BankFile::kSlots; ++slot) {
        const bool selected = all || ((request.selection[slot / 32] >> (slot % 32)) & 1u);
        if (!selected)
            continue;
        const bool occupied = slot < InstrumentPool::kCapacity && live->At(slot).id;
        if (occupied)
            export_slots_.Set(static_cast<uint8_t>(slot));
        else if (!all)
            return reject(BANK_EMPTY_SLOT);
    }
    if (!export_slots_.Any())
        return reject(BANK_EMPTY_SLOT);
    request_ = BankOpMessage{};
    request_.request_id = request.request_id;
    request_.revision = request.revision;
    request_.op = BANK_EXPORT;
    std::memcpy(request_.name, request.name, sizeof(request_.name));
    export_slot_ = 0;
    status_.busy = 1;
    status_.active_request_id = request.request_id;
    status_.active_op = BANK_EXPORT;
    phase_ = Phase::Begin;
    return true;
}
void BankSession::MapRequest(const BankMapOpMessage& request, bool external_busy) {
    if (!IsValidBankMapOp(request))
        return;
    if (request.op != BANK_MAP_GET && !(map_status_.completed_request_id == request.request_id &&
                                        map_status_.completed_op == request.op)) {
        uint8_t error = BANK_OK;
        if (Busy() || external_busy)
            error = BANK_BUSY;
        else if (request.revision != status_.revision)
            error = BANK_STALE;
        else if (request.op == BANK_MAP_ASSIGN && !status_.loaded)
            error = BANK_NO_BANK;
        else if (!map_.Set(request.number, request.op == BANK_MAP_ASSIGN ? status_.name : ""))
            error = BANK_NO_SPACE;
        else {
            if (++status_.revision == 0)
                ++status_.revision;
            reply_ = true;
        }
        map_status_.completed_request_id = request.request_id;
        map_status_.completed_op = request.op;
        map_status_.error = error;
    }
    map_status_.request_id = request.request_id;
    map_status_.revision = status_.revision;
    map_status_.number = request.number;
    map_status_.busy = Busy() || external_busy;
    map_status_.loaded = status_.loaded;
    map_status_.count = map_.Count();
    const auto* mapped = map_.Find(request.number);
    Protocol::detail::CopyWireString(
        map_status_.name, sizeof(map_status_.name), mapped ? mapped : "");
    Protocol::detail::CopyWireString(
        map_status_.current, sizeof(map_status_.current), status_.name);
    map_reply_ = true;
}
void BankSession::SelectBank(const MidiCcMessage& message, bool external_busy) {
    if (!IsValidMidiCc(message) || (message.cc != 0 && message.cc != 32) || Busy() || external_busy)
        return;
    uint8_t tracks[kNumTracks];
    const auto count = SfzLoader::TracksForMidiChannel(message.channel, tracks, kNumTracks);
    for (uint8_t i = 0; i < count; ++i) {
        if (!SfzLoader::TrackProgramChange(tracks[i]))
            continue;
        selected_bank_ = message.cc == 0 ? (selected_bank_ & 127) | (uint16_t(message.value) << 7)
                                         : (selected_bank_ & 0x3f80) | message.value;
        bank_selected_ = true;
        return;
    }
}
bool BankSession::ProgramChange(const MidiProgramMessage& message, bool external_busy) {
    if (!IsValidMidiProgram(message) || Busy() || external_busy)
        return false;  // never defer an event across storage/routing changes
    uint8_t tracks[kNumTracks];
    const uint8_t count = SfzLoader::TracksForMidiChannel(message.channel, tracks, kNumTracks);
    uint16_t targets = 0;
    uint8_t source = 0;
    for (uint8_t i = 0; i < count; ++i)
        if (SfzLoader::TrackProgramChange(tracks[i])) {
            source = tracks[i];
            targets |= static_cast<uint16_t>(1u << source);
        }
    if (!targets)
        return false;
    do {
        if (++program_id_ == 0)
            ++program_id_;
    } while (program_id_ == status_.active_request_id ||
             program_id_ == status_.completed_request_id);
    BankOpMessage request;
    request.request_id = program_id_;
    request.revision = status_.revision;
    request.op = BANK_PROGRAM_RECALL;
    request.slot = message.program;
    request.track = source;
    if (bank_selected_) {
        const auto* mapped = map_.Find(selected_bank_);
        if (!mapped) {
            status_.request_id = status_.completed_request_id = request.request_id;
            status_.completed_op = BANK_PROGRAM_RECALL;
            status_.error = BANK_NOT_FOUND;
            reply_ = true;
            return false;
        }
        Protocol::detail::CopyWireString(request.name, sizeof(request.name), mapped);
    }
    return BeginRequest(request, false, targets);
}
bool BankSession::BeginRequest(const BankOpMessage& request,
                               bool external_busy,
                               uint16_t targets,
                               int source_slot) {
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
    if (!IsRecall(request.op) && request.op != BANK_PRELOAD && !BankFile::ValidName(request.name))
        return reject(BANK_BAD_NAME);
    const bool mapped_recall = request.op == BANK_PROGRAM_RECALL && request.name[0];
    if (request.op >= BANK_SAVE_COPY && !status_.loaded && !mapped_recall)
        return reject(BANK_NO_BANK);
    if ((IsRecall(request.op) || request.op == BANK_CLEAR_COPY) && !status_.occupied &&
        !mapped_recall)
        return reject(BANK_EMPTY_SLOT);
    if (IsSlotTransfer(request.op)) {
        if (source_slot == request.slot)
            return reject(BANK_BAD_SLOT);
        if (source_slot < 0 || !index_.slots[source_slot].used())
            return reject(BANK_EMPTY_SLOT);
    }
    if ((request.op == BANK_MOVE_SLOT || (request.op == BANK_COPY_SLOT && status_.occupied) ||
         request.op == BANK_RECALL || request.op == BANK_CLEAR_COPY ||
         (request.op == BANK_STORE_COPY && status_.occupied)) &&
        !(request.flags & BANK_CONFIRM_REPLACE))
        return reject(BANK_CONFIRM_REQUIRED);
    request_ = request;
    source_slot_ = source_slot;
    recall_targets_ = targets;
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
uint8_t BankSession::InstrumentError(uint8_t error) const {
    if (error == INST_ERROR_NO_MEMORY || error == INST_ERROR_TOO_LARGE)
        return BANK_NO_MEMORY;
    if (error == INST_ERROR_IO)
        return BANK_IO;
    return BANK_DEPENDENCY;
}
void BankSession::Finish(uint8_t error) {
    file_.Cancel();
    Cleanup();
    if (IsImport()) {
        import_result_ = BankImportResultMessage{};
        import_result_.request_id = request_.request_id;
        import_result_.op = request_.op;
        import_result_.error = error;
        const bool placed = error == BANK_OK || error == BANK_PARTIAL;
        for (uint16_t slot = 0; placed && slot < BankFile::kSlots; ++slot) {
            const uint8_t destination = import_destination_[slot];
            if (destination == kNoInstrument)
                continue;
            import_result_.destination[slot] = destination;
            import_result_.moved += destination != slot;
        }
        if (import_counted_) {
            import_result_.needed_bytes =
                import_needed_ > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(import_needed_);
            import_result_.available_bytes = import_available_;
            import_result_.new_samples = import_new_samples_;
            import_result_.free_samples = import_free_samples_;
        }
        import_reply_ = true;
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
        case Phase::Snapshot:
            return "snapshot";
        case Phase::Stage:
            return "stage";
        case Phase::Load:
            return "load";
        case Phase::Commit:
            return "commit";
        case Phase::PreloadNext:
            return "preload_next";
        case Phase::ImportProbeNext:
            return "import_probe_next";
        case Phase::ImportNext:
            return "import_next";
        case Phase::ImportCommit:
            return "import_commit";
        case Phase::ExportFile:
            return file_.StepName();
        case Phase::ExportNext:
            return "export_next";
        case Phase::ExportSnapshot:
            return "export_snapshot";
    }
    return "unknown";
}
void BankSession::Pump() {
    if (!Busy())
        return;
    switch (phase_) {
        case Phase::Begin:
            if (request_.op == BANK_EXPORT) {
                if (!file_.Compose(request_.name, request_.request_id)) {
                    Finish(FileError());
                    break;
                }
                phase_ = Phase::ExportFile;
            } else if (request_.op == BANK_STORE_COPY) {
                if (!SfzLoader::BeginBankSnapshot(request_.track)) {
                    Finish(BANK_DEPENDENCY);
                    break;
                }
                phase_ = Phase::Snapshot;
            } else if (IsRecall(request_.op) || request_.op == BANK_PRELOAD || IsImport()) {
                void* storage = nullptr;
                if (!memory_.alloc(sizeof(Candidate), &candidate_mem_) ||
                    !memory_.ptr(candidate_mem_, &storage)) {
                    Finish(BANK_NO_MEMORY);
                    break;
                }
                candidate_ = new (storage) Candidate{};
                if (IsImport()) {
                    // Add never retires live PCM; Replace may, after the stop fence.
                    stage_.emplace(pool_, candidate_->pool, memory_);
                    const bool staged = request_.op == BANK_IMPORT_REPLACE
                                            ? stage_->Begin(UINT16_MAX, true)
                                            : stage_->BeginAdditions();
                    if (!staged || !SfzLoader::BeginProjectLoad(
                                       candidate_->tracks,
                                       SfzLoader::SampleMetadataAuthority::AssetSidecar,
                                       true)) {
                        Finish(BANK_DEPENDENCY);
                        break;
                    }
                    for (uint8_t slot = 0;
                         request_.op == BANK_IMPORT_REPLACE && slot < InstrumentPool::kCapacity;
                         ++slot) {
                        if (!import_slots_.Test(slot))
                            continue;
                        const uint16_t users = SfzLoader::ReleaseProjectSlot(slot);
                        for (uint8_t t = 0; t < kNumTracks; ++t)
                            if (users & (1u << t))
                                import_retarget_slot_[t] = slot;
                        import_retargeted_ |= users;
                    }
                    // Preflight first: estimate the selection's new sample audio
                    // against what is free now, before any PCM is staged.
                    import_probing_ = true;
                    import_counted_ = import_overflow_ = false;
                    import_needed_ = 0;
                    import_new_samples_ = 0;
                    import_available_ = SfzLoader::FreeSampleBytes(memory_);
                    import_free_samples_ =
                        static_cast<uint16_t>(SamplePool::kCapacity - pool_.Count());
                    preload_slot_ = 0;
                    phase_ = Phase::ImportProbeNext;
                    break;
                }
                if (request_.op == BANK_PRELOAD) {
                    stage_.emplace(pool_, candidate_->pool, memory_);
                    if (!stage_->BeginAdditions() ||
                        !SfzLoader::BeginProjectLoad(
                            candidate_->tracks, SfzLoader::SampleMetadataAuthority::AssetSidecar)) {
                        Finish(BANK_DEPENDENCY);
                        break;
                    }
                    preload_slot_ = 0;
                    phase_ = Phase::PreloadNext;
                    break;
                }
                if (!file_.ReadInstrument(request_.op == BANK_PROGRAM_RECALL && request_.name[0]
                                              ? request_.name
                                              : status_.name,
                                          request_.slot,
                                          candidate_->document)) {
                    Finish(FileError());
                    break;
                }
                phase_ = Phase::File;
            } else if (IsSlotTransfer(request_.op)) {
                if (!file_.TransferCopy(request_.name,
                                        request_.request_id,
                                        status_.name,
                                        static_cast<uint8_t>(source_slot_),
                                        request_.slot,
                                        request_.op == BANK_MOVE_SLOT)) {
                    Finish(FileError());
                    break;
                }
                phase_ = Phase::File;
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
                                    -1,
                                    nullptr,
                                    true,
                                    &candidate_->document)) {
                    Finish(FileError());
                    break;
                }
                phase_ = Phase::File;
            } else {
                bool accepted =
                    request_.op == BANK_OPEN
                        ? file_.LoadIndex(request_.name)
                        : file_.SaveCopy(request_.name,
                                         request_.request_id,
                                         request_.op == BANK_NEW ? nullptr : status_.name,
                                         request_.op == BANK_CLEAR_COPY ? request_.slot : -1);
                if (!accepted) {
                    Finish(FileError());
                    break;
                }
                phase_ = Phase::File;
            }
            break;
        case Phase::Snapshot:
            SfzLoader::Pump(pool_, memory_, io_, io_bytes_);
            if (SfzLoader::Busy())
                break;
            if (SfzLoader::ProjectSnapshotError() != INST_ERROR_NONE) {
                Finish(InstrumentError(SfzLoader::ProjectSnapshotError()));
                break;
            }
            if (!file_.SaveCopy(request_.name,
                                request_.request_id,
                                status_.name,
                                request_.slot,
                                &SfzLoader::BankSnapshot())) {
                Finish(FileError());
                break;
            }
            phase_ = Phase::File;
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
                selected_bank_ = 0;
                bank_selected_ = false;
                index_ = file_.Index();
                status_.loaded = 1;
                Protocol::detail::CopyWireString(status_.name, sizeof(status_.name), request_.name);
                if (++status_.revision == 0)
                    ++status_.revision;
                Finish(BANK_OK);
            } else if (file_.Status() == R::InstrumentRead)
                phase_ = Phase::Stage;
            else if (import_cleared_)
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
            selected_bank_ = 0;
            bank_selected_ = false;
            index_ = file_.Index();
            status_.loaded = 1;
            Protocol::detail::CopyWireString(status_.name, sizeof(status_.name), request_.name);
            if (++status_.revision == 0)
                ++status_.revision;
            Finish(BANK_OK);
            break;
        case Phase::Stage:
            if (IsImport()) {
                if (import_probing_
                        ? !SfzLoader::BeginProjectDocumentProbe(candidate_->document)
                        : !SfzLoader::BeginProjectDocumentAt(candidate_->document,
                                                             import_destination_[preload_slot_])) {
                    if (import_cleared_)
                        CompleteSetSoundFailed();
                    else
                        Finish(BANK_DEPENDENCY);
                    break;
                }
                phase_ = Phase::Load;
                break;
            }
            if (request_.op == BANK_PRELOAD) {
                if (!SfzLoader::BeginProjectPreload(candidate_->document)) {
                    Finish(BANK_DEPENDENCY);
                    break;
                }
                phase_ = Phase::Load;
                break;
            }
            stage_.emplace(pool_, candidate_->pool, memory_);
            if (!stage_->Begin(UINT16_MAX, true) ||
                !SfzLoader::BeginProjectLoad(
                    candidate_->tracks, SfzLoader::SampleMetadataAuthority::AssetSidecar, true) ||
                !SfzLoader::BeginProjectDocument(request_.track, candidate_->document)) {
                Finish(BANK_DEPENDENCY);
                break;
            }
            phase_ = Phase::Load;
            break;
        case Phase::Load:
            SfzLoader::PumpProjectLoad(candidate_->pool, memory_, io_, io_bytes_);
            if (SfzLoader::ProjectTrackBusy())
                break;
            if (SfzLoader::ProjectTrackError() != INST_ERROR_NONE) {
                if (import_cleared_)
                    CompleteSetSoundFailed();
                else
                    Finish(InstrumentError(SfzLoader::ProjectTrackError()));
                break;
            }
            if (import_cleared_) {
                // Tracks keep their slot numbers. They are silent until their slot
                // lands, so this additive commit needs no further stop fence.
                const uint8_t slot = import_destination_[preload_slot_];
                uint16_t retargeted = 0;
                for (uint8_t t = 0; t < kNumTracks; ++t)
                    if (import_track_slots_[t] == slot && SfzLoader::AssignProjectTrack(t, slot))
                        retargeted |= static_cast<uint16_t>(1u << t);
                SfzLoader::RefreshProjectOwnership(candidate_->pool);
                InstrumentSlotMask landed;
                landed.Set(slot);
                if (!SfzLoader::FinishPoolImport(true, landed, retargeted)) {
                    CompleteSetSoundFailed();
                    break;
                }
                stage_->Commit();
                stage_.reset();
                ++preload_slot_;
                phase_ = Phase::ImportNext;
                break;
            }
            if (IsImport()) {
                if (import_probing_) {
                    if (SfzLoader::ProbedMissingOrInvalid()) {
                        Finish(BANK_DEPENDENCY);
                        break;
                    }
                    SfzLoader::ForEachProbedSample(this, CountProbedSample);
                }
                ++preload_slot_;
                phase_ = import_probing_ ? Phase::ImportProbeNext : Phase::ImportNext;
                break;
            }
            if (IsRecall(request_.op)) {
                const auto id = candidate_->tracks.At(request_.track).instrument_id;
                for (uint8_t t = 0; t < kNumTracks; ++t)
                    if (recall_targets_ & (1u << t))
                        candidate_->tracks.Assign(t, id);
                SfzLoader::RefreshProjectOwnership(candidate_->pool);
            }
            phase_ = request_.op == BANK_PRELOAD ? Phase::PreloadNext : Phase::Commit;
            break;
        case Phase::PreloadNext:
            // At most 128 index entries; documents and PCM load cooperatively.
            while (preload_slot_ < BankFile::kSlots && !index_.slots[preload_slot_].used())
                ++preload_slot_;
            if (preload_slot_ == BankFile::kSlots) {
                SfzLoader::FinishProjectLoad(false);
                stage_->Commit();  // additive: never retires live PCM or changes Tracks
                Finish(BANK_OK);
            } else if (!file_.ReadInstrument(status_.name, preload_slot_++, candidate_->document))
                Finish(FileError());
            else
                phase_ = Phase::File;
            break;
        case Phase::ImportProbeNext:
            while (preload_slot_ < BankFile::kSlots &&
                   import_destination_[preload_slot_] == kNoInstrument)
                ++preload_slot_;
            if (preload_slot_ < BankFile::kSlots) {
                if (!file_.ReadInstrument(
                        status_.name, static_cast<uint8_t>(preload_slot_), candidate_->document))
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
            preload_slot_ = 0;
            phase_ = Phase::ImportNext;
            if (request_.op != BANK_IMPORT_ALL)
                break;
            // Point of no return: end the probe lease, stop every Track and
            // release the outgoing set. Nothing has changed if the stop fails.
            SfzLoader::FinishProjectLoad(false);
            stage_.reset();
            if (!boundary_.stop_tracks || !boundary_.stop_tracks(0xFFFF)) {
                if (boundary_.publish)
                    boundary_.publish();
                Finish(BANK_AUDIO_BUSY);
                break;
            }
            if (!SfzLoader::ClearWorkingSet(pool_,
                                            memory_,
                                            candidate_->kept,
                                            candidate_->kept_count,
                                            import_track_slots_)) {
                if (boundary_.publish)
                    boundary_.publish();
                Finish(BANK_DEPENDENCY);
                break;
            }
            import_cleared_ = true;
            break;
        case Phase::ImportNext:
            // At most 128 selected slots; documents and PCM load cooperatively.
            while (preload_slot_ < BankFile::kSlots &&
                   import_destination_[preload_slot_] == kNoInstrument)
                ++preload_slot_;
            if (preload_slot_ == BankFile::kSlots) {
                if (!import_cleared_) {
                    phase_ = Phase::ImportCommit;
                    break;
                }
                SfzLoader::ReleaseUnownedSamples(
                    pool_, memory_, candidate_->kept, candidate_->kept_count);
                if (boundary_.publish)
                    boundary_.publish();
                Finish(import_failures_ ? BANK_PARTIAL : BANK_OK);
            } else if (import_cleared_ && !BeginCompleteSetSound())
                CompleteSetSoundFailed();
            else if (!file_.ReadInstrument(
                         status_.name, static_cast<uint8_t>(preload_slot_), candidate_->document)) {
                if (import_cleared_)
                    CompleteSetSoundFailed();
                else
                    Finish(FileError());
            } else
                phase_ = Phase::File;
            break;
        case Phase::ExportFile:
            file_.Pump();
            if (file_.ComposeReady())
                phase_ = Phase::ExportNext;
            else if (!file_.Busy())
                Finish(FileError());
            break;
        case Phase::ExportNext: {
            // Ascending slots; each sound is snapshotted with its card dependency checks.
            while (export_slot_ < InstrumentPool::kCapacity &&
                   !export_slots_.Test(static_cast<uint8_t>(export_slot_)))
                ++export_slot_;
            if (export_slot_ == InstrumentPool::kCapacity) {
                if (!file_.FinishCompose())
                    Finish(FileError());
                else
                    phase_ = Phase::File;  // publish, then open the new Bank's index
                break;
            }
            const auto* live = SfzLoader::WorkingInstruments();
            const uint32_t id = live ? live->At(static_cast<uint8_t>(export_slot_)).id : 0;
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
            if (SfzLoader::ProjectSnapshotError() != INST_ERROR_NONE) {
                Finish(InstrumentError(SfzLoader::ProjectSnapshotError()));
                break;
            }
            if (!file_.AppendDocument(static_cast<uint8_t>(export_slot_),
                                      SfzLoader::BankSnapshot())) {
                Finish(FileError());
                break;
            }
            ++export_slot_;
            phase_ = Phase::ExportNext;
            break;
        case Phase::ImportCommit: {
            // Tracks keep their slot numbers: each one that used a replaced
            // sound now references the imported sound in that same slot.
            bool assigned = true;
            for (uint8_t t = 0; t < kNumTracks; ++t)
                if (import_retargeted_ & (1u << t))
                    assigned &= SfzLoader::AssignProjectTrack(t, import_retarget_slot_[t]);
            if (!assigned) {
                Finish(BANK_DEPENDENCY);
                break;
            }
            SfzLoader::RefreshProjectOwnership(candidate_->pool);
            if (import_retargeted_ &&
                (!boundary_.stop_tracks || !boundary_.stop_tracks(import_retargeted_))) {
                if (boundary_.publish)
                    boundary_.publish();
                Finish(BANK_AUDIO_BUSY);
                break;
            }
            // No fallible I/O or allocation after the stop fence.
            if (!SfzLoader::FinishPoolImport(true, import_slots_, import_retargeted_)) {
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
        case Phase::Commit:
            if (!boundary_.stop_tracks || !boundary_.stop_tracks(recall_targets_)) {
                if (boundary_.publish)
                    boundary_.publish();
                Finish(BANK_AUDIO_BUSY);
                break;
            }
            // No fallible I/O/allocation after the stop fence. Only this
            // Instrument is copied to the captured targets; routing/mix are independent.
            if (!SfzLoader::FinishProjectLoad(true, request_.track, recall_targets_)) {
                if (boundary_.publish)
                    boundary_.publish();
                Finish(BANK_DEPENDENCY);
                break;
            }
            stage_->Commit();
            if (request_.op == BANK_PROGRAM_RECALL && request_.name[0]) {
                index_ = file_.Index();
                status_.loaded = 1;
                Protocol::detail::CopyWireString(status_.name, sizeof(status_.name), request_.name);
                if (++status_.revision == 0)
                    ++status_.revision;
            }
            if (boundary_.publish)
                boundary_.publish();
            Finish(BANK_OK);
            break;
        case Phase::Idle:
            break;
    }
}
}  // namespace WaveX::Storage
