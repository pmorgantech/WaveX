#include "pool_session.hpp"

#include <cstring>

namespace WaveX::Storage {
using namespace Protocol;
using namespace AudioEngine;
namespace {
uint16_t TracksPlaying(uint32_t id) {
    uint16_t tracks = 0;
    for (uint8_t t = 0; id && t < kNumTracks; ++t)
        if (SfzLoader::TrackInstrumentId(t) == id)
            tracks |= static_cast<uint16_t>(1u << t);
    return tracks;
}
}  // namespace
PoolSession::PoolSession(SampleMemMgr& memory, SamplePool& pool, Boundary boundary)
    : memory_(memory), pool_(pool), boundary_(boundary) {}

void PoolSession::Page(uint32_t request_id, uint8_t page, PoolPageMessage& out) {
    out = PoolPageMessage{};
    out.request_id = request_id;
    out.page = page;
    const auto* live = SfzLoader::WorkingInstruments();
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
        entry.tracks = TracksPlaying(record.id);
        entry.mode = record.sound.mode == InstrumentMode::Drum ? POOL_MODE_KIT : POOL_MODE_KEYS;
        for (const auto& osc: record.sound.osc)
            for (const auto& zone: osc.zones)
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
    const auto* live = SfzLoader::WorkingInstruments();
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
            return Assign(m);
        case POOL_UNASSIGN:
            return Unassign(m);
        case POOL_DUPLICATE:
            return Duplicate(m);
        case POOL_MOVE:
            if (live->At(m.dest).id != m.dest_id)
                return POOL_STALE;
            if (!SfzLoader::MoveInstrument(pool_, m.id, m.revision, m.dest))
                return POOL_STALE;
            status_.slot = m.dest;
            return POOL_OK;
        case POOL_RENAME:
            return SfzLoader::RenameInstrument(m.id, m.revision, m.name) ? POOL_OK : POOL_STALE;
        case POOL_REMOVE:
            return Remove(m);
        default: {  // POOL_NEW
            if (m.dest == POOL_FIRST_FREE ? live->Count() >= InstrumentPool::kCapacity
                                          : live->At(m.dest).id != 0)
                return m.dest == POOL_FIRST_FREE ? POOL_FULL : POOL_STALE;
            const auto mode =
                m.mode == POOL_MODE_KIT ? InstrumentMode::Drum : InstrumentMode::Keyboard;
            const uint8_t dest = m.dest == POOL_FIRST_FREE ? kNoInstrument : m.dest;
            status_.id = SfzLoader::CreateInstrument(pool_, m.name, mode, dest);
            if (!status_.id)
                return POOL_FULL;
            status_.slot = live->Slot(status_.id);
            return POOL_OK;
        }
    }
}

uint8_t PoolSession::Assign(const PoolOpMessage& m) {
    const uint32_t current = SfzLoader::TrackInstrumentId(m.track);
    if (current != m.dest_id)
        return POOL_STALE;
    if (current == m.id)
        return POOL_OK;  // already playing it
    if (current && !(m.flags & POOL_CONFIRM))
        return POOL_CONFIRM_REQUIRED;
    const auto tracks = static_cast<uint16_t>(1u << m.track);
    if (!Stop(tracks))
        return POOL_AUDIO_BUSY;
    if (!SfzLoader::AssignInstrument(pool_, m.track, m.id, m.revision))
        return POOL_STALE;
    status_.tracks = tracks;
    return POOL_OK;
}

uint8_t PoolSession::Unassign(const PoolOpMessage& m) {
    if (SfzLoader::TrackInstrumentId(m.track) != m.id)
        return POOL_STALE;
    const auto tracks = static_cast<uint16_t>(1u << m.track);
    if (!Stop(tracks))
        return POOL_AUDIO_BUSY;
    if (!SfzLoader::AssignInstrument(pool_, m.track, 0, 0))
        return POOL_STALE;
    status_.tracks = tracks;
    return POOL_OK;
}

// Into an occupied slot the copy replaces that sound, and the Tracks that
// played it play the copy: Tracks keep their slot numbers, as for a Bank
// Replace. The replaced sound's unshared samples are freed.
uint8_t PoolSession::Duplicate(const PoolOpMessage& m) {
    const auto* live = SfzLoader::WorkingInstruments();
    uint8_t dest = m.dest;
    if (dest == POOL_FIRST_FREE) {
        if (live->Count() >= InstrumentPool::kCapacity)
            return POOL_FULL;
        dest = kNoInstrument;
    } else {
        const auto& occupant = live->At(dest);
        if (occupant.id != m.dest_id)
            return POOL_STALE;
        if (occupant.id) {
            if (!(m.flags & POOL_CONFIRM))
                return POOL_CONFIRM_REQUIRED;
            const uint16_t tracks = TracksPlaying(occupant.id);
            if (!Stop(tracks))
                return POOL_AUDIO_BUSY;
            for (uint8_t t = 0; t < kNumTracks; ++t)
                if (tracks & (1u << t))
                    SfzLoader::AssignInstrument(pool_, t, 0, 0);
            SfzLoader::RemoveInstrument(pool_, memory_, occupant.id, occupant.revision);
            status_.tracks = tracks;
        }
    }
    status_.id = SfzLoader::DuplicateInstrument(pool_, m.id, m.revision, m.name, dest);
    if (!status_.id)
        return POOL_FULL;  // unreachable after the checks above
    status_.slot = live->Slot(status_.id);
    const auto* copy = live->Find(status_.id);
    for (uint8_t t = 0; t < kNumTracks; ++t)
        if (status_.tracks & (1u << t))
            SfzLoader::AssignInstrument(pool_, t, copy->id, copy->revision);
    return POOL_OK;
}

uint8_t PoolSession::Remove(const PoolOpMessage& m) {
    if (!(m.flags & POOL_CONFIRM))
        return POOL_CONFIRM_REQUIRED;
    const uint16_t tracks = TracksPlaying(m.id);
    if (!Stop(tracks))
        return POOL_AUDIO_BUSY;
    for (uint8_t t = 0; t < kNumTracks; ++t)
        if (tracks & (1u << t))
            SfzLoader::AssignInstrument(pool_, t, 0, 0);
    if (!SfzLoader::RemoveInstrument(pool_, memory_, m.id, m.revision))
        return POOL_STALE;
    status_.tracks = tracks;
    status_.id = 0;
    status_.slot = 0xFF;
    return POOL_OK;
}
}  // namespace WaveX::Storage
