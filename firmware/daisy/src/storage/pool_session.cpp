#include "pool_session.hpp"

#include <cstring>

namespace WaveX::Storage {
using namespace Protocol;
using namespace AudioEngine;
PoolSession::PoolSession(SampleMemMgr& memory, SamplePool& pool, Boundary boundary)
    : memory_(memory), pool_(pool), boundary_(boundary) {}

void PoolSession::Page(uint32_t request_id, uint8_t page, PoolPageMessage& out) {
    out = PoolPageMessage{};
    out.request_id = request_id;
    out.page = page;
    const auto* live = SfzLoader::WorkingVoices();
    if (!live || page >= POOL_PAGES)
        return;
    out.generation = SfzLoader::PoolGeneration();
    out.count = live->Count();
    for (uint8_t i = 0; i < POOL_PAGE_SLOTS; ++i) {
        const auto& record = live->At(static_cast<uint8_t>(page * POOL_PAGE_SLOTS + i));
        if (!record.id)
            continue;
        auto& entry = out.entries[i];
        entry.id = record.id;
        entry.revision = record.revision;
        entry.tracks = SfzLoader::VoiceUsers(record.id);
        entry.mode = record.sound.mode == VoiceMode::Drum ? POOL_MODE_KIT : POOL_MODE_KEYS;
        for (const auto& zone: record.sound.osc.zones)
            entry.zones = static_cast<uint8_t>(entry.zones + zone.in_use);
        Protocol::detail::CopyWireString(entry.name, sizeof(entry.name), record.sound.name);
    }
}

bool PoolSession::Request(const PoolOpMessage& request, bool external_busy) {
    if (!IsValidPoolOp(request))
        return false;
    if (request.request_id == status_.request_id && request.op == status_.op) {
        reply_ = true;  // a lost reply: answer again, never rerun
        return false;
    }
    status_ = PoolStatusMessage{};
    status_.request_id = request.request_id;
    status_.op = request.op;
    const bool ran = !external_busy && !SfzLoader::Busy();
    status_.error = ran ? Run(request) : static_cast<uint8_t>(POOL_BUSY);
    status_.generation = SfzLoader::PoolGeneration();
    reply_ = true;
    // Republish voice maps and Track bindings (slot numbers, names); this also
    // restores a Track stopped by a command that then failed.
    if (ran && status_.error != POOL_NO_MEMORY && boundary_.publish)
        boundary_.publish();
    return status_.error == POOL_OK;
}

bool PoolSession::Stop(uint16_t tracks) {
    if (!tracks)
        return true;
    if (boundary_.stop_tracks && boundary_.stop_tracks(tracks))
        return true;
    if (boundary_.publish)
        boundary_.publish();  // restore the stopped Tracks' voice maps
    return false;
}

uint8_t PoolSession::Run(const PoolOpMessage& m) {
    const auto* live = SfzLoader::WorkingVoices();
    if (!live)
        return POOL_NO_MEMORY;
    if (m.op != POOL_NEW) {
        const auto& source = live->At(m.slot);
        if (!source.id)
            return POOL_EMPTY_SLOT;
        if (source.id != m.id || source.revision != m.revision)
            return POOL_STALE;
        status_.id = m.id;
        status_.slot = m.slot;
    }
    switch (m.op) {
        case POOL_ASSIGN:
        case POOL_UNASSIGN:
            return POOL_STALE;  // retired: Tracks bind Presets (MSG_PRESET_OP)
        case POOL_DUPLICATE:
            return Duplicate(m);
        case POOL_MOVE:
            if (live->At(m.dest).id != m.dest_id)
                return POOL_STALE;
            if (!SfzLoader::MoveVoice(pool_, m.id, m.revision, m.dest))
                return POOL_STALE;
            status_.slot = m.dest;
            return POOL_OK;
        case POOL_RENAME:
            return SfzLoader::RenameVoice(m.id, m.revision, m.name) ? POOL_OK : POOL_STALE;
        case POOL_REMOVE:
            return Remove(m);
        default: {  // POOL_NEW
            if (m.dest == POOL_FIRST_FREE ? live->Count() >= VoicePool::kCapacity
                                          : live->At(m.dest).id != 0)
                return m.dest == POOL_FIRST_FREE ? POOL_FULL : POOL_STALE;
            const auto mode = m.mode == POOL_MODE_KIT ? VoiceMode::Drum : VoiceMode::Keyboard;
            const uint8_t dest = m.dest == POOL_FIRST_FREE ? kNoVoice : m.dest;
            status_.id = SfzLoader::CreateVoice(pool_, m.name, mode, dest);
            if (!status_.id)
                return POOL_FULL;
            status_.slot = live->Slot(status_.id);
            return POOL_OK;
        }
    }
}

// Into an occupied slot the copy replaces that sound, and the Presets that
// named it play the copy: their refs name the slot, as for a Bank Replace. The
// replaced sound's unshared samples are freed.
uint8_t PoolSession::Duplicate(const PoolOpMessage& m) {
    const auto* live = SfzLoader::WorkingVoices();
    uint8_t dest = m.dest;
    if (dest == POOL_FIRST_FREE) {
        if (live->Count() >= VoicePool::kCapacity)
            return POOL_FULL;
        dest = kNoVoice;
    } else {
        const auto& occupant = live->At(dest);
        if (occupant.id != m.dest_id)
            return POOL_STALE;
        if (occupant.id) {
            if (!(m.flags & POOL_CONFIRM))
                return POOL_CONFIRM_REQUIRED;
            const uint16_t tracks = SfzLoader::VoiceUsers(occupant.id);
            if (!Stop(tracks))
                return POOL_AUDIO_BUSY;
            SfzLoader::RemoveVoice(pool_, memory_, occupant.id, occupant.revision, true);
            status_.tracks = tracks;
        }
    }
    status_.id = SfzLoader::DuplicateVoice(pool_, m.id, m.revision, m.name, dest);
    if (!status_.id)
        return POOL_FULL;  // unreachable after the checks above
    status_.slot = live->Slot(status_.id);
    SfzLoader::TracksRebound(pool_, status_.tracks);
    return POOL_OK;
}

uint8_t PoolSession::Remove(const PoolOpMessage& m) {
    if (!(m.flags & POOL_CONFIRM))
        return POOL_CONFIRM_REQUIRED;
    // Presets that reference the Voice lose those refs (the UI asked first); the
    // Tracks playing them stop and fall silent unless another ref sounds.
    const uint16_t tracks = SfzLoader::VoiceUsers(m.id);
    if (!Stop(tracks))
        return POOL_AUDIO_BUSY;
    SfzLoader::ClearVoiceReferences(pool_, m.slot);
    if (!SfzLoader::RemoveVoice(pool_, memory_, m.id, m.revision))
        return POOL_STALE;
    status_.tracks = tracks;
    status_.id = 0;
    status_.slot = 0xFF;
    return POOL_OK;
}
}  // namespace WaveX::Storage
