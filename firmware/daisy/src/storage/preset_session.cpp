#include "preset_session.hpp"

#include <cstring>

namespace WaveX::Storage {
using namespace Protocol;
using namespace AudioEngine;
PresetSession::PresetSession(SampleMemMgr& memory, SamplePool& pool, Boundary boundary)
    : memory_(memory), pool_(pool), boundary_(boundary) {}

void PresetSession::Page(uint32_t request_id, uint8_t page, PresetPageMessage& out) {
    out = PresetPageMessage{};
    out.request_id = request_id;
    out.page = page;
    const auto* live = SfzLoader::WorkingPresets();
    if (!live || page >= PRESET_PAGES)
        return;
    out.generation = SfzLoader::PresetGeneration();
    out.count = live->Count();
    for (uint8_t i = 0; i < PRESET_PAGE_SLOTS; ++i) {
        const auto& record = live->At(static_cast<uint8_t>(page * PRESET_PAGE_SLOTS + i));
        if (!record.id)
            continue;
        auto& entry = out.entries[i];
        entry.id = record.id;
        entry.revision = record.revision;
        entry.tracks = SfzLoader::PresetUsers(record.id);
        entry.type = static_cast<uint8_t>(record.preset.type);
        entry.refs = record.preset.count;
        Protocol::detail::CopyWireString(entry.name, sizeof(entry.name), record.preset.name);
    }
}

// False unless the Tracks are stopped. A pending stop sets stop_pending_ and
// keeps their maps revoked for Execute's retry; a refusal restores them.
bool PresetSession::Stop(uint16_t tracks) {
    if (!tracks)
        return true;
    const StopState stop =
        boundary_.stop_tracks ? boundary_.stop_tracks(tracks) : StopState::Refused;
    if (stop == StopState::Stopped)
        return true;
    if (stop == StopState::Pending)
        stop_pending_ = true;
    else if (boundary_.publish)
        boundary_.publish();  // restore the stopped Tracks' voice maps
    return false;
}

bool PresetSession::Request(const PresetOpMessage& request, bool external_busy) {
    if (!IsValidPresetOp(request))
        return false;
    if (request.request_id == status_.request_id && request.op == status_.op) {
        reply_ = true;  // a lost reply: answer again, never rerun
        return false;
    }
    if (deferred_)
        return false;  // one command at a time; its retransmit is answered on completion
    return Execute(request, external_busy, false);
}

bool PresetSession::Resume(bool external_busy) {
    if (!deferred_)
        return false;
    deferred_ = false;
    return Execute(deferred_request_, external_busy, true);
}

bool PresetSession::Execute(const PresetOpMessage& request, bool external_busy, bool resumed) {
    const PresetStatusMessage previous = status_;
    status_ = PresetStatusMessage{};
    status_.request_id = request.request_id;
    status_.op = request.op;
    const bool ran = !external_busy && !SfzLoader::Busy();
    stop_pending_ = false;
    status_.error = ran ? Run(request) : static_cast<uint8_t>(PRESET_BUSY);
    if (stop_pending_) {
        // Nothing changed yet and the Tracks' maps stay revoked: run it again
        // once the callback has answered (Resume).
        status_ = previous;
        deferred_request_ = request;
        deferred_ = true;
        return false;
    }
    status_.generation = SfzLoader::PresetGeneration();
    reply_ = true;
    // Republish prepared maps and Track bindings (names, drum rows); this also
    // restores a Track stopped by a command that then failed, or by a
    // deferred one that could not run after all.
    if ((resumed || (ran && status_.error != PRESET_NO_MEMORY)) && boundary_.publish)
        boundary_.publish();
    return status_.error == PRESET_OK;
}

uint8_t PresetSession::Run(const PresetOpMessage& m) {
    const auto* live = SfzLoader::WorkingPresets();
    if (!live)
        return PRESET_NO_MEMORY;
    if (m.op != PRESET_NEW) {
        const auto& source = live->At(m.slot);
        if (!source.id)
            return PRESET_EMPTY_SLOT;
        if (source.id != m.id || source.revision != m.revision)
            return PRESET_STALE;
        status_.id = m.id;
        status_.slot = m.slot;
    }
    switch (m.op) {
        case PRESET_ASSIGN:
            return Assign(m);
        case PRESET_UNASSIGN:
            return Unassign(m);
        case PRESET_DUPLICATE:
            return Duplicate(m);
        case PRESET_RENAME:
            return SfzLoader::RenamePreset(m.id, m.revision, m.name);
        case PRESET_REMOVE:
            return Remove(m);
        default:  // PRESET_NEW
            return Create(m);
    }
}

uint8_t PresetSession::Assign(const PresetOpMessage& m) {
    const uint32_t current = SfzLoader::TrackPresetId(m.track);
    if (current != m.track_id)
        return PRESET_STALE;
    if (current == m.id)
        return PRESET_OK;  // already playing it
    if (current && !(m.flags & PRESET_CONFIRM))
        return PRESET_CONFIRM_REQUIRED;
    const auto tracks = static_cast<uint16_t>(1u << m.track);
    if (!Stop(tracks))
        return PRESET_AUDIO_BUSY;
    const uint8_t error = SfzLoader::AssignPreset(pool_, m.track, m.id, m.revision);
    if (error != PRESET_OK)
        return error;
    status_.tracks = tracks;
    return PRESET_OK;
}

uint8_t PresetSession::Unassign(const PresetOpMessage& m) {
    if (SfzLoader::TrackPresetId(m.track) != m.id)
        return PRESET_STALE;
    const auto tracks = static_cast<uint16_t>(1u << m.track);
    if (!Stop(tracks))
        return PRESET_AUDIO_BUSY;
    const uint8_t error = SfzLoader::AssignPreset(pool_, m.track, 0, 0);
    if (error != PRESET_OK)
        return error;
    SfzLoader::DropOrphanInterimPreset(m.id);  // an unassigned bridge Preset is not kept
    status_.tracks = tracks;
    return PRESET_OK;
}

// New, optionally from a Voice (the interim bridge) and optionally bound to a
// Track in the same command.
uint8_t PresetSession::Create(const PresetOpMessage& m) {
    const bool bind = m.track != PRESET_NONE;
    const uint32_t current = bind ? SfzLoader::TrackPresetId(m.track) : 0;
    if (bind) {
        if (current != m.track_id)
            return PRESET_STALE;
        if (current && !(m.flags & PRESET_CONFIRM))
            return PRESET_CONFIRM_REQUIRED;
    }
    const uint16_t tracks = bind ? static_cast<uint16_t>(1u << m.track) : uint16_t{0};
    if (bind && current && !Stop(tracks))
        return PRESET_AUDIO_BUSY;
    uint32_t id = 0;
    uint8_t error = SfzLoader::NewPreset(
        m.name,
        m.voice == PRESET_NONE ? kNoVoice : m.voice,
        m.type == PRESET_TYPE_DRUM ? PresetType::Drum : PresetType::Melodic,
        m.dest == PRESET_FIRST_FREE ? kNoPreset : m.dest,
        id,
        bind && m.voice != PRESET_NONE);  // a Voice bound to a Track is the bridge's
    if (error != PRESET_OK)
        return error;
    const auto* live = SfzLoader::WorkingPresets();
    if (bind) {
        error = SfzLoader::AssignPreset(pool_, m.track, id, live->Find(id)->revision);
        if (error != PRESET_OK) {
            uint16_t none = 0;
            SfzLoader::RemovePreset(pool_, id, live->Find(id)->revision, none);
            return error;
        }
        SfzLoader::DropOrphanInterimPreset(current);
        status_.tracks = tracks;
    }
    status_.id = id;
    status_.slot = live->Slot(id);
    return PRESET_OK;
}

// Into an occupied slot the copy replaces that Preset, and the Tracks that played
// it play the copy: Tracks keep their slot numbers.
uint8_t PresetSession::Duplicate(const PresetOpMessage& m) {
    const auto* live = SfzLoader::WorkingPresets();
    uint8_t dest = m.dest;
    uint16_t tracks = 0;
    if (dest == PRESET_FIRST_FREE) {
        if (live->Count() >= PresetPool::kCapacity)
            return PRESET_FULL;
        dest = kNoPreset;
    } else {
        const auto& occupant = live->At(dest);
        if (occupant.id != m.dest_id)
            return PRESET_STALE;
        if (occupant.id) {
            if (!(m.flags & PRESET_CONFIRM))
                return PRESET_CONFIRM_REQUIRED;
            tracks = SfzLoader::PresetUsers(occupant.id);
            if (!Stop(tracks))
                return PRESET_AUDIO_BUSY;
            uint16_t unbound = 0;
            SfzLoader::RemovePreset(pool_, occupant.id, occupant.revision, unbound);
            tracks = unbound;
        }
    }
    uint32_t id = 0;
    const uint8_t error = SfzLoader::DuplicatePreset(m.id, m.revision, m.name, dest, id);
    if (error != PRESET_OK)
        return error;
    const auto* copy = live->Find(id);
    for (uint8_t t = 0; t < kNumTracks; ++t)
        if (tracks & (1u << t))
            SfzLoader::AssignPreset(pool_, t, copy->id, copy->revision);
    status_.id = id;
    status_.slot = live->Slot(id);
    status_.tracks = tracks;
    return PRESET_OK;
}

uint8_t PresetSession::Remove(const PresetOpMessage& m) {
    if (!(m.flags & PRESET_CONFIRM))
        return PRESET_CONFIRM_REQUIRED;
    const uint16_t users = SfzLoader::PresetUsers(m.id);
    if (!Stop(users))
        return PRESET_AUDIO_BUSY;
    uint16_t tracks = 0;
    const uint8_t error = SfzLoader::RemovePreset(pool_, m.id, m.revision, tracks);
    if (error != PRESET_OK)
        return error;
    status_.tracks = tracks;
    status_.id = 0;
    status_.slot = 0xFF;
    return PRESET_OK;
}

bool PresetSession::Edit(const PresetEditOpMessage& m, bool external_busy) {
    if (!IsValidPresetEditOp(m))
        return false;
    edit_ = PresetEditSyncMessage{};
    edit_.request_id = m.request_id;
    edit_.slot = m.slot;
    edit_reply_ = true;
    const auto* live = SfzLoader::WorkingPresets();
    uint8_t error = PRESET_OK;
    uint16_t tracks = 0;
    if (!live) {
        error = PRESET_NO_MEMORY;
    } else if (m.op == PRESET_EDIT_GET) {
        error = live->At(m.slot).id ? PRESET_OK : PRESET_EMPTY_SLOT;
    } else if (external_busy || SfzLoader::Busy()) {
        error = PRESET_BUSY;
    } else if (live->At(m.slot).id != m.id || live->At(m.slot).revision != m.revision) {
        error = live->At(m.slot).id ? PRESET_STALE : PRESET_EMPTY_SLOT;
    } else {
        switch (m.op) {
            case PRESET_EDIT_SET_REF:
                error = SfzLoader::SetPresetRef(
                    pool_, m.id, m.revision, m.index, FromWire(m.ref), tracks);
                break;
            case PRESET_EDIT_REMOVE_REF:
                error = SfzLoader::RemovePresetRef(pool_, m.id, m.revision, m.index, tracks);
                break;
            case PRESET_EDIT_SET_GLOBALS:
                error = SfzLoader::SetPresetGlobals(
                    pool_, m.id, m.revision, m.master_volume, m.transpose, m.effect_send, tracks);
                break;
            default:  // PRESET_EDIT_SET_TYPE
                error = SfzLoader::SetPresetType(
                    pool_,
                    m.id,
                    m.revision,
                    m.type == PRESET_TYPE_DRUM ? PresetType::Drum : PresetType::Melodic,
                    tracks);
                break;
        }
        // The Tracks playing it need their prepared keys, drum row view and
        // binding refreshed.
        if (error == PRESET_OK && tracks && boundary_.publish)
            boundary_.publish();
    }
    SfzLoader::ReadPreset(m.slot, edit_);
    edit_.request_id = m.request_id;
    edit_.slot = m.slot;
    edit_.error = error;
    return error == PRESET_OK;
}
}  // namespace WaveX::Storage
