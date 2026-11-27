#include "sfz_loader.hpp"

#include <strings.h>  // for strcasecmp

#include "comm/log_ring.h"
#include "comm/mcu_link.h"
#include "config/hardware_config.h"
#include "config/logging_config.h"
#include "ff.h"
#include "memory.h"
#include "memory_sections.h"
#include "sdram_layout.h"

#include "bss_static.hpp"
#include "kit_edit.hpp"
#include "rom_samples.hpp"
#include "sample_load_info.hpp"
#include "sfz_import.hpp"
#include "snapshot_mailbox.hpp"
#include "storage/card_space.hpp"
#include "storage/fatfs_wav_reader.hpp"
#include "storage/recording_save.hpp"
#include "storage/sample_file_job.hpp"
#include "voice_map.hpp"
#include "voice_sound_undo.hpp"
#include "wav/wav_header_parser.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>

namespace WaveX {
namespace AudioEngine {
namespace SfzLoader {
namespace {

using namespace WaveX::Protocol;

// One per plan entry (one per distinct sample file the import references).
// A file already in the Pool is a `hit`: nothing is allocated or read for
// it, the Track just takes a ref. Otherwise the entry is admitted to the
// Pool (`pool_id`), allocated (`handle`) and read, and only committed - made
// visible, pinned to the Track - when the whole import succeeds.
struct LoadedSample {
    wxsamp_t handle = {};
    ResidentSampleInfo resident = {};
    uint32_t data_offset = 0;
    uint16_t pool_id = 0;
    bool hit = false;       // already resident before this load
    bool admitted = false;  // a fresh Pool record this load must clean up on failure
    int8_t smpl_root = -1;  // the WAV's smpl unity note, read only when a zone asks
};

enum class Phase : uint8_t {
    Idle,
    OpenSfz,
    ParseLine,
    FinishParse,
    // The .wxv front half. One phase, not three: a Voice document is a
    // few KB read sequentially, so it is one pass rather than the SFZ path's
    // line-at-a-time walk. Main-loop context, comparable to PumpWavIO's
    // existing blocking read - the audio callback is untouched either way.
    ReadWxv,
    ProbeSample,
    AwaitVoiceStop,
    AllocateSample,
    OpenSample,
    ReadSample,
    Commit,
    PrepareSave,
    ProbeSaveSample,
    // VOICE_OP_FLAG_WITH_SAMPLES: rewrite the zones' paths relative to the
    // .wxv and pick which files to copy (one pass), then copy each in
    // io-buffer chunks, one file at a time, like ReadSample the other way.
    PlanSampleCopy,
    CopyOpen,
    CopyChunk,
    SaveCopy,
};

// Track metadata stays in CPU RAM even when SDRAM bring-up fails. Working
// sounds use a separate CPU-only SDRAM reservation, initialized after bring-up.
alignas(Tracks) static uint8_t s_bank_storage[sizeof(Tracks)] WAVEX_ENGINE_BACKGROUND_DATA;
// The working Voice Pool and each slot's sound undo point share one
// CPU-only SDRAM reservation; both scale with the Pool capacity, which would
// otherwise overflow internal SRAM.
// Per-Voice editor bookkeeping (Stage 7a): the Voice editors address a Voice slot,
// so the retained mutation outcomes (a repeated request id is answered from them,
// never run again) live here, in the same SDRAM reservation, keyed by slot.
// `id` is the Voice the entry belongs to; an entry for another Voice is reset on
// first touch (Editor()).
struct VoiceEditorState {
    uint32_t id = 0;
    uint32_t edit_completed = 0;    // zone/pad-map ops, oscillator, LFO, modulation, key map
    uint32_t action_completed = 0;  // MSG_VOICE_EDIT_OP
    uint32_t alloc_completed = 0;   // Sound-scope allocation
    uint32_t sound_completed = 0;   // pad sound
    uint8_t edit_error = 0, action_error = 0, alloc_error = 0, sound_error = 0;
    bool pcm_dirty = false;  // resident PCM edited and not yet saved
};
struct VoiceWorkspace {
    VoicePool pool;
    VoiceSoundUndo undo[VoicePool::kCapacity];
    VoiceEditorState editor[VoicePool::kCapacity];
};
#ifdef UNIT_TEST
alignas(32) static uint8_t s_voice_storage[sizeof(VoiceWorkspace)];
#endif
static_assert(sizeof(VoiceWorkspace) <= SdramLayout::kVoicePoolBytes,
              "working Voice Pool exceeds its SDRAM reservation");
// The Preset Pool has its own small CPU-only SDRAM reservation (never AXI SRAM).
struct PresetWorkspace {
    PresetPool pool;
};
#ifdef UNIT_TEST
alignas(32) static uint8_t s_preset_storage[sizeof(PresetWorkspace)];
#endif
static_assert(sizeof(PresetWorkspace) <= SdramLayout::kPresetPoolBytes,
              "working Preset Pool exceeds its SDRAM reservation");
static_assert(SdramLayout::kPresetPoolBase % alignof(PresetWorkspace) == 0,
              "working Preset Pool reservation must satisfy object alignment");
static_assert(SdramLayout::kVoicePoolBase % alignof(VoiceWorkspace) == 0,
              "working Voice Pool reservation must satisfy object alignment");
static Tracks* s_bank = nullptr;
static Tracks* s_project_bank = nullptr;
static SampleMetadataAuthority s_metadata_authority = SampleMetadataAuthority::AssetSidecar;
static bool s_in_project_step = false;
static bool s_project_samples_only = false;
// Pool-only loads create an unassigned sound and bind no Track: Project and
// Bank staging, and a live VOICE_OP_FLAG_POOL_SLOT import.
static bool s_project_pool_only = false;
static uint8_t s_project_slot = kNoVoice;  // Pool slot to create at; none = first free
static uint16_t s_project_loaded_tracks = 0;
static bool s_project_retains_voices = false;
static uint32_t s_last_import_id = 0;
static uint32_t s_snapshot_voice_id = 0;
static bool s_project_close_failed = false;
static bool s_project_failed = false;
static VoiceSoundUndo* s_sound_undo = nullptr;  // per Pool slot; null without SDRAM
static VoiceSoundUndo s_empty_undo;             // read-only empty binding query
static VoiceEditorState* s_editor = nullptr;    // per Pool slot; null without SDRAM
static VoiceEditorState s_dummy_editor;         // scratch for a missing Voice or a Project step
// The Voice at `slot` when `id` is the one there now (Stage 7a addressing), else null.
static VoicePool::Record* FindVoice(uint8_t slot, uint32_t id) {
    if (!s_bank->HasVoices() || !IsValidVoiceAddress(slot, id))
        return nullptr;
    auto& record = s_bank->Voices().At(slot);
    return record.id == id ? &record : nullptr;
}
// The retained editor state of the Voice at `slot`. A candidate Project bank
// never touches it (its slots are not the live Voices).
static VoiceEditorState& Editor(uint8_t slot) {
    if (!s_editor || s_in_project_step || slot >= VoicePool::kCapacity ||
        !s_bank->Voices().At(slot).id) {
        s_dummy_editor = VoiceEditorState{};
        return s_dummy_editor;
    }
    auto& entry = s_editor[slot];
    const uint32_t id = s_bank->Voices().At(slot).id;
    if (entry.id != id) {
        entry = VoiceEditorState{};
        entry.id = id;
    }
    return entry;
}
static VoiceSoundUndo& SoundUndo(uint8_t slot) {
    return s_sound_undo && slot < VoicePool::kCapacity && s_bank->Voices().At(slot).id
               ? s_sound_undo[slot]
               : s_empty_undo;
}
static void ApplyAllSoundUndo() {
    if (s_sound_undo)
        for (uint8_t slot = 0; slot < VoicePool::kCapacity; ++slot)
            s_sound_undo[slot].Apply();
}
static VoiceEditSyncMessage s_action_reply;
static bool s_action_pending = false;
static AllocationSyncMessage s_allocation_reply;
static bool s_allocation_pending = false;
static uint32_t s_track_allocation_revision[kNumTracks]{};   // reported +1 (never zero)
static uint32_t s_track_allocation_completed[kNumTracks]{};  // Track-scope override edits
static uint8_t s_track_allocation_error[kNumTracks]{};
static Allocation::Override s_allocation_undo[kNumTracks];
static bool s_allocation_dirty[kNumTracks]{};
#ifdef UNIT_TEST
static ModTableStorage s_test_mod_storage;
static ModTableStorage* s_mod_store = &s_test_mod_storage;
#else
static ModTableStorage* s_mod_store = nullptr;  // SDRAM, bound by the engine
#endif

static void InitModStorage() {
    if (!s_mod_store)
        return;
    for (auto& row: s_mod_store->mailboxes)
        for (auto& mailbox: row)
            mailbox.Init(ModTable{});
}

// Publishes every layer of one Track: layer i carries the mod slots of the Voice
// its Preset ref i names; layers past the Preset (or an empty ref) get the
// identity table. A Preset-less Track publishes its Voice, if any, on layer 0.
static void PublishTrackMods(uint8_t t) {
    if (!s_mod_store)
        return;
    const auto* preset = s_bank->BoundPreset(t);
    for (uint8_t layer = 0; layer < kMaxPresetRefs; ++layer) {
        ModTable slots{};
        const Voice* sound = nullptr;
        if (preset && layer < preset->preset.count) {
            const auto* record = s_bank->VoiceAtSlot(preset->preset.refs[layer].voice);
            sound = record ? &record->sound : nullptr;
        }
        if (sound)
            std::copy(sound->mod_slots, sound->mod_slots + kMaxModSlots, slots.begin());
        s_mod_store->mailboxes[t][layer].Publish(slots);
    }
}
// A Voice's mod slots changed (or a Track's binding did): republish every Track
// that plays the Voice - all its layers, each from its own ref's Voice, so a
// layer naming another Voice keeps that Voice's table - plus `track` itself.
static void PublishModSlots(uint8_t track) {
    if (s_in_project_step)
        return;
    const auto* bound = s_bank->Bound(track);
    const auto mask = bound ? s_bank->References(bound->id) : uint16_t(1u << track);
    for (uint8_t t = 0; t < kNumTracks; ++t)
        if ((mask | (1u << track)) & (1u << t))
            PublishTrackMods(t);
}
// The same for an edit that names a Voice slot: every Track whose Preset plays it
// (none for an unassigned Voice, which republishes nothing).
static void PublishVoiceMods(uint8_t voice_slot) {
    if (s_in_project_step)
        return;
    const auto* record = s_bank->VoiceAtSlot(voice_slot);
    const auto mask = record ? s_bank->References(record->id) : uint16_t{0};
    for (uint8_t t = 0; t < kNumTracks; ++t)
        if (mask & (1u << t))
            PublishTrackMods(t);
}
// The one resolver, over the Pool. Registered by the engine because the
// allocator that turns a handle into a pointer lives there; a
// default-constructed one resolves nothing, so an unregistered engine drops
// rather than crashes.
static SampleResolver s_loaded_resolver;
static LoadedSample s_loaded_samples[kMaxZones];

// One foreground writer; BankSnapshot borrows until its serialized job ends.
// No constructor may touch SDRAM before hardware initialization. Host tests
// substitute backing memory but use the same explicit construction lifecycle.
#ifdef UNIT_TEST
alignas(32) static uint8_t s_doc_bytes[SdramLayout::kVoiceDocumentBytes];
#endif
static Wxv::VoiceFile* s_doc = nullptr;
static_assert(sizeof(Wxv::VoiceFile) <= SdramLayout::kVoiceDocumentBytes,
              "WXV document exceeds its owned SDRAM reservation");
static_assert(SdramLayout::kVoiceDocumentBase % alignof(Wxv::VoiceFile) == 0,
              "WXV document reservation must satisfy object alignment");

// FatFs behind the WXCF container's read callback. Write is null: the loader
// only reads, and a null write is a clearer failure than a stub that lies.
static bool WxvReadCb(void* user, void* dest, size_t len) {
    auto* file = static_cast<FIL*>(user);
    UINT read = 0;
    if (f_read(file, dest, static_cast<UINT>(len), &read) != FR_OK)
        return false;
    return read == len;  // a short read is EOF, which the container expects
}

static bool WxvEofCb(void* user) {
    return f_eof(static_cast<FIL*>(user));
}

static VoiceOpMessage s_request;
static const Voice& RequestSound() {
    // A Project/Bank snapshot names its Voice by id; a Save names it by slot (the
    // id was checked when the request was accepted).
    const auto* record = s_snapshot_voice_id && s_bank->HasVoices()
                             ? s_bank->Voices().Find(s_snapshot_voice_id)
                             : s_bank->VoiceAtSlot(s_request.slot);
    return record ? record->sound : s_bank->VoiceSoundAt(kNumTracks);
}
static VoiceStatusMessage s_status;
// Terminal results outlive the storage job. The main loop retries queue
// admission; probes must not overwrite a completed load's reply.
static VoiceStatusMessage s_load_result;
static VoiceStatusMessage s_probe_result;
static bool s_load_result_pending = false;
static bool s_probe_result_pending = false;
static Phase s_phase = Phase::Idle;
static Sfz::Parser s_parser;
static WaveX::BssStatic<Sfz::MappedVoice> s_mapped_storage;
static Sfz::MappedVoice& s_mapped = s_mapped_storage.Get();
static Sfz::SamplePlan s_plan;
static Sfz::SampleProbe s_probes[kMaxZones];
static char s_line[Sfz::kMaxLine];
// The .sfz is split into lines here, not by f_gets, which ends a line only
// at '\n': a file saved with CR-only line endings read as one over-long
// line. Under one sector, so FatFs copies into it from the volume window
// and never DMAs into it.
static constexpr UINT kLineReadBytes = 256;
static char s_read_buf[kLineReadBytes];
static UINT s_read_pos = 0;
static UINT s_read_len = 0;
static bool s_read_cr = false;  // the last line ended at '\r': drop one '\n' next
static FIL s_file;
static bool s_file_open = false;
// The write end of a "Save with samples" copy, open beside s_file (the read
// end). Pinned beside s_file in wavex_sram_debug.lds: SDMMC DMA reaches it.
static FIL s_out_file;
static bool s_out_file_open = false;
static char s_out_path[Protocol::BROWSE_PATH_MAX]{};
// Per document zone: the zone whose
// sample this save copies. Zones sharing a sample share the first one's copy.
static bool s_copy_owner[kMaxZones]{};
static uint8_t s_copied = 0;
static bool s_project_snapshot = false;
static bool s_probe_begin = false;  // BeginProjectDocumentProbe is starting its job
static bool s_bank_snapshot = false;
static uint8_t s_snapshot_error = VOICE_ERROR_NONE;
static char s_snapshot_path[Protocol::BROWSE_PATH_MAX]{};
static uint32_t s_line_number = 0;
// #include nesting. The one FIL reads one file at a time: the including
// file is closed at its next line and reopened there once the include ends.
// A file that includes itself runs into the depth limit.
static constexpr uint8_t kMaxIncludeDepth = 4;
struct IncludeResume {
    FSIZE_t offset = 0;  // the line after the #include
    uint32_t line = 0;
    bool cr = false;  // that line ended at '\r': drop a leading '\n'
};
static IncludeResume s_include_resume[kMaxIncludeDepth];
static char s_include_paths[kMaxIncludeDepth][Sfz::kMaxPath];
static uint8_t s_include_depth = 0;
static uint8_t s_index = 0;
static uint8_t s_allocated = 0;
static uint32_t s_total_bytes = 0;
static uint32_t s_loaded_bytes = 0;
static uint32_t s_current_written = 0;
static uint8_t s_last_percent = 0xFF;

// Fallback search for a sample whose resolved path does not open
// (docs/features/sfz-import.md §6.1). Sfz::detail::ResolvePath is
// spec-correct - sample= relative to the .sfz, default_path= prepended - but
// real-world packs are routinely rearranged, moving the .sfz next to, or
// above, its own Samples/ folder.
static constexpr uint8_t kFallbackSearchDepth = 2;  // levels of subfolders below the .sfz's own
static constexpr uint8_t kMaxFallbackSubdirs = 12;  // per directory level
// Directory entries one main-loop pass reads, so a large tree is walked over
// many passes rather than stalling one. The load holds the storage admission
// throughout, so no other job changes the tree under the open directory.
static constexpr uint8_t kFallbackEntriesPerPass = 32;

// How the last hit moved its path: files under s_fallback_from (a directory
// of the missing path) were found under s_fallback_to, with the folders below
// it kept. The next missing sample under s_fallback_from tries that same move
// with one open before any walk, so a 32-sample voice walks the tree once,
// and soft/C4.wav and hard/C4.wav keep their own folders. Used only while
// s_fallback_to lies under the current .sfz's directory; empty is nothing
// cached.
static char s_fallback_from[Sfz::kMaxPath] = {};
static char s_fallback_to[Sfz::kMaxPath] = {};

// The walk in progress, depth first, resumable between passes. A file named
// like the missing one scores 1 plus the folder names its path shares with
// the missing path's, compared from the file up; the best score wins and the
// first found breaks a tie, so velocity layers in same-named files resolve
// to their own folders instead of collapsing onto the first hit.
struct FallbackSearch {
    bool active = false;
    bool dir_open = false;
    uint8_t index = 0;  // the s_index it resolves
    uint8_t level = 0;  // depth below the .sfz's directory of `dir`
    uint8_t want = 0;   // a score nothing can beat: stop there
    uint8_t best_score = 0;
    uint8_t count[kFallbackSearchDepth]{};   // subfolders listed per level
    uint8_t cursor[kFallbackSearchDepth]{};  // next of them to walk
    char missing[Sfz::kMaxPath]{};
    char root[Sfz::kMaxPath]{};  // the .sfz's directory
    char dir[Sfz::kMaxPath]{};   // the directory being read
    char best[Sfz::kMaxPath]{};
};
static FallbackSearch s_search;
static DIR s_search_dir;
// Subfolders of the directory read at each level, collected as it is read
// (kept out of the main-loop stack like fs_browse.cpp's listing).
static char s_fallback_subdirs[kFallbackSearchDepth][kMaxFallbackSubdirs][Sfz::kMaxPath];

const char* Basename(const char* path) {
    if (!path)
        return "";
    const char* slash = std::strrchr(path, '/');
    const char* backslash = std::strrchr(path, '\\');
    const char* last = (!slash || (backslash && backslash > slash)) ? backslash : slash;
    return last ? last + 1 : path;
}

void SendStatus(uint8_t state, uint8_t error = VOICE_ERROR_NONE) {
    s_status.state = state;
    s_status.error = error;
    if (s_request.request_id != 0) {
        const bool terminal = state == VOICE_STATUS_LOAD_COMPLETE ||
                              state == VOICE_STATUS_PROBE_COMPLETE || state == VOICE_STATUS_FAILED;
        if (terminal) {
            const bool load = s_status.op == VOICE_OP_SFZ_LOAD;
            auto& result = load ? s_load_result : s_probe_result;
            auto& pending = load ? s_load_result_pending : s_probe_result_pending;
            result = s_status;
            pending = true;
        } else {
            WaveX::Comm::LinkSend(MSG_VOICE_STATUS, &s_status, sizeof(s_status));
        }
    }
}

void CloseFile() {
    if (s_file_open) {
        if (f_close(&s_file) != FR_OK && s_in_project_step)
            s_project_close_failed = true;
        s_file_open = false;
    }
}

// Frees `sample_id` from the Pool: audio memory back to the arena, record
// gone. Callers guarantee no voice is reading it (a stopped Track, or a
// record this load admitted and never committed).
void FreeFromPool(SamplePool& pool, SampleMemMgr& memory, uint16_t sample_id) {
    SamplePool::Record* r = pool.Find(sample_id);
    if (!r || r->leases || r->retired || r->voice_owners.Any())
        return;
    memory.release(&r->payload.handle);
    pool.Remove(sample_id);
}

static_assert(kMaxZones == VOICE_KEY_ZONE_COUNT, "Key Map covers every Voice zone");
// Main-loop identity: every map mutation/replacement invalidates stale editors.
// The Voice's revision is the Voice Pool record's (the one the Pool view shows
// and Pool commands check): every editor-visible change advances it.
void BumpVoiceRevision(uint8_t slot) {
    if (s_in_project_step || slot >= VoicePool::kCapacity)
        return;
    if (auto* record = s_bank->VoiceAtSlot(slot))
        VoicePool::Changed(*record);
}
// The Voice a Track-addressed operation (load, New, Quick Voice) concerns: the
// Track's first Voice, which a Track-level edit bumps like a Voice edit.
void BumpKeyRevision(uint8_t track) {
    if (track >= kNumTracks)
        return;
    if (const auto* bound = s_bank->Bound(track))
        BumpVoiceRevision(s_bank->Voices().Slot(bound->id));
}
// A Voice edit that adds or widens zones must not push a Preset that references
// the Voice past kMaxPresetKeys flattened keys (the same check Preset edit and
// assign use). Checks every Preset in the pool, assigned or not, so a later
// assignment cannot be refused for an edit that was already accepted.
bool PresetsFitVoice(uint32_t voice_id) {
    if (!s_bank->HasPresets() || !voice_id)
        return true;
    const uint8_t slot = s_bank->Voices().Slot(voice_id);
    for (uint8_t i = 0; i < PresetPool::kCapacity; ++i) {
        const auto& record = s_bank->Presets().At(i);
        if (!record.id)
            continue;
        for (uint8_t r = 0; r < record.preset.count && r < kMaxPresetRefs; ++r)
            if (record.preset.refs[r].voice == slot) {
                if (FlattenedKeyCount(record.preset, s_bank->Voices()) > kMaxPresetKeys)
                    return false;
                break;
            }
    }
    return true;
}
// Derived Sample usage is rebuilt by the foreground owner. Slot bits retain
// unassigned sounds; Track bits describe routing only, never Sample lifetime.
// Walks each Voice's zones once and finds their Samples by id: the
// per-Sample scan of every Voice was Samples x slots x zones (up to
// 1024 x 128 x 32) on every load, commit and edit.
void RefreshOwnership(SamplePool& pool) {
    pool.ForEach([](SamplePool::Record& sample) {
        sample.voice_owners.Clear();
        sample.used_by = 0;
    });
    for (uint8_t slot = 0; slot < VoicePool::kCapacity; ++slot) {
        const auto& record = s_bank->Voices().At(slot);
        if (!record.id)
            continue;
        const uint16_t tracks = s_bank->References(record.id);
        KitEdit::ForEachSample(record.sound, [&](uint16_t sample_id) {
            if (SamplePool::Record* sample = pool.Find(sample_id)) {
                sample->voice_owners.Set(slot);
                sample->used_by |= tracks;
            }
        });
    }
}
void ReleaseTrack(SamplePool& pool, SampleMemMgr&, uint8_t track, uint16_t = 0) {
    s_bank->BindVoice(track, 0);
    RefreshOwnership(pool);
}

void CancelFallbackSearch();

// Undo everything this load admitted or allocated but did not commit.
void AbandonLoad(SamplePool* pool, SampleMemMgr* memory) {
    CancelFallbackSearch();
    for (uint8_t i = 0; i < s_plan.count && i < kMaxZones; ++i) {
        LoadedSample& ls = s_loaded_samples[i];
        if (ls.admitted && pool && memory) {
            if (ls.handle.len) {
                memory->release(&ls.handle);
            }
            pool->Remove(ls.pool_id);
        }
        ls = LoadedSample{};
    }
    s_allocated = 0;
}

// A live VOICE_OP_FLAG_POOL_SLOT load, outside any Project or Bank lease.
bool LivePoolOnly() {
    return s_project_pool_only && !s_project_bank;
}

void BeginAllocation() {
    s_allocated = 0;
    s_index = 0;
    s_phase = Phase::AllocateSample;
    SendStatus(VOICE_STATUS_LOAD_BEGIN);
}

void Fail(SamplePool* pool, SampleMemMgr* memory, uint8_t error) {
    if (s_in_project_step)
        s_project_failed = true;
    CloseFile();
    AbandonLoad(pool, memory);
    if (s_project_snapshot) {
        s_snapshot_error = error;
        s_project_snapshot = false;
        s_phase = Phase::Idle;
        return;
    }
    SendStatus(VOICE_STATUS_FAILED, error);
    s_phase = Phase::Idle;
}

uint32_t AvailableBytes(SamplePool& pool, SampleMemMgr& memory, uint8_t track) {
    wxsamp_stats_t stats{};
    memory.stats(&stats);
    uint64_t free_bytes = static_cast<uint64_t>(stats.large_free_bytes) + stats.small_free_bytes;
    // Replacements retain old Voices, so no owned PCM is reclaimed here.
    if (!s_project_samples_only)
        free_bytes += ReclaimableBytes(pool, track);
    if (free_bytes <= WAVEX_VOICE_LOAD_RESERVE_BYTES)
        return 0;
    free_bytes -= WAVEX_VOICE_LOAD_RESERVE_BYTES;
    return free_bytes > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(free_bytes);
}

enum class LineRead : uint8_t { Line, End, TooLong, Error };

// The next line of s_file into s_line, ended by '\n', '\r' or "\r\n". A
// NUL byte reads as a space, so it cannot cut the line short.
LineRead ReadLine() {
    size_t length = 0;
    bool any = false;
    for (;;) {
        if (s_read_pos == s_read_len) {
            UINT got = 0;
            if (f_read(&s_file, s_read_buf, kLineReadBytes, &got) != FR_OK)
                return LineRead::Error;
            s_read_pos = 0;
            s_read_len = got;
            if (got == 0) {
                s_line[length] = '\0';
                return any ? LineRead::Line : LineRead::End;
            }
        }
        const char c = s_read_buf[s_read_pos++];
        if (s_read_cr) {
            s_read_cr = false;
            if (c == '\n')
                continue;
        }
        if (c == '\n' || c == '\r') {
            s_read_cr = c == '\r';
            s_line[length] = '\0';
            return LineRead::Line;
        }
        any = true;
        if (length + 1 >= sizeof(s_line))
            return LineRead::TooLong;
        s_line[length++] = c == '\0' ? ' ' : c;
    }
}

// The file ReadLine is reading: the .sfz itself or the innermost include.
const char* ParsePath() {
    return s_include_depth ? s_include_paths[s_include_depth - 1] : s_request.path;
}

void RestartLineRead(uint32_t line, bool cr) {
    s_line_number = line;
    s_read_pos = s_read_len = 0;
    s_read_cr = cr;
}

// Suspends the file being read after its #include line and opens
// `include`, resolved against the root .sfz's folder as sample paths are.
bool EnterInclude(const char* include) {
    if (s_include_depth >= kMaxIncludeDepth) {
        WaveX::Log::PrintLine(
            "SFZ: #include nested deeper than %u at '%s'", (unsigned)kMaxIncludeDepth, include);
        return false;
    }
    char* child = s_include_paths[s_include_depth];
    if (!Sfz::detail::ResolvePath(s_request.path, nullptr, include, child, Sfz::kMaxPath)) {
        WaveX::Log::PrintLine("SFZ: #include path too long: '%s'", include);
        return false;
    }
    IncludeResume& resume = s_include_resume[s_include_depth];
    resume.offset = f_tell(&s_file) - (s_read_len - s_read_pos);
    resume.line = s_line_number;
    resume.cr = s_read_cr;
    CloseFile();
    if (f_open(&s_file, child, FA_READ) != FR_OK) {
        WaveX::Log::PrintLine("SFZ: #include file missing: '%s'", child);
        return false;
    }
    s_file_open = true;
    ++s_include_depth;
    RestartLineRead(0, false);
    return true;
}

// The include at the top of the stack ended: reopen its parent where it left off.
bool LeaveInclude() {
    CloseFile();
    --s_include_depth;
    const IncludeResume& resume = s_include_resume[s_include_depth];
    if (f_open(&s_file, ParsePath(), FA_READ) != FR_OK)
        return false;
    s_file_open = true;
    if (f_lseek(&s_file, resume.offset) != FR_OK)
        return false;
    RestartLineRead(resume.line, resume.cr);
    return true;
}

// Whether the largest sample still to allocate fits one free extent: the
// byte total can pass on a fragmented arena whose allocation would then
// fail after the Tracks were stopped. Slab-sized samples fall back to an
// extent, so they cannot fail this way.
bool LargestSampleFits(SampleMemMgr& memory) {
    uint32_t largest = 0;
    for (uint8_t i = 0; i < s_plan.count; ++i)
        if (s_probes[i].bytes > largest)
            largest = s_probes[i].bytes;
    if (largest <= 1024u)
        return true;
    wxsamp_stats_t stats{};
    memory.stats(&stats);
    return largest <= stats.largest_free_bytes;
}

// Pending: a fallback search is under way; probe the same entry next pass.
enum class ProbeResult : uint8_t { Ok, Missing, Invalid, Pending };

// The .sfz's own directory, the search root: same slash logic as
// Sfz::detail::ResolvePath, kept local rather than shared since that one is
// embedded inline there and this module already owns all FatFs access.
bool SfzDirectory(const char* sfz_path, char* out, size_t capacity) {
    const char* slash = std::strrchr(sfz_path, '/');
    const char* backslash = std::strrchr(sfz_path, '\\');
    if (!slash || (backslash && backslash > slash)) {
        slash = backslash;
    }
    if (!slash) {
        return false;
    }
    const size_t length = static_cast<size_t>(slash - sfz_path);
    return length > 0 && Sfz::detail::Copy(out, capacity, sfz_path, length);
}

// True when `dir` is `root` or lies below it.
bool WithinDirectory(const char* dir, const char* root) {
    size_t n = std::strlen(root);
    while (n > 0 && root[n - 1] == '/')
        --n;  // "0:/" and "0:" name the same root
    if (std::strncmp(dir, root, n) != 0)
        return false;
    return dir[n] == '\0' || dir[n] == '/';
}

void CloseSearchDir() {
    if (s_search.dir_open) {
        f_closedir(&s_search_dir);
        s_search.dir_open = false;
    }
}

void CancelFallbackSearch() {
    CloseSearchDir();
    s_search.active = false;
}

// Path components of `path` below `root`; 0 when it is not below it.
uint8_t ComponentsBelow(const char* path, const char* root) {
    if (!WithinDirectory(path, root))
        return 0;
    size_t n = std::strlen(root);
    while (n > 0 && root[n - 1] == '/')
        --n;
    uint8_t count = 0;
    for (const char* p = path + n; *p; ++p)
        if (*p == '/' && p[1] != '\0' && count < 0xFF)
            ++count;
    return count;
}

// Folder names that end both `dir` and the directory of `missing`, counted
// from the last one up, case-insensitive as FAT is.
uint8_t SharedTrailingDirs(const char* dir, const char* missing) {
    const char* m = Basename(missing);
    if (m == missing)
        return 0;
    --m;  // the separator before the file name
    const char* d = dir + std::strlen(dir);
    while (d > dir && d[-1] == '/')
        --d;
    uint8_t shared = 0;
    for (;;) {
        const char* ms = m;
        while (ms > missing && ms[-1] != '/')
            --ms;
        const char* ds = d;
        while (ds > dir && ds[-1] != '/')
            --ds;
        const size_t length = static_cast<size_t>(m - ms);
        if (length == 0 || length != static_cast<size_t>(d - ds) ||
            strncasecmp(ms, ds, length) != 0 || shared == 0xFE)
            return shared;
        ++shared;
        if (ms == missing || ds == dir)
            return shared;
        m = ms - 1;
        d = ds - 1;
    }
}

// `path` without its last `count` components.
bool DropComponents(char* path, uint8_t count) {
    while (count-- > 0) {
        char* slash = std::strrchr(path, '/');
        if (!slash)
            return false;
        *slash = '\0';
    }
    return path[0] != '\0';
}

// Records how `missing` moved to `found` (s_fallback_from/to).
void RememberMove(const char* missing, const char* found, uint8_t score) {
    if (!Sfz::detail::Copy(s_fallback_from, sizeof(s_fallback_from), missing) ||
        !Sfz::detail::Copy(s_fallback_to, sizeof(s_fallback_to), found) ||
        !DropComponents(s_fallback_from, score) || !DropComponents(s_fallback_to, score)) {
        s_fallback_from[0] = s_fallback_to[0] = '\0';
    }
}

// `missing` moved the way the last hit moved, when that applies here.
bool MovedPath(const char* missing, char* out, size_t capacity) {
    char root[Sfz::kMaxPath];
    if (s_fallback_from[0] == '\0' || !WithinDirectory(missing, s_fallback_from) ||
        !SfzDirectory(s_request.path, root, sizeof(root)) || !WithinDirectory(s_fallback_to, root))
        return false;
    // The cache survives across imports, hence the check above: a move
    // cached by another instrument would otherwise substitute its sample.
    return Sfz::detail::Copy(out, capacity, s_fallback_to) &&
           Sfz::detail::AppendPath(out, capacity, missing + std::strlen(s_fallback_from), false);
}

bool BeginFallbackSearch(const char* missing) {
    CancelFallbackSearch();
    auto& s = s_search;
    if (Basename(missing)[0] == '\0' || !SfzDirectory(s_request.path, s.root, sizeof(s.root)) ||
        !Sfz::detail::Copy(s.missing, sizeof(s.missing), missing) ||
        !Sfz::detail::Copy(s.dir, sizeof(s.dir), s.root) ||
        f_opendir(&s_search_dir, s.dir) != FR_OK)
        return false;
    const uint8_t below = ComponentsBelow(missing, s.root);
    s.want = below ? below : 0xFF;
    s.best_score = 0;
    s.level = 0;
    s.count[0] = s.cursor[0] = 0;
    s.index = s_index;
    s.dir_open = s.active = true;
    return true;
}

// Opens the next directory of the walk, depth first; false once it is over.
// A directory that does not open is walked as empty.
bool NextSearchDir() {
    auto& s = s_search;
    for (;;) {
        if (s.level < kFallbackSearchDepth && s.cursor[s.level] < s.count[s.level]) {
            const char* next = s_fallback_subdirs[s.level][s.cursor[s.level]++];
            ++s.level;
            if (s.level < kFallbackSearchDepth)
                s.count[s.level] = s.cursor[s.level] = 0;
            if (Sfz::detail::Copy(s.dir, sizeof(s.dir), next) &&
                f_opendir(&s_search_dir, s.dir) == FR_OK) {
                s.dir_open = true;
                return true;
            }
            continue;
        }
        if (s.level == 0)
            return false;
        --s.level;
    }
}

// One pass of the walk: at most kFallbackEntriesPerPass directory entries.
// True once the walk is over; s_search.best is then the hit, if any. Main-loop
// FatFs only - never call this from the audio callback.
bool StepFallbackSearch() {
    auto& s = s_search;
    const char* base = Basename(s.missing);
    FILINFO fno;
    for (uint8_t budget = kFallbackEntriesPerPass; budget > 0; --budget) {
        if (!s.dir_open) {
            if (!NextSearchDir())
                return true;
            continue;
        }
        if (f_readdir(&s_search_dir, &fno) != FR_OK || fno.fname[0] == '\0') {
            CloseSearchDir();
            continue;
        }
        const char* name = fno.fname;
        if (fno.fattrib & AM_DIR) {
            if (s.level < kFallbackSearchDepth && name[0] != '.') {
                uint8_t& n = s.count[s.level];
                char* sub = s_fallback_subdirs[s.level][n];
                if (n < kMaxFallbackSubdirs && Sfz::detail::Copy(sub, Sfz::kMaxPath, s.dir) &&
                    Sfz::detail::AppendPath(sub, Sfz::kMaxPath, name, true))
                    ++n;
            }
            continue;
        }
        if (strcasecmp(name, base) != 0)
            continue;
        const uint8_t score = static_cast<uint8_t>(1 + SharedTrailingDirs(s.dir, s.missing));
        if (score > s.best_score && Sfz::detail::Copy(s.best, sizeof(s.best), s.dir) &&
            Sfz::detail::AppendPath(s.best, sizeof(s.best), name, true)) {
            s.best_score = score;
            if (score >= s.want) {
                CloseSearchDir();
                return true;
            }
        }
    }
    return false;
}

// `path` (the plan entry's) now names `resolved`. Two entries resolving to
// one file usually means the fallback matched the wrong file: say so.
void ResolveFallback(char* path, const char* resolved) {
    WaveX::Log::PrintLine(
        "SFZ_PROBE: sample %u fallback resolved to '%s'", (unsigned)s_index, resolved);
    for (uint8_t j = 0; j < s_index && j < s_plan.count; ++j) {
        if (std::strcmp(s_mapped.sample_paths[s_plan.entries[j].path_zone], resolved) == 0) {
            WaveX::Log::PrintLine("SFZ_PROBE: samples %u and %u both resolve to '%s'",
                                  (unsigned)j,
                                  (unsigned)s_index,
                                  resolved);
            break;
        }
    }
    Sfz::detail::Copy(path, Sfz::kMaxPath, resolved);
}

// Both recall and save validate the card file, even when its PCM is already
// resident. Pool residency cannot make an otherwise unsupported file recallable.
bool ReadVoiceSampleInfo(uint16_t sample_id, ResidentSampleInfo& resident, uint32_t& data_offset) {
    WaveX::Wav::WavInfo wav_info;
    WaveX::Storage::FatFsWavReader reader(s_file);
    const auto parsed = WaveX::Wav::ParseWavHeader(reader, wav_info);
    SampleLoadMessage hint;
    hint.sample_id = sample_id;
    if (parsed != WaveX::Wav::ParseResult::Ok ||
        !BuildResidentSampleInfo(hint,
                                 wav_info,
                                 static_cast<uint32_t>(f_size(&s_file)),
                                 WAVEX_VOICE_MAX_RAM_SAMPLE_BYTES,
                                 resident))
        return false;
    data_offset = wav_info.data_offset;
    return true;
}

// Whether any zone playing plan sample `sample_id` takes its root from the WAV.
bool WantsSmplRoot(uint16_t sample_id) {
    for (uint8_t z = 0; z < s_mapped.zone_count && z < kMaxZones; ++z)
        if (s_mapped.root_from_sample[z] && s_mapped.voice.osc.zones[z].in_use &&
            s_mapped.voice.osc.zones[z].sample_id == sample_id)
            return true;
    return false;
}

ProbeResult ProbeCurrent(SamplePool& pool) {
    char* path = s_mapped.sample_paths[s_plan.entries[s_index].path_zone];
    ResidentSampleInfo resident;
    uint32_t data_offset = 0;
    int8_t smpl_root = -1;
    bool valid;
    if (WaveX::Audio::RomWaveforms::IsRomPath(path)) {
        // A ROM waveform is a flash table, never a card file (Stage 8b): the
        // path resolves from the table, and a spelling that names none is missing.
        if (WaveX::Audio::RomWaveforms::ParsePath(path) < 0) {
            WaveX::Log::PrintLine(
                "SFZ_PROBE: sample %u unknown ROM waveform: '%s'", (unsigned)s_index, path);
            return ProbeResult::Missing;
        }
        resident = RomSamples::ResidentOf();
        resident.sample_id = s_plan.entries[s_index].sample_id;
        valid = true;
    } else {
        // A walk left by another entry or request does not resolve this one.
        if (s_search.active &&
            (s_search.index != s_index || std::strcmp(s_search.missing, path) != 0))
            CancelFallbackSearch();
        FRESULT fr;
        if (s_search.active) {
            if (!StepFallbackSearch())
                return ProbeResult::Pending;
            CancelFallbackSearch();
            fr = s_search.best_score ? f_open(&s_file, s_search.best, FA_READ) : FR_NO_FILE;
            if (fr == FR_OK) {
                RememberMove(path, s_search.best, s_search.best_score);
                ResolveFallback(path, s_search.best);
            }
        } else {
            fr = f_open(&s_file, path, FA_READ);
            char candidate[Sfz::kMaxPath];
            if (fr != FR_OK && MovedPath(path, candidate, sizeof(candidate)) &&
                f_open(&s_file, candidate, FA_READ) == FR_OK) {
                fr = FR_OK;
                ResolveFallback(path, candidate);
            } else if (fr != FR_OK && BeginFallbackSearch(path)) {
                return ProbeResult::Pending;
            }
        }
        if (fr != FR_OK) {
            WaveX::Log::PrintLine(
                "SFZ_PROBE: sample %u missing (%d): '%s'", (unsigned)s_index, (int)fr, path);
            return ProbeResult::Missing;
        }
        s_file_open = true;
        valid = ReadVoiceSampleInfo(s_plan.entries[s_index].sample_id, resident, data_offset);
        if (valid && WantsSmplRoot(s_plan.entries[s_index].sample_id)) {
            // Seeks past the payload, so only paid for pitch_keycenter=sample.
            WaveX::Storage::FatFsWavReader reader(s_file);
            smpl_root = static_cast<int8_t>(WaveX::Wav::FindSmplUnityNote(reader));
            if (smpl_root < 0)
                WaveX::Log::PrintLine(
                    "SFZ_PROBE: sample %u has no smpl root; keeping the mapped one",
                    (unsigned)s_index);
        }
        CloseFile();
    }
    if (!valid) {
        WaveX::Log::PrintLine("SFZ_PROBE: sample %u unsupported: '%s'", (unsigned)s_index, path);
        return ProbeResult::Invalid;
    }
    LoadedSample& ls = s_loaded_samples[s_index];
    ls.resident = resident;
    ls.data_offset = data_offset;
    ls.smpl_root = smpl_root;
    // Already in the Pool (the user loaded it, or another import did): a
    // hit costs no memory and no SD read, and its bytes are not counted
    // against what this load needs.
    if (const SamplePool::Record* r = pool.FindByPath(path)) {
        if (s_in_project_step && (r->payload.meta.total_frames != resident.total_frames ||
                                  r->payload.sample_rate != resident.sample_rate ||
                                  r->payload.channels != resident.channels ||
                                  r->payload.bit_depth != resident.bit_depth))
            return ProbeResult::Invalid;
        ls.hit = true;
        ls.pool_id = r->sample_id;
        s_probes[s_index].bytes = 0;
        return ProbeResult::Ok;
    }
    s_probes[s_index].bytes = resident.data_size;
    s_total_bytes += resident.data_size;
    return ProbeResult::Ok;
}

UINT PickReadChunk(const FIL& file, uint32_t io_buffer_bytes) {
    const UINT limit = static_cast<UINT>(io_buffer_bytes);
    if (!file.obj.fs || file.obj.fs->csize == 0)
        return limit;
    static constexpr UINT kSectorBytes = 512;
    const UINT cluster_bytes = static_cast<UINT>(file.obj.fs->csize) * kSectorBytes;
    if (cluster_bytes == 0 || cluster_bytes > limit)
        return limit;
    return (limit / cluster_bytes) * cluster_bytes;
}

void FillCurrentStatus() {
    s_status.current_index = s_index;
    s_status.current_bytes = s_loaded_samples[s_index].resident.data_size;
    s_status.current_loaded_bytes = s_current_written;
    WaveX::Protocol::detail::CopyWireString(
        s_status.current_name,
        sizeof(s_status.current_name),
        Basename(s_mapped.sample_paths[s_plan.entries[s_index].path_zone]));
}

// Main-loop editor state. A read is disposable, a mutation result is retained
// per Voice (Editor()) so a dropped UART reply cannot turn a failed save into
// success. Track-addressed New is retained per Track, with the Voice it made.
static uint32_t s_new_completed[kNumTracks] = {};
static uint8_t s_new_error[kNumTracks] = {};
static uint8_t s_new_slot[kNumTracks] = {};
static uint32_t s_new_id[kNumTracks] = {};
static VoiceZoneSyncMessage s_zone_reply;
static bool s_zone_pending = false;
static VoicePadSoundSyncMessage s_sound_reply;
static bool s_sound_pending = false;
static VoiceModSyncMessage s_mod_reply;
static bool s_mod_pending = false;
static VoiceArpSyncMessage s_arp_reply;
static bool s_arp_pending = false;
static uint32_t s_arp_revision[kNumTracks]{};
static uint32_t s_arp_completed[kNumTracks]{};
static uint8_t s_arp_error[kNumTracks]{};
void BumpArpRevision(uint8_t track) {
    if (++s_arp_revision[track] == 0)
        ++s_arp_revision[track];
}
static VoiceLfoSyncMessage s_lfo_reply;
static bool s_lfo_pending = false;
static VoiceOscSyncMessage s_osc_reply;
static bool s_osc_pending = false;
static VoiceKeyMapSyncMessage s_key_reply;
static VoiceKeyMapOpMessage s_key_request;
static bool s_key_pending = false, s_key_assignment = false;
static TrackStateMessage s_track_reply;
static bool s_track_pending = false;

// A reply for a Voice the address no longer names (removed, replaced by another
// Voice, or never existed) answers `valid` = 0 with a non-zero revision.
constexpr uint32_t kNoVoiceRevision = 1;
void QueueZoneReply(uint32_t id,
                    uint8_t voice,
                    uint32_t voice_id,
                    uint8_t immediate_error = 0,
                    uint32_t completed = 0,
                    uint8_t completed_error = 0) {
    s_zone_reply = VoiceZoneSyncMessage{};
    s_zone_reply.request_id = id;
    s_zone_reply.voice = voice;
    s_zone_reply.voice_id = voice_id;
    s_zone_reply.revision = kNoVoiceRevision;
    s_zone_reply.busy = s_phase != Phase::Idle;
    if (const auto* record = FindVoice(voice, voice_id)) {
        const auto& ins = record->sound;
        const auto& editor = Editor(voice);
        s_zone_reply.completed_request_id = completed ? completed : editor.edit_completed;
        s_zone_reply.error = completed ? completed_error : editor.edit_error;
        s_zone_reply.loaded = ins.origin != VoiceOrigin::None;
        s_zone_reply.mode = static_cast<uint8_t>(ins.mode);
        s_zone_reply.tags = ins.tags;
        s_zone_reply.revision = record->revision;
        s_zone_reply.editable = KitEdit::Editable(ins);
        std::memcpy(s_zone_reply.name, ins.name, sizeof(ins.name));
        for (uint8_t i = 0; i < VOICE_PAD_COUNT; ++i) {
            const auto& z = ins.osc.zones[i];
            s_zone_reply.pads[i].sample_id = z.in_use ? z.sample_id : 0;
            s_zone_reply.pads[i].choke_group = z.choke_group;
            s_zone_reply.pads[i].note = static_cast<uint8_t>(VOICE_PAD_FIRST_NOTE + i);
        }
    } else if (completed) {
        s_zone_reply.completed_request_id = completed;
        s_zone_reply.error = completed_error;
    }
    if (immediate_error) {
        s_zone_reply.completed_request_id = id;
        s_zone_reply.error = immediate_error;
    }
    s_zone_pending = true;
}
void FillOscReply(const VoiceOscOpMessage& request,
                  VoiceOscSyncMessage& out,
                  uint8_t immediate_error = 0) {
    out = VoiceOscSyncMessage{};
    out.request_id = request.request_id;
    out.voice = request.voice;
    out.voice_id = request.voice_id;
    out.revision = kNoVoiceRevision;
    out.busy = s_phase != Phase::Idle;
    if (const auto* record = FindVoice(request.voice, request.voice_id)) {
        const auto& ins = record->sound;
        const auto& osc = ins.osc;
        const auto& editor = Editor(request.voice);
        out.valid = ins.origin != VoiceOrigin::None;
        out.revision = record->revision;
        out.completed_request_id = editor.edit_completed;
        out.error = editor.edit_error;
        out.playback = osc.playback;
        for (const auto& zone: osc.zones)
            if (zone.in_use)
                ++out.zones;
        out.value = {osc.level,
                     osc.coarse_tune,
                     osc.fine_tune,
                     osc.keytrack,
                     static_cast<uint8_t>(osc.mono)};
    }
    if (immediate_error) {
        out.completed_request_id = request.request_id;
        out.error = immediate_error;
    }
}
void FillArpReply(const VoiceArpOpMessage& request,
                  VoiceArpSyncMessage& out,
                  uint8_t immediate_error = 0) {
    out = {};
    out.request_id = request.request_id;
    out.track = request.track;
    if (request.track >= kNumTracks) {
        out.error = VOICE_ERROR_BAD_FILE;
        return;
    }
    const auto& track = s_bank->At(request.track);
    out.valid = 1;
    out.busy = Busy();
    out.revision = s_arp_revision[request.track];
    out.completed_request_id = s_arp_completed[request.track];
    out.error = s_arp_error[request.track];
    out.value = track.arp;
    if (immediate_error) {
        out.completed_request_id = request.request_id;
        out.error = immediate_error;
    }
}
void QueueArpReply(const VoiceArpOpMessage& request, uint8_t error = 0) {
    FillArpReply(request, s_arp_reply, error);
    s_arp_pending = true;
}
void FillLfoReply(const VoiceLfoOpMessage& request,
                  VoiceLfoSyncMessage& out,
                  uint8_t immediate_error = 0) {
    out = {};
    out.request_id = request.request_id;
    out.voice = request.voice;
    out.voice_id = request.voice_id;
    out.revision = kNoVoiceRevision;
    out.busy = Busy();
    if (const auto* record = FindVoice(request.voice, request.voice_id)) {
        const auto& ins = record->sound;
        const auto& editor = Editor(request.voice);
        out.valid = ins.origin != VoiceOrigin::None;
        out.revision = record->revision;
        out.completed_request_id = editor.edit_completed;
        out.error = editor.edit_error;
        for (uint8_t i = 0; i < VOICE_LFO_COUNT; ++i) {
            const auto& lfo = ins.lfo[i];
            out.values[i] = {lfo.wave,
                             lfo.sync_div,
                             lfo.retrigger,
                             lfo.pitch_follow,
                             lfo.rate_hz,
                             lfo.delay_s,
                             lfo.fade_s};
        }
    }
    if (immediate_error) {
        out.completed_request_id = request.request_id;
        out.error = immediate_error;
    }
}
void QueueLfoReply(const VoiceLfoOpMessage& request, uint8_t error = 0) {
    FillLfoReply(request, s_lfo_reply, error);
    s_lfo_pending = true;
}
void FillModReply(const VoiceModOpMessage& request,
                  VoiceModSyncMessage& out,
                  uint8_t immediate_error = 0) {
    out = VoiceModSyncMessage{};
    out.request_id = request.request_id;
    out.voice = request.voice;
    out.voice_id = request.voice_id;
    out.revision = kNoVoiceRevision;
    out.busy = Busy();
    if (const auto* record = FindVoice(request.voice, request.voice_id)) {
        const auto& ins = record->sound;
        const auto& editor = Editor(request.voice);
        out.valid = ins.origin != VoiceOrigin::None;
        out.revision = record->revision;
        out.completed_request_id = editor.edit_completed;
        out.error = editor.edit_error;
        for (uint8_t i = 0; i < VOICE_ENV_COUNT; ++i) {
            const auto& e = ins.env[i];
            out.envelopes[i] = {e.attack_s, e.decay_s, e.sustain, e.release_s};
        }
        for (uint8_t i = 0; i < VOICE_MOD_SLOT_COUNT; ++i) {
            const auto& slot = ins.mod_slots[i];
            out.slots[i] = {slot.source, slot.dest, slot.depth, slot.curve, slot.flags};
        }
    }
    if (immediate_error) {
        out.completed_request_id = request.request_id;
        out.error = immediate_error;
    }
}
void QueueModReply(const VoiceModOpMessage& request, uint8_t error = 0) {
    FillModReply(request, s_mod_reply, error);
    s_mod_pending = true;
}
void QueueOscReply(const VoiceOscOpMessage& request, uint8_t immediate_error = 0) {
    FillOscReply(request, s_osc_reply, immediate_error);
    s_osc_pending = true;
}
void QueueKeyReply(uint32_t id, uint8_t voice, uint32_t voice_id, uint8_t immediate_error = 0) {
    s_key_reply = VoiceKeyMapSyncMessage{};
    auto& out = s_key_reply;
    out.request_id = id;
    out.voice = voice;
    out.voice_id = voice_id;
    out.revision = kNoVoiceRevision;
    s_key_pending = true;
    if (const auto* record = FindVoice(voice, voice_id)) {
        const auto& ins = record->sound;
        const auto& editor = Editor(voice);
        out.revision = record->revision;
        out.completed_request_id = editor.edit_completed;
        out.error = editor.edit_error;
        out.loaded = ins.origin != VoiceOrigin::None;
        out.mode = static_cast<uint8_t>(ins.mode);
        out.busy = s_phase != Phase::Idle;
        Protocol::detail::CopyWireString(out.name, sizeof(out.name), ins.name);
        for (uint8_t i = 0; i < VOICE_KEY_ZONE_COUNT; ++i) {
            const auto& z = ins.osc.zones[i];
            out.zones[i] = {static_cast<uint16_t>(z.in_use ? z.sample_id : 0),
                            z.key_lo,
                            z.key_hi,
                            z.vel_lo,
                            z.vel_hi,
                            z.root_note};
        }
    }
    if (immediate_error) {
        out.completed_request_id = id;
        out.error = immediate_error;
    }
}
void FinishKey(uint8_t error = VOICE_ERROR_NONE) {
    auto& editor = Editor(s_key_request.voice);
    editor.edit_completed = s_key_request.request_id;
    editor.edit_error = error;
    s_key_assignment = false;
    s_phase = Phase::Idle;
    QueueKeyReply(s_key_request.request_id, s_key_request.voice, s_key_request.voice_id);
}
// Whether the running VoiceOp names a Voice (slot + id) rather than a Track.
bool VoiceAddressedOp(uint8_t op) {
    return op == VOICE_OP_SET_MOD_SLOT || op == VOICE_OP_SAVE || op == VOICE_OP_SET_NAME ||
           op == VOICE_OP_SET_PAD_SAMPLE || op == VOICE_OP_GET_PAD_MAP || op == VOICE_OP_SET_TAGS ||
           op == VOICE_OP_SET_MAP_MODE;
}
// `created_slot`/`created_id` name the Voice a Track-addressed New made.
void FinishEdit(uint8_t error = VOICE_ERROR_NONE,
                uint8_t created_slot = 0xFF,
                uint32_t created_id = 0) {
    if (s_project_snapshot) {
        s_snapshot_error = error;
        s_project_snapshot = false;
        s_phase = Phase::Idle;
        return;
    }
    s_phase = Phase::Idle;
    if (!VoiceAddressedOp(s_request.op)) {
        // New / New Keyboard: retained per Track, replying with the Voice it made.
        const uint8_t track = s_request.slot < kNumTracks ? s_request.slot : uint8_t{0};
        s_new_completed[track] = s_request.request_id;
        s_new_error[track] = error;
        s_new_slot[track] = created_slot;
        s_new_id[track] = created_id;
        QueueZoneReply(
            s_request.request_id, created_slot, created_id, 0, s_request.request_id, error);
        return;
    }
    auto& editor = Editor(s_request.slot);
    editor.edit_completed = s_request.request_id;
    editor.edit_error = error;
    QueueZoneReply(s_request.request_id, s_request.slot, s_request.voice_id);
}
bool SaveSamplePath(const void* context, uint16_t id, char* out, size_t size) {
    const auto* pool = static_cast<const SamplePool*>(context);
    const auto* record = pool->Find(id);
    if (!record || !record->payload.path[0])
        return false;
    Protocol::detail::CopyWireString(out, size, record->payload.path);
    return std::strlen(record->payload.path) < size;
}
struct WxvWriter {
    FIL* file;
    bool failed = false;
    FRESULT first_result = FR_OK;
    UINT requested = 0, written = 0;
};
bool WxvWriteCb(void* user, const void* source, size_t bytes) {
    // The codec writes sub-sector chunks. FatFs stages these through the
    // resident FIL sector buffer, never DMA from the codec's stack scratch.
    if (bytes >= 512)
        return false;
    auto& writer = *static_cast<WxvWriter*>(user);
    UINT written = 0;
    const auto result = f_write(writer.file, source, static_cast<UINT>(bytes), &written);
    if (result == FR_OK && written == bytes)
        return true;
    if (!writer.failed) {
        writer.failed = true;
        writer.first_result = result;
        writer.requested = static_cast<UINT>(bytes);
        writer.written = written;
    }
    return false;
}
// Materialize pathless dependencies before building any durable Voice reference.
static uint16_t s_resident_saving = 0;
static uint32_t s_resident_serial = 0;
uint8_t MaterializeResidentSamples(SamplePool& pool, SampleMemMgr& memory, bool& ready) {
    ready = false;
    if (s_resident_saving) {
        Storage::EditedSampleWriter().Pump();
        if (Storage::EditedSampleWriter().Busy())
            return VOICE_ERROR_NONE;
        const auto id = s_resident_saving;
        s_resident_saving = 0;
        if (Storage::EditedSampleWriter().Error() != REC_OK)
            return Storage::EditedSampleWriter().Error() == REC_EXISTS ? VOICE_ERROR_EXISTS
                                                                       : VOICE_ERROR_IO;
        if (!pool.BindPath(id, Storage::EditedSampleWriter().Path()))
            return VOICE_ERROR_BAD_FILE;
        return VOICE_ERROR_NONE;
    }
    const auto& ins = RequestSound();
    for (const auto& z: ins.osc.zones) {
        if (!z.in_use)
            continue;
        auto* record = pool.Find(z.sample_id);
        if (!record)
            return VOICE_ERROR_MISSING_SAMPLES;
        if (record->payload.path[0])
            continue;
        void* pcm = nullptr;
        if (!SampleIsPlayable(record->payload) || !memory.ptr(record->payload.handle, &pcm))
            return VOICE_ERROR_MISSING_SAMPLES;
        char name[FILE_NAME_MAX];
        if (!++s_resident_serial)
            ++s_resident_serial;
        std::snprintf(name,
                      sizeof(name),
                      "Edit %08lx %04x %08lx",
                      static_cast<unsigned long>(s_request.request_id),
                      z.sample_id,
                      static_cast<unsigned long>(s_resident_serial));
        if (!Storage::EditedSampleWriter().BeginSample(
                s_resident_serial, name, static_cast<const int16_t*>(pcm), record->payload.meta))
            return VOICE_ERROR_BAD_FILE;
        s_resident_saving = z.sample_id;
        return VOICE_ERROR_NONE;
    }
    ready = true;
    return VOICE_ERROR_NONE;
}
uint8_t PrepareSave(SamplePool& pool) {
    const auto& ins = RequestSound();
    if (ins.origin == VoiceOrigin::None ||
        (!s_project_snapshot && !IsValidVoiceName(s_request.path)))
        return VOICE_ERROR_BAD_FILE;
    WaveX::ReconstructInPlace(*s_doc);
    auto& doc = *s_doc;
    s_copied = 0;
    if (!VoiceMap::ToFile(ins, {&pool, SaveSamplePath}, doc))
        return VOICE_ERROR_MISSING_SAMPLES;
    if (!s_project_snapshot)
        Protocol::detail::CopyWireString(doc.name, sizeof(doc.name), s_request.path);
    else if (s_bank_snapshot && !doc.name[0])
        std::snprintf(doc.name, sizeof(doc.name), "Track %u", s_request.slot + 1);
    s_index = 0;
    s_phase = Phase::ProbeSaveSample;
    return VOICE_ERROR_NONE;
}

void ProbeSaveSample(SamplePool& pool) {
    const auto& doc = *s_doc;
    while (s_index < kMaxZones) {
        const auto& osc = doc.osc;
        const uint8_t zone = s_index++;
        if (zone >= osc.zone_count)
            continue;
        const char* path = osc.zones[zone].path;
        if (WaveX::Audio::RomWaveforms::IsRomPath(path)) {
            // ROM waveforms are saved by path, verbatim: there is no card file to check.
            if (WaveX::Audio::RomWaveforms::ParsePath(path) < 0) {
                WaveX::Log::PrintLine("WXV_SAVE: unknown ROM waveform: '%s'", path);
                FinishEdit(VOICE_ERROR_UNSUPPORTED_SAMPLE);
            }
            return;
        }
        const FRESULT opened = f_open(&s_file, path, FA_READ);
        if (opened != FR_OK) {
            FinishEdit(opened == FR_NO_FILE || opened == FR_NO_PATH ? VOICE_ERROR_MISSING_SAMPLES
                                                                    : VOICE_ERROR_IO);
            return;
        }
        s_file_open = true;
        ResidentSampleInfo resident;
        uint32_t data_offset = 0;
        bool valid = ReadVoiceSampleInfo(0, resident, data_offset);
        if (s_project_snapshot && valid) {
            const auto* live = pool.FindByPath(path);
            valid = live && live->payload.meta.total_frames == resident.total_frames &&
                    live->payload.sample_rate == resident.sample_rate &&
                    live->payload.channels == resident.channels &&
                    live->payload.bit_depth == resident.bit_depth;
        }
        const FRESULT closed = f_close(&s_file);
        s_file_open = false;
        if (closed != FR_OK) {
            FinishEdit(VOICE_ERROR_IO);
        } else if (!valid) {
            WaveX::Log::PrintLine("WXV_SAVE: unsupported sample: '%s'", path);
            FinishEdit(VOICE_ERROR_UNSUPPORTED_SAMPLE);
        }
        // One dependency per main-loop pass; never stop or release resident voices.
        return;
    }
    if (s_bank_snapshot)
        FinishEdit();
    else if (s_request.flags & VOICE_OP_FLAG_WITH_SAMPLES)
        s_phase = Phase::PlanSampleCopy;
    else
        s_phase = Phase::SaveCopy;
}

// --- Save with samples (track-and-patch-model.md §3.3) ----------------------
//
// The document already names every zone's sample by its card path (ToFile).
// Planning rewrites each path to `<name>/<file>`, relative to the .wxv, and
// marks which zones own a copy; copying then reads each owner's source from
// the Pool, so no second path table is kept. The folder is flat: a file name
// two different sources share gets the later one's Pool id as a suffix.

void CloseOutFile(bool discard) {
    if (!s_out_file_open)
        return;
    f_close(&s_out_file);
    s_out_file_open = false;
    if (discard)
        f_unlink(s_out_path);
}

uint8_t FailCopy(uint8_t error) {
    CloseFile();
    CloseOutFile(true);
    return error;
}

// Failure-only foreground diagnostics. Split paths so even snapshot temp names
// fit the log ring's 256-byte formatter, including the STORAGE prefix.
void LogSavePath(const char* stage, const char* path) {
    const size_t length = std::strlen(path);
    for (size_t offset = 0; offset < length && offset < Protocol::BROWSE_PATH_MAX + 16;
         offset += 128)
        WAVEX_LOGE(STORAGE,
                   "WXV_SAVE_PATH: req=%lu stage=%.24s offset=%u path=%.128s",
                   static_cast<unsigned long>(s_request.request_id),
                   stage,
                   static_cast<unsigned>(offset),
                   path + offset);
}
void LogSaveFailure(const char* stage, FRESULT result, const char* path) {
    WAVEX_LOGE(STORAGE,
               "WXV_SAVE_FAIL: req=%lu stage=%.24s fr=%u",
               static_cast<unsigned long>(s_request.request_id),
               stage,
               static_cast<unsigned>(result));
    LogSavePath(stage, path);
}
void LogRenameStat(const char* stage, const char* path) {
    FILINFO info{};
    const auto result = f_stat(path, &info);
    WAVEX_LOGE(STORAGE,
               "WXV_SAVE_STAT: req=%lu stage=%.24s fr=%u size=%lu",
               static_cast<unsigned long>(s_request.request_id),
               stage,
               static_cast<unsigned>(result),
               static_cast<unsigned long>(result == FR_OK ? info.fsize : 0));
    LogSavePath(stage, path);
}
void DiscardFailedSave(const char* path) {
    const auto result = f_unlink(path);
    WAVEX_LOGE(STORAGE,
               "WXV_SAVE_CLEANUP: req=%lu fr=%u",
               static_cast<unsigned long>(s_request.request_id),
               static_cast<unsigned>(result));
}
uint8_t MakeVoicesDirectory(bool planning) {
    const FRESULT root = f_mkdir("0:/wavex");
    if (root != FR_OK && root != FR_EXIST) {
        LogSaveFailure(planning ? "plan_root_mkdir" : "root_mkdir", root, "0:/wavex");
        return VOICE_ERROR_IO;
    }
    const FRESULT dir = f_mkdir("0:/wavex/voices");
    if (dir != FR_OK && dir != FR_EXIST)
        LogSaveFailure(planning ? "plan_voices_mkdir" : "voices_mkdir", dir, "0:/wavex/voices");
    return dir == FR_OK || dir == FR_EXIST ? VOICE_ERROR_NONE : VOICE_ERROR_IO;
}

// The engine zone a document zone came from, and so its Pool sample.
uint16_t DocZoneSample(const Voice& ins, uint8_t flat) {
    return ins.osc.zones[s_doc->osc.zones[flat].index].sample_id;
}

bool DocZoneLive(uint8_t flat) {
    return flat < s_doc->osc.zone_count;
}

char* DocZonePath(uint8_t flat) {
    return s_doc->osc.zones[flat].path;
}

// Whether a zone planned before `flat` already copies to `relative`.
bool RelativeTaken(uint8_t flat, const char* relative) {
    for (uint8_t other = 0; other < flat; ++other) {
        if (DocZoneLive(other) && strcasecmp(DocZonePath(other), relative) == 0)
            return true;
    }
    return false;
}

// FAT names are case-insensitive, and the Pool's paths may or may not carry
// the drive prefix the loader's own paths do.
bool SameCardPath(const char* a, const char* b) {
    if (a[0] == '0' && a[1] == ':')
        a += 2;
    if (b[0] == '0' && b[1] == ':')
        b += 2;
    return strcasecmp(a, b) == 0;
}

uint8_t PlanSampleCopy(const SamplePool& pool) {
    const auto& ins = RequestSound();
    const char* name = s_doc->name;
    // Refuse before copying megabytes into a folder a refused save would orphan.
    if (const uint8_t made = MakeVoicesDirectory(true); made != VOICE_ERROR_NONE)
        return made;
    char path[Protocol::BROWSE_PATH_MAX];
    std::snprintf(path, sizeof(path), "0:/wavex/voices/%s.wxv", name);
    FILINFO info{};
    const FRESULT found = f_stat(path, &info);
    if (found == FR_OK) {
        LogSaveFailure("plan_destination_stat", found, path);
        return VOICE_ERROR_EXISTS;
    }
    if (found != FR_NO_FILE) {
        LogSaveFailure("plan_destination_stat", found, path);
        return VOICE_ERROR_IO;
    }

    s_total_bytes = s_loaded_bytes = 0;
    s_copied = 0;
    uint32_t files = 0;
    for (uint8_t flat = 0; flat < kMaxZones; ++flat) {
        s_copy_owner[flat] = false;
        if (!DocZoneLive(flat))
            continue;
        const uint16_t sample = DocZoneSample(ins, flat);
        char* zone_path = DocZonePath(flat);
        // ROM waveforms are not copied: the document keeps the `rom:` path verbatim
        // and any load regenerates the sample from flash (Stage 8b).
        if (WaveX::Audio::RomWaveforms::IsRomPath(zone_path))
            continue;
        uint8_t earlier = 0;
        while (earlier < flat && !(DocZoneLive(earlier) && DocZoneSample(ins, earlier) == sample))
            ++earlier;
        if (earlier < flat) {  // already planned: share that copy's path
            Protocol::detail::CopyWireString(zone_path, Wxv::kPathBytes, DocZonePath(earlier));
            continue;
        }
        const char* base = Basename(zone_path);
        char relative[Protocol::BROWSE_PATH_MAX];
        int length = std::snprintf(relative, sizeof(relative), "%s/%s", name, base);
        if (length > 0 && RelativeTaken(flat, relative)) {
            const char* dot = std::strrchr(base, '.');
            const int stem =
                dot ? static_cast<int>(dot - base) : static_cast<int>(std::strlen(base));
            length = std::snprintf(relative,
                                   sizeof(relative),
                                   "%s/%.*s-%u%s",
                                   name,
                                   stem,
                                   base,
                                   static_cast<unsigned>(sample),
                                   dot ? dot : "");
            // Two sources must never be copied to one file.
            if (length > 0 && RelativeTaken(flat, relative))
                return VOICE_ERROR_BAD_FILE;
        }
        if (length <= 0 || static_cast<size_t>(length) >= sizeof(relative) ||
            std::snprintf(path, sizeof(path), "0:/wavex/voices/%s", relative) >=
                static_cast<int>(sizeof(path)))
            return VOICE_ERROR_BAD_FILE;
        const auto* record = pool.Find(sample);
        if (!record || !record->payload.path[0])
            return VOICE_ERROR_MISSING_SAMPLES;
        const auto source = f_stat(record->payload.path, &info);
        if (source != FR_OK) {
            LogSaveFailure("plan_sample_stat", source, record->payload.path);
            return VOICE_ERROR_MISSING_SAMPLES;
        }
        // A re-save of a Voice whose samples already sit in this folder
        // must not open its own source for writing.
        if (!SameCardPath(record->payload.path, path)) {
            s_copy_owner[flat] = true;
            s_total_bytes += static_cast<uint32_t>(info.fsize);
            ++files;
        }
        Protocol::detail::CopyWireString(zone_path, Wxv::kPathBytes, relative);
    }
    const auto space =
        Storage::CheckSaveSpace(s_total_bytes + Wxv::detail::TotalFileSize(*s_doc), files);
    if (space != Storage::SaveSpace::Ready)
        return space == Storage::SaveSpace::Full ? VOICE_ERROR_NO_SPACE : VOICE_ERROR_IO;
    std::snprintf(path, sizeof(path), "0:/wavex/voices/%s", name);
    const FRESULT folder = f_mkdir(path);
    if (folder != FR_OK && folder != FR_EXIST) {
        LogSaveFailure("plan_samples_mkdir", folder, path);
        return VOICE_ERROR_IO;
    }
    s_index = 0;
    s_phase = Phase::CopyOpen;
    return VOICE_ERROR_NONE;
}

uint8_t CopyOpen(const SamplePool& pool) {
    while (s_index < kMaxZones && !s_copy_owner[s_index])
        ++s_index;
    if (s_index >= kMaxZones) {
        s_phase = Phase::SaveCopy;
        return VOICE_ERROR_NONE;
    }
    const auto& ins = RequestSound();
    const auto* record = pool.Find(DocZoneSample(ins, s_index));
    if (!record)
        return VOICE_ERROR_MISSING_SAMPLES;
    const FRESULT opened = f_open(&s_file, record->payload.path, FA_READ);
    if (opened != FR_OK)
        return opened == FR_NO_FILE || opened == FR_NO_PATH ? VOICE_ERROR_MISSING_SAMPLES
                                                            : VOICE_ERROR_IO;
    s_file_open = true;
    // A leftover from an earlier failed save is overwritten, never appended to.
    std::snprintf(s_out_path, sizeof(s_out_path), "0:/wavex/voices/%s", DocZonePath(s_index));
    if (f_open(&s_out_file, s_out_path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
        return FailCopy(VOICE_ERROR_IO);
    s_out_file_open = true;
    s_phase = Phase::CopyChunk;
    return VOICE_ERROR_NONE;
}

// One chunk per main-loop pass: the Track keeps playing through a save.
uint8_t CopyChunk(uint8_t* io_buffer, uint32_t io_buffer_bytes) {
    UINT read = 0, written = 0;
    if (f_read(&s_file, io_buffer, PickReadChunk(s_file, io_buffer_bytes), &read) != FR_OK)
        return FailCopy(VOICE_ERROR_IO);
    if (read != 0) {
        if (f_write(&s_out_file, io_buffer, read, &written) != FR_OK)
            return FailCopy(VOICE_ERROR_IO);
        if (written != read)  // FatFs reports a full volume as a short write
            return FailCopy(VOICE_ERROR_NO_SPACE);
        s_loaded_bytes += written;
        return VOICE_ERROR_NONE;
    }
    CloseFile();
    const FRESULT closed = f_close(&s_out_file);
    s_out_file_open = false;
    if (closed != FR_OK) {
        f_unlink(s_out_path);
        return VOICE_ERROR_IO;
    }
    ++s_copied;
    ++s_index;
    s_phase = Phase::CopyOpen;
    return VOICE_ERROR_NONE;
}

uint8_t SaveCopy() {
    const auto& doc = *s_doc;
    const auto space = Storage::CheckSaveSpace(Wxv::detail::TotalFileSize(doc));
    if (space != Storage::SaveSpace::Ready)
        return space == Storage::SaveSpace::Full ? VOICE_ERROR_NO_SPACE : VOICE_ERROR_IO;
    char destination[Protocol::BROWSE_PATH_MAX], temporary[Protocol::BROWSE_PATH_MAX + 16];
    if (s_project_snapshot) {
        Protocol::detail::CopyWireString(destination, sizeof(destination), s_snapshot_path);
        std::snprintf(temporary, sizeof(temporary), "%s.tmp", destination);
    } else {
        if (const uint8_t made = MakeVoicesDirectory(false); made != VOICE_ERROR_NONE)
            return made;
        std::snprintf(destination, sizeof(destination), "0:/wavex/voices/%s.wxv", doc.name);
        // A per-request temp avoids truncating an earlier incomplete save.
        std::snprintf(temporary,
                      sizeof(temporary),
                      "0:/wavex/voices/.%s-%08lx.tmp",
                      doc.name,
                      static_cast<unsigned long>(s_request.request_id));
    }
    FILINFO info{};
    const FRESULT found = f_stat(destination, &info);
    if (found == FR_OK) {
        LogSaveFailure("destination_stat", found, destination);
        return VOICE_ERROR_EXISTS;
    }
    if (found != FR_NO_FILE) {
        LogSaveFailure("destination_stat", found, destination);
        return VOICE_ERROR_IO;
    }
    const auto opened = f_open(&s_file, temporary, FA_WRITE | FA_CREATE_NEW);
    if (opened != FR_OK) {
        LogSaveFailure("temp_open", opened, temporary);
        return VOICE_ERROR_IO;
    }
    s_file_open = true;
    WxvWriter writer{&s_file};
    const auto written = Wxv::Write({&writer, nullptr, WxvWriteCb, nullptr}, doc);
    // f_close flushes data and directory metadata; never rename an open FIL.
    const FRESULT closed = f_close(&s_file);
    s_file_open = false;
    if (written != Wxv::Result::Ok || closed != FR_OK) {
        if (written != Wxv::Result::Ok) {
            LogSaveFailure("write", writer.first_result, temporary);
            WAVEX_LOGE(STORAGE,
                       "WXV_SAVE_WRITE: req=%lu codec=%u failed=%u requested=%u written=%u",
                       static_cast<unsigned long>(s_request.request_id),
                       static_cast<unsigned>(written),
                       static_cast<unsigned>(writer.failed),
                       static_cast<unsigned>(writer.requested),
                       static_cast<unsigned>(writer.written));
        }
        if (closed != FR_OK)
            LogSaveFailure("close", closed, temporary);
        DiscardFailedSave(temporary);
        return VOICE_ERROR_IO;
    }
    const FRESULT renamed = f_rename(temporary, destination);
    if (renamed != FR_OK) {
        LogSaveFailure("rename", renamed, temporary);
        LogRenameStat("rename_temp", temporary);
        LogRenameStat("rename_destination", destination);
        DiscardFailedSave(temporary);
        return renamed == FR_EXIST ? VOICE_ERROR_EXISTS : VOICE_ERROR_IO;
    }
    if (!s_project_snapshot) {
        // The Voice was resolved by slot and id when the request was accepted and
        // nothing edits during a save (Busy), so it is still the one saved.
        if (auto* saved = s_bank->VoiceAtSlot(s_request.slot)) {
            Protocol::detail::CopyWireString(saved->sound.name, sizeof(Voice::name), doc.name);
            SoundUndo(s_request.slot).Apply();
            Editor(s_request.slot).pcm_dirty = false;
            BumpVoiceRevision(s_request.slot);
        }
        WaveX::Log::PrintLine("WXV_SAVE: wrote '%s' from Voice slot %u (%u samples copied)",
                              destination,
                              static_cast<unsigned>(s_request.slot),
                              static_cast<unsigned>(s_copied));
    }
    return VOICE_ERROR_NONE;
}

}  // namespace

void BindModStorage(ModTableStorage* storage) {
    s_mod_store = storage;
    InitModStorage();
}

void Reset(bool document_available) {
    // Reset runs with no outstanding storage borrower or audio publication.
    CancelFallbackSearch();
    s_doc = nullptr;
    if (document_available) {
#ifdef UNIT_TEST
        s_doc = new (s_doc_bytes) Wxv::VoiceFile();
#else
        s_doc = new (reinterpret_cast<void*>(SdramLayout::kVoiceDocumentBase)) Wxv::VoiceFile();
#endif
    }
    s_project_bank = nullptr;
    s_metadata_authority = SampleMetadataAuthority::AssetSidecar;
    s_in_project_step = false;
    s_project_samples_only = false;
    s_project_pool_only = false;
    s_project_slot = kNoVoice;
    s_last_import_id = s_snapshot_voice_id = 0;
    s_project_close_failed = false;
    s_project_snapshot = false;
    s_bank_snapshot = false;
    s_snapshot_error = VOICE_ERROR_NONE;
    CloseFile();
    CloseOutFile(true);
    s_zone_pending = false;
    s_load_result_pending = s_probe_result_pending = false;
    s_load_result = s_probe_result = VoiceStatusMessage{};
    s_sound_pending = false;
    s_track_pending = false;
    s_key_pending = s_key_assignment = false;
    s_osc_pending = false;
    s_mod_pending = false;
    s_arp_pending = false;
    s_lfo_pending = false;
    s_action_pending = s_allocation_pending = false;
    VoicePool* voices = nullptr;
    PresetPool* presets = nullptr;
    s_sound_undo = nullptr;
    s_editor = nullptr;
    if (document_available) {
#ifdef UNIT_TEST
        auto* workspace = new (s_voice_storage) VoiceWorkspace();
        auto* preset_workspace = new (s_preset_storage) PresetWorkspace();
#else
        auto* workspace =
            new (reinterpret_cast<void*>(SdramLayout::kVoicePoolBase)) VoiceWorkspace();
        auto* preset_workspace =
            new (reinterpret_cast<void*>(SdramLayout::kPresetPoolBase)) PresetWorkspace();
#endif
        voices = &workspace->pool;
        presets = &preset_workspace->pool;
        s_sound_undo = workspace->undo;
        s_editor = workspace->editor;
    }
    s_bank = new (s_bank_storage) Tracks(voices, presets);
    ApplyAllSoundUndo();
    s_empty_undo.Apply();
    for (uint8_t track = 0; track < kNumTracks; ++track) {
        s_allocation_dirty[track] = false;
        s_track_allocation_completed[track] = 0;
        s_track_allocation_error[track] = 0;
        BumpArpRevision(track);
        s_arp_completed[track] = 0;
        s_arp_error[track] = 0;
        s_new_completed[track] = 0;
        s_new_error[track] = 0;
        s_new_slot[track] = 0xFF;
        s_new_id[track] = 0;
    }
    InitModStorage();
    for (auto& ls: s_loaded_samples) {
        ls = LoadedSample{};
    }
    s_phase = Phase::Idle;
}

bool BeginVoiceSnapshot(uint32_t id, const char* destination) {
    if (!s_doc || Busy() || !destination || !s_bank->HasVoices() || !s_bank->Voices().Find(id))
        return false;
    constexpr char prefix[] = "0:/wavex/projects/";
    const size_t length = strnlen(destination, sizeof(s_snapshot_path));
    if (length == sizeof(s_snapshot_path) || length <= sizeof(prefix) ||
        std::strncmp(destination, prefix, sizeof(prefix) - 1) || std::strstr(destination, "..") ||
        std::strchr(destination, '\\'))
        return false;
    Protocol::detail::CopyWireString(s_snapshot_path, sizeof(s_snapshot_path), destination);
    s_request = VoiceOpMessage(0, 0, VOICE_OP_SAVE, "");
    s_snapshot_voice_id = id;
    s_snapshot_error = VOICE_ERROR_NONE;
    s_project_snapshot = true;
    s_bank_snapshot = false;
    s_phase = Phase::PrepareSave;
    return true;
}
bool BeginProjectSnapshot(uint8_t track, const char* destination) {
    return BeginVoiceSnapshot(TrackVoiceId(track), destination);
}
bool BeginBankSnapshotId(uint32_t id) {
    if (!s_doc || Busy() || !s_bank->HasVoices() || !s_bank->Voices().Find(id))
        return false;
    s_request = VoiceOpMessage(0, 0, VOICE_OP_SAVE, "");
    s_snapshot_voice_id = id;
    s_snapshot_error = VOICE_ERROR_NONE;
    s_project_snapshot = s_bank_snapshot = true;
    s_phase = Phase::PrepareSave;
    return true;
}
const Wxv::VoiceFile& BankSnapshot() {
    return *s_doc;
}

uint8_t ProjectSnapshotError() {
    return s_snapshot_error;
}

bool Begin(const VoiceOpMessage& request) {
    if (!s_doc)
        return false;
    if (!s_in_project_step) {
        s_project_pool_only = false;
        s_project_slot = kNoVoice;
    }
    if (!Busy()) {
        s_bank_snapshot = false;
        s_snapshot_voice_id = 0;
    }
    if (s_project_bank && !s_in_project_step)
        return false;
    // A probe or load is asked again, under its own request id, when the
    // frontend never saw its terminal reply (the link has no delivery
    // acknowledgement: a successful LinkSend only queued the frame). Answer
    // from the retained result instead of repeating the work; while the
    // request is still running its reply is coming, so say nothing.
    if ((request.op == VOICE_OP_SFZ_PROBE || request.op == VOICE_OP_SFZ_LOAD) &&
        request.request_id != 0) {
        if (s_phase != Phase::Idle && s_request.op == request.op &&
            s_request.request_id == request.request_id)
            return false;
        const bool load = request.op == VOICE_OP_SFZ_LOAD;
        const auto& retained = load ? s_load_result : s_probe_result;
        if (retained.request_id == request.request_id && retained.op == request.op) {
            (load ? s_load_result_pending : s_probe_result_pending) = true;
            return false;
        }
    }
    // Do not admit another load while its predecessor's terminal reply still
    // owns the retained slot. A cursor probe has its own disposable slot.
    if (request.op == VOICE_OP_SFZ_LOAD && s_load_result_pending) {
        if (WaveX::Comm::LinkSend(MSG_VOICE_STATUS, &s_load_result, sizeof(s_load_result)) < 0) {
            VoiceStatusMessage busy;
            busy.request_id = request.request_id;
            busy.slot = request.slot;
            busy.op = request.op;
            busy.state = VOICE_STATUS_FAILED;
            busy.error = VOICE_ERROR_BUSY;
            WaveX::Comm::LinkSend(MSG_VOICE_STATUS, &busy, sizeof(busy));
            return false;
        }
        s_load_result_pending = false;
    }
    if (request.op >= VOICE_OP_NEW && request.op <= VOICE_OP_SET_MAP_MODE) {
        // Protocol 24: SAVE, SET_NAME, SET_PAD_SAMPLE, GET_PAD_MAP, SET_TAGS and
        // SET_MAP_MODE name a Voice (slot + id + expected revision); NEW and
        // NEW_KEYBOARD still make a Voice for a Track.
        const bool voice_op = VoiceAddressedOp(request.op);
        const uint8_t echo_slot = voice_op ? request.slot : uint8_t{0xFF};
        const uint32_t echo_id = voice_op ? request.voice_id : 0;
        if (request.request_id == 0 ||
            (voice_op ? !IsValidVoiceAddress(request.slot, request.voice_id)
                      : request.slot >= kNumTracks)) {
            QueueZoneReply(request.request_id, echo_slot, echo_id, VOICE_ERROR_BAD_FILE);
            return false;
        }
        auto* record = voice_op ? FindVoice(request.slot, request.voice_id) : nullptr;
        if (request.op == VOICE_OP_GET_PAD_MAP) {
            QueueZoneReply(request.request_id,
                           echo_slot,
                           echo_id,
                           request.reserved ? VOICE_ERROR_BAD_FILE : 0);
            return true;
        }
        if (voice_op ? record && Editor(request.slot).edit_completed == request.request_id
                     : s_new_completed[request.slot] == request.request_id) {
            // duplicate mutation: replay its outcome, never its side effects
            if (voice_op)
                QueueZoneReply(request.request_id, echo_slot, echo_id);
            else
                QueueZoneReply(request.request_id,
                               s_new_slot[request.slot],
                               s_new_id[request.slot],
                               0,
                               request.request_id,
                               s_new_error[request.slot]);
            return false;
        }
        if (Busy()) {
            QueueZoneReply(request.request_id, echo_slot, echo_id, VOICE_ERROR_BUSY);
            return false;
        }
        s_request = request;
        if (voice_op && !record) {
            // The slot now holds another Voice, or none: a stale address.
            QueueZoneReply(request.request_id, echo_slot, echo_id, VOICE_ERROR_BAD_FILE);
            return false;
        }
        if ((request.op == VOICE_OP_NEW || request.op == VOICE_OP_NEW_KEYBOARD) &&
            s_bank->Voices().Count() == VoicePool::kCapacity) {
            FinishEdit(VOICE_ERROR_NO_MEMORY);
            return false;
        }
        // Never silently truncate an unterminated wire name.
        const bool named = request.op == VOICE_OP_NEW_KEYBOARD || request.op == VOICE_OP_NEW ||
                           request.op == VOICE_OP_SAVE || request.op == VOICE_OP_SET_NAME;
        const uint8_t flags = request.op == VOICE_OP_SAVE ? VOICE_OP_FLAG_WITH_SAMPLES : 0;
        // Every Voice-addressed mutation carries the revision the sender last saw.
        const bool stale = voice_op && request.op != VOICE_OP_GET_PAD_MAP &&
                           (!request.revision || request.revision != record->revision);
        if ((named && !IsValidVoiceName(request.path)) || (request.flags & ~flags) || stale ||
            (request.op == VOICE_OP_SET_PAD_SAMPLE &&
             (request.pad_index >= VOICE_PAD_COUNT || request.pad_choke > 15 || request.reserved ||
              !KitEdit::Editable(record->sound)))) {
            FinishEdit(VOICE_ERROR_BAD_FILE);
            return false;
        }
        if (request.op == VOICE_OP_SET_MAP_MODE &&
            (request.reserved > 1 || record->sound.origin == VoiceOrigin::None)) {
            FinishEdit(VOICE_ERROR_BAD_FILE);
            return false;
        }
        if (request.op == VOICE_OP_SET_TAGS) {
            auto& ins = record->sound;
            if (ins.origin == VoiceOrigin::None) {
                FinishEdit(VOICE_ERROR_BAD_FILE);
                return false;
            }
            ins.tags = request.tags;
            BumpVoiceRevision(request.slot);
            FinishEdit();
            return true;
        }
        if (request.op == VOICE_OP_SET_NAME) {
            auto& ins = record->sound;
            if (ins.origin == VoiceOrigin::None) {
                FinishEdit(VOICE_ERROR_BAD_FILE);
                return false;
            }
            Protocol::detail::CopyWireString(ins.name, sizeof(ins.name), request.path);
            BumpVoiceRevision(request.slot);
            FinishEdit();
            return true;
        }
        s_phase = request.op == VOICE_OP_SAVE ? Phase::PrepareSave : Phase::AwaitVoiceStop;
        return true;
    }

    if (s_phase != Phase::Idle) {
        // Selection probes are disposable. Replace an in-flight probe with
        // the newest cursor selection so fast browsing cannot leave the final
        // file stuck on a BUSY result. A load is never cancelled this way.
        if (s_request.op == VOICE_OP_SFZ_PROBE && request.op == VOICE_OP_SFZ_PROBE) {
            CloseFile();
            s_phase = Phase::Idle;
        } else {
            VoiceStatusMessage busy;
            busy.request_id = request.request_id;
            busy.slot = request.slot;
            busy.op = request.op;
            busy.state = VOICE_STATUS_FAILED;
            busy.error = VOICE_ERROR_BUSY;
            if (request.request_id != 0) {
                WaveX::Comm::LinkSend(MSG_VOICE_STATUS, &busy, sizeof(busy));
            }
            return false;
        }
    }
    // A Pool-slot load addresses a Pool slot, never a Track.
    const bool to_pool =
        request.op == VOICE_OP_SFZ_LOAD && request.flags == VOICE_OP_FLAG_POOL_SLOT;
    const auto refuse = [&request](uint8_t error) {
        s_request = request;
        s_status = VoiceStatusMessage{};
        s_status.request_id = request.request_id;
        s_status.slot = request.slot;
        s_status.op = request.op;
        SendStatus(VOICE_STATUS_FAILED, error);
        return false;
    };
    if ((!to_pool && (request.slot >= kNumTracks || request.flags)) || request.path[0] == '\0' ||
        (request.op != VOICE_OP_SFZ_PROBE && request.op != VOICE_OP_SFZ_LOAD) ||
        (to_pool && request.slot != POOL_FIRST_FREE && request.slot >= VoicePool::kCapacity))
        return refuse(VOICE_ERROR_BAD_FILE);
    if (to_pool && request.slot != POOL_FIRST_FREE && s_bank->Voices().At(request.slot).id)
        return refuse(VOICE_ERROR_EXISTS);
    if (request.op == VOICE_OP_SFZ_LOAD && !s_project_samples_only &&
        s_bank->Voices().Count() == VoicePool::kCapacity)
        return refuse(VOICE_ERROR_NO_MEMORY);
    s_request = request;
    if (to_pool) {
        s_project_pool_only = true;
        s_project_slot = request.slot == POOL_FIRST_FREE ? kNoVoice : request.slot;
        // Track-addressed bookkeeping below sees Track 0; ownership is rebuilt
        // from the Pool at commit and no Track is stopped, bound or published.
        s_request.slot = 0;
    }
    s_request.path[sizeof(s_request.path) - 1] = '\0';
    s_status = VoiceStatusMessage{};
    s_status.request_id = request.request_id;
    s_status.slot = request.slot;
    s_status.op = request.op;
    s_parser.Reset();
    s_mapped_storage.Reconstruct();
    WaveX::ReconstructInPlace(*s_doc);
    WaveX::ReconstructInPlace(s_plan);
    for (auto& probe: s_probes) {
        probe = Sfz::SampleProbe{};
    }
    for (auto& ls: s_loaded_samples) {
        ls = LoadedSample{};
    }
    s_line_number = 0;
    s_read_pos = s_read_len = 0;
    s_read_cr = false;
    s_include_depth = 0;
    s_index = 0;
    s_allocated = 0;
    s_total_bytes = 0;
    s_loaded_bytes = 0;
    s_current_written = 0;
    s_last_percent = 0xFF;
    // Both front halves end at ProbeSample with the same MappedVoice;
    // only the parse differs.
    s_phase = Phase::OpenSfz;
    SendStatus(VOICE_STATUS_PROBING);
    return true;
}

bool Busy() {
    return s_phase != Phase::Idle || (s_project_bank && !s_in_project_step);
}

// Tracks whose Preset plays the Voice at Voice Pool slot `slot` (none for an
// unassigned Voice).
static uint16_t TracksPlayingSlot(uint8_t slot) {
    const auto* record = s_bank->VoiceAtSlot(slot);
    return record ? s_bank->References(record->id) : uint16_t{0};
}
// A running edit that replaces a Voice's PCM names the Voice (key assignment, pad
// sample, map mode); a load or New names the Track it binds.
static bool VoiceEditRunning() {
    return s_key_assignment || s_request.op == VOICE_OP_SET_PAD_SAMPLE ||
           s_request.op == VOICE_OP_SET_MAP_MODE;
}

bool TrackLoading(uint8_t slot) {
    if (!Busy() || LivePoolOnly() || slot >= kNumTracks)
        return false;
    if (VoiceEditRunning())
        return (TracksPlayingSlot(s_request.slot) & (1u << slot)) != 0;
    return s_request.slot == slot &&
           (s_request.op == VOICE_OP_NEW_KEYBOARD || s_request.op == VOICE_OP_SFZ_LOAD ||
            s_request.op == VOICE_OP_NEW);
}

bool VoiceStopPending() {
    return s_phase == Phase::AwaitVoiceStop;
}

uint16_t VoiceStopMask() {
    if (s_phase != Phase::AwaitVoiceStop)
        return 0;
    return VoiceEditRunning() ? TracksPlayingSlot(s_request.slot) : LinkedTracks(s_request.slot);
}

void ConfirmVoicesStopped(SamplePool& pool, SampleMemMgr& memory) {
    if (s_project_bank && !s_in_project_step)
        return;
    if (s_phase != Phase::AwaitVoiceStop)
        return;

    if (s_key_assignment) {
        auto* voice = FindVoice(s_key_request.voice, s_key_request.voice_id);
        if (!voice) {
            FinishKey(VOICE_ERROR_BAD_FILE);
            return;
        }
        auto& ins = voice->sound;
        const auto& current = ins.osc.zones[s_key_request.zone];
        if (voice->revision != s_key_request.revision ||
            (current.in_use ? current.sample_id : 0) != s_key_request.expected_sample) {
            FinishKey(VOICE_ERROR_BAD_FILE);
            return;
        }
        const auto sample = s_key_request.value.sample_id;
        const auto* record = pool.Find(sample);
        if (sample && (!record || !SampleIsPlayable(record->payload))) {
            FinishKey(VOICE_ERROR_MISSING_SAMPLES);
            return;
        }
        auto& zone = ins.osc.zones[s_key_request.zone];
        const auto old = zone.in_use ? zone.sample_id : uint16_t{0};
        const Zone saved = zone;
        if (!sample)
            zone = Zone{};
        else {
            if (sample != old) {
                zone.start_frame = zone.end_frame = zone.loop_start = zone.loop_end = 0;
                zone.loop_mode = ZONE_LOOP_INHERIT;
            }
            zone.sample_id = sample;
            zone.in_use = true;
            if (s_key_request.op == KEY_MAP_ASSIGN_RANGE) {
                zone.key_lo = s_key_request.value.key_lo;
                zone.key_hi = s_key_request.value.key_hi;
                zone.vel_lo = s_key_request.value.vel_lo;
                zone.vel_hi = s_key_request.value.vel_hi;
                zone.root_note = s_key_request.value.root_note;
            }
            if (!PresetsFitVoice(voice->id)) {
                zone = saved;
                FinishKey(VOICE_ERROR_PRESET_TOO_MANY_KEYS);
                return;
            }
        }
        // Sample ownership is rebuilt from the Voice Pool: an unassigned Voice
        // owns its samples by slot just as a played one does.
        RefreshOwnership(pool);
        if (old && old != sample && !KitEdit::Uses(ins, old)) {
            const auto* unused = pool.Find(old);
            if (unused && !unused->pinned && !unused->used_by)
                FreeFromPool(pool, memory, old);
        }
        BumpVoiceRevision(s_key_request.voice);
        FinishKey();
        return;
    }
    if (s_request.op == VOICE_OP_NEW || s_request.op == VOICE_OP_NEW_KEYBOARD) {
        if (!s_bank->CanBindVoice(s_request.slot)) {
            FinishEdit(VOICE_ERROR_NO_MEMORY);  // no free Preset slot for the one-ref Preset
            return;
        }
        auto* created = s_bank->Voices().Create();
        if (!created) {
            FinishEdit(VOICE_ERROR_NO_MEMORY);
            return;
        }
        ReleaseTrack(pool, memory, s_request.slot);
        auto& ins = created->sound;
        ins.origin = VoiceOrigin::Built;
        ins.mode = s_request.op == VOICE_OP_NEW_KEYBOARD ? VoiceMode::Keyboard : VoiceMode::Drum;
        Protocol::detail::CopyWireString(ins.name, sizeof(ins.name), s_request.path);
        s_bank->BindVoice(s_request.slot, created->id);  // one-ref Preset named after the Voice
        PublishModSlots(s_request.slot);
        FinishEdit(VOICE_ERROR_NONE, s_bank->Voices().Slot(created->id), created->id);
        return;
    }
    if (s_request.op == VOICE_OP_SET_MAP_MODE) {
        auto* voice = FindVoice(s_request.slot, s_request.voice_id);
        if (!voice || s_request.revision != voice->revision) {
            FinishEdit(VOICE_ERROR_BAD_FILE);
            return;
        }
        auto& ins = voice->sound;
        const VoiceMode saved_mode = ins.mode;
        const auto saved_zones = ins.osc;  // remapped keys can widen a ref's match
        if (!KitEdit::SetMode(ins, s_request.reserved)) {
            FinishEdit(VOICE_ERROR_TOO_MANY_REGIONS);
            return;
        }
        if (!PresetsFitVoice(voice->id)) {
            ins.osc = saved_zones;
            ins.mode = saved_mode;
            FinishEdit(VOICE_ERROR_PRESET_TOO_MANY_KEYS);
            return;
        }
        BumpVoiceRevision(s_request.slot);
        FinishEdit();
        return;
    }
    if (s_request.op == VOICE_OP_SET_PAD_SAMPLE) {
        auto* voice = FindVoice(s_request.slot, s_request.voice_id);
        if (!voice || s_request.revision != voice->revision) {
            FinishEdit(VOICE_ERROR_BAD_FILE);
            return;
        }
        auto& ins = voice->sound;
        const auto sample = s_request.pad_sample_id;
        const auto* record = pool.Find(sample);
        if (sample && (!record || !SampleIsPlayable(record->payload))) {
            FinishEdit(VOICE_ERROR_MISSING_SAMPLES);
            return;
        }
        const auto old = ins.osc.zones[s_request.pad_index].sample_id;
        const Zone saved = ins.osc.zones[s_request.pad_index];
        KitEdit::Assign(ins, s_request.pad_index, sample, s_request.pad_choke);
        if (sample && !PresetsFitVoice(voice->id)) {
            ins.osc.zones[s_request.pad_index] = saved;
            FinishEdit(VOICE_ERROR_PRESET_TOO_MANY_KEYS);
            return;
        }
        BumpVoiceRevision(s_request.slot);
        RefreshOwnership(pool);
        if (old && old != sample && !KitEdit::Uses(ins, old)) {
            const auto* unused = pool.Find(old);
            if (unused && !unused->pinned && !unused->used_by)
                FreeFromPool(pool, memory, old);
        }
        FinishEdit();
        return;
    }

    // Only this Track's holdings are released; every other Track's refs, and
    // the user's pinned samples, are untouched (they may be this import's
    // hits). Mod slots survive: a load is not an edit of them.
    BeginAllocation();
}

Allocation::Override TrackAllocation(uint8_t track) {
    return track < kNumTracks ? s_bank->At(track).allocation : Allocation::Override{};
}
// The Track override's own revision (it is not part of any Voice).
static uint32_t TrackAllocationRevision(uint8_t track) {
    return s_track_allocation_revision[track] + 1;
}
AllocationSyncMessage ReadAllocationState(uint8_t scope,
                                          uint8_t track,
                                          uint8_t voice,
                                          uint32_t voice_id) {
    AllocationSyncMessage out;
    out.scope = scope;
    out.track = track;
    out.voice = voice;
    out.voice_id = voice_id;
    out.busy = Busy();
    out.revision = kNoVoiceRevision;
    if (scope == ALLOC_TRACK) {
        if (track >= kNumTracks)
            return out;
        const auto& t = s_bank->At(track);
        // The Track scope shows the Track's first Voice's policy beside the
        // override, for the inherited case.
        const auto& first = s_bank->VoiceSoundAt(track);
        out.loaded = first.origin != VoiceOrigin::None;
        out.valid = 1;
        out.revision = TrackAllocationRevision(track);
        out.completed_request_id = s_track_allocation_completed[track];
        out.error = s_track_allocation_error[track];
        out.dirty = s_allocation_dirty[track];
        out.inherited = t.allocation.inherit;
        out.sound = first.allocation;
        out.track_policy = t.allocation.policy;
        return out;
    }
    if (scope != ALLOC_SOUND)
        return out;
    if (const auto* record = FindVoice(voice, voice_id)) {
        const auto& editor = Editor(voice);
        out.loaded = record->sound.origin != VoiceOrigin::None;
        out.valid = out.loaded;
        out.revision = record->revision;
        out.completed_request_id = editor.alloc_completed;
        out.error = editor.alloc_error;
        out.dirty = SoundUndo(voice).Active();
        out.inherited = 1;
        out.sound = record->sound.allocation;
    }
    return out;
}
bool OnAllocationOp(const AllocationOpMessage& request) {
    s_allocation_reply =
        ReadAllocationState(request.scope, request.track, request.voice, request.voice_id);
    s_allocation_reply.request_id = request.request_id;
    s_allocation_pending = true;
    if (!IsValidAllocationOp(request)) {
        s_allocation_reply.completed_request_id = request.request_id;
        s_allocation_reply.error = VOICE_ERROR_BAD_FILE;
        return false;
    }
    const bool track_scope = request.scope == ALLOC_TRACK;
    const auto track = request.track, voice = request.voice;
    auto* record = track_scope ? nullptr : FindVoice(voice, request.voice_id);
    if (!track_scope && !record) {  // a stale address: nothing at that slot is edited
        if (request.op != ALLOC_GET) {
            s_allocation_reply.completed_request_id = request.request_id;
            s_allocation_reply.error = VOICE_ERROR_BAD_FILE;
        }
        return false;
    }
    uint32_t& completed =
        track_scope ? s_track_allocation_completed[track] : Editor(voice).alloc_completed;
    uint8_t& retained_error =
        track_scope ? s_track_allocation_error[track] : Editor(voice).alloc_error;
    if (request.op == ALLOC_GET || completed == request.request_id)
        return false;
    if (Busy()) {
        s_allocation_reply.completed_request_id = request.request_id;
        s_allocation_reply.error = VOICE_ERROR_BUSY;
        return false;
    }
    uint8_t error = VOICE_ERROR_NONE;
    bool changed = false;
    const uint32_t revision = track_scope ? TrackAllocationRevision(track) : record->revision;
    if (request.revision != revision || (!track_scope && record->sound.origin == VoiceOrigin::None))
        error = VOICE_ERROR_BAD_FILE;
    else if (!track_scope) {
        auto& ins = record->sound;
        if (request.op == ALLOC_APPLY)
            SoundUndo(voice).Apply();
        else if (request.op == ALLOC_REVERT) {
            changed = SoundUndo(voice).Revert(ins);
            if (changed)
                PublishVoiceMods(voice);
        } else if (ins.allocation != request.policy) {
            SoundUndo(voice).Capture(ins);
            ins.allocation = request.policy;
            changed = true;
        }
    } else {
        auto& t = s_bank->At(track);
        if (request.op == ALLOC_APPLY)
            s_allocation_dirty[track] = false;
        else if (request.op == ALLOC_REVERT) {
            if (s_allocation_dirty[track]) {
                t.allocation = s_allocation_undo[track];
                s_allocation_dirty[track] = false;
                changed = true;
            }
        } else {
            const Allocation::Override value{request.policy, request.inherit != 0};
            if (t.allocation != value) {
                if (!s_allocation_dirty[track])
                    s_allocation_undo[track] = t.allocation;
                s_allocation_dirty[track] = true;
                t.allocation = value;
                changed = true;
            }
        }
    }
    if (!error) {
        if (track_scope)
            ++s_track_allocation_revision[track];
        else
            BumpVoiceRevision(voice);
    }
    completed = request.request_id;
    retained_error = error;
    s_allocation_reply =
        ReadAllocationState(request.scope, request.track, request.voice, request.voice_id);
    s_allocation_reply.request_id = request.request_id;
    return changed;
}

VoiceEditSyncMessage ReadEditState(uint8_t voice, uint32_t voice_id) {
    VoiceEditSyncMessage out;
    out.voice = voice;
    out.voice_id = voice_id;
    out.busy = Busy();
    out.revision = kNoVoiceRevision;
    const auto* record = FindVoice(voice, voice_id);
    if (!record)
        return out;
    const auto& ins = record->sound;
    const auto& editor = Editor(voice);
    out.valid = ins.origin != VoiceOrigin::None;
    out.revision = record->revision;
    out.completed_request_id = editor.action_completed;
    out.error = editor.action_error;
    out.dirty = SoundUndo(voice).Active() || editor.pcm_dirty;
    out.filter_type = ins.filter.type;
    out.filter_topology = ins.filter.topology;
    out.filter_slope = ins.filter.slope;
    out.filter_drive = ins.filter.drive;
    out.sound = {ins.filter.cutoff_hz, ins.filter.resonance, ins.trim_gain, ins.trim_pan};
    return out;
}
bool OnEditOp(const VoiceEditOpMessage& request) {
    s_action_reply = ReadEditState(request.voice, request.voice_id);
    s_action_reply.request_id = request.request_id;
    s_action_pending = true;
    if (!IsValidVoiceEditOp(request)) {
        s_action_reply.completed_request_id = request.request_id;
        s_action_reply.error = VOICE_ERROR_BAD_FILE;
        return false;
    }
    auto* record = FindVoice(request.voice, request.voice_id);
    if (request.op == VOICE_EDIT_GET)
        return false;
    if (record && Editor(request.voice).action_completed == request.request_id)
        return false;
    if (Busy()) {
        s_action_reply.completed_request_id = request.request_id;
        s_action_reply.error = VOICE_ERROR_BUSY;
        return false;
    }
    if (!record) {  // a stale address: the slot holds another Voice, or none
        s_action_reply.completed_request_id = request.request_id;
        s_action_reply.error = VOICE_ERROR_BAD_FILE;
        return false;
    }
    const uint8_t slot = request.voice;
    auto& ins = record->sound;
    uint8_t error = VOICE_ERROR_NONE;
    bool changed = false;
    if (ins.origin == VoiceOrigin::None || request.revision != record->revision)
        error = VOICE_ERROR_BAD_FILE;
    else if (request.op == VOICE_EDIT_APPLY) {
        SoundUndo(slot).Apply();
    } else if (request.op == VOICE_EDIT_REVERT) {
        changed = SoundUndo(slot).Revert(ins);
        if (changed)
            PublishVoiceMods(slot);
    } else if (request.op == VOICE_EDIT_FILTER || request.op == VOICE_EDIT_FILTER_SETTINGS) {
        const bool settings = request.op == VOICE_EDIT_FILTER_SETTINGS;
        const uint8_t mode = settings ? request.filter_type : ins.filter.type;
        const uint8_t topology = settings ? request.filter_topology : ins.filter.topology;
        const uint8_t slope = settings ? request.filter_slope : ins.filter.slope;
        const float drive = settings ? request.filter_drive : ins.filter.drive;
        changed = ins.filter.type != mode || ins.filter.topology != topology ||
                  ins.filter.slope != slope || ins.filter.drive != drive ||
                  ins.filter.cutoff_hz != request.sound.cutoff_hz ||
                  ins.filter.resonance != request.sound.resonance;
        if (changed) {
            SoundUndo(slot).Capture(ins);
            ins.filter.type = mode;
            ins.filter.topology = topology;
            ins.filter.slope = slope;
            ins.filter.drive = drive;
            ins.filter.cutoff_hz = request.sound.cutoff_hz;
            ins.filter.resonance = request.sound.resonance;
        }
    } else {
        changed = ins.trim_gain != request.sound.gain || ins.trim_pan != request.sound.pan;
        if (changed) {
            SoundUndo(slot).Capture(ins);
            ins.trim_gain = request.sound.gain;
            ins.trim_pan = request.sound.pan;
        }
    }
    // Apply advances identity too: stale pre-Apply actions cannot consume the
    // next edit's undo point.
    if (!error)
        BumpVoiceRevision(slot);
    auto& editor = Editor(slot);
    editor.action_completed = request.request_id;
    editor.action_error = error;
    s_action_reply = ReadEditState(request.voice, request.voice_id);
    s_action_reply.request_id = request.request_id;
    return changed;
}

VoiceArpSyncMessage ReadArpState(uint8_t track) {
    VoiceArpOpMessage request;
    request.track = track;
    VoiceArpSyncMessage out;
    FillArpReply(request, out);
    return out;
}
bool OnArpOp(const VoiceArpOpMessage& request, bool external_busy) {
    if (!IsValidVoiceArpOp(request)) {
        QueueArpReply(request, VOICE_ERROR_BAD_FILE);
        return false;
    }
    if (request.op == VOICE_ARP_GET || s_arp_completed[request.track] == request.request_id) {
        QueueArpReply(request);
        s_arp_reply.busy = Busy() || external_busy;
        return false;
    }
    if (Busy() || external_busy) {
        s_arp_completed[request.track] = request.request_id;
        s_arp_error[request.track] = VOICE_ERROR_BUSY;
        QueueArpReply(request);
        s_arp_reply.busy = 1;
        return false;
    }
    auto& track = s_bank->At(request.track);
    uint8_t error = VOICE_ERROR_NONE;
    if (request.revision != s_arp_revision[request.track])
        error = VOICE_ERROR_BAD_FILE;
    else {
        track.arp = request.value;
    }
    s_arp_completed[request.track] = request.request_id;
    s_arp_error[request.track] = error;
    if (!error)
        BumpArpRevision(request.track);
    QueueArpReply(request);
    return error == VOICE_ERROR_NONE;
}
VoiceLfoSyncMessage ReadLfoState(uint8_t voice, uint32_t voice_id) {
    VoiceLfoOpMessage request;
    request.voice = voice;
    request.voice_id = voice_id;
    VoiceLfoSyncMessage out;
    FillLfoReply(request, out);
    return out;
}
// The shared prologue of the oscillator, LFO and modulation edits: replays a
// retained outcome, refuses while busy or for a stale address, and returns the
// Voice to edit (null when the reply has already been queued).
template <class Request, class Queue>
static VoicePool::Record* BeginSoundEdit(const Request& request, uint8_t get_op, Queue&& queue) {
    auto* record = FindVoice(request.voice, request.voice_id);
    if (request.op == get_op ||
        (record && Editor(request.voice).edit_completed == request.request_id)) {
        queue(request, uint8_t{0});
        return nullptr;
    }
    if (Busy()) {
        queue(request, VOICE_ERROR_BUSY);
        return nullptr;
    }
    if (!record) {
        queue(request, VOICE_ERROR_BAD_FILE);
        return nullptr;
    }
    return record;
}
bool OnLfoOp(const VoiceLfoOpMessage& request) {
    if (!IsValidVoiceLfoOp(request)) {
        QueueLfoReply(request, VOICE_ERROR_BAD_FILE);
        return false;
    }
    auto* record = BeginSoundEdit(
        request, VOICE_LFO_GET, [](const auto& r, uint8_t error) { QueueLfoReply(r, error); });
    if (!record)
        return false;
    auto& ins = record->sound;
    uint8_t error = VOICE_ERROR_NONE;
    if (ins.origin == VoiceOrigin::None || request.revision != record->revision)
        error = VOICE_ERROR_BAD_FILE;
    else {
        SoundUndo(request.voice).Capture(ins);
        const auto& v = request.value;
        ins.lfo[request.index] = {
            v.wave, v.rate_hz, v.sync_div, v.delay_s, v.fade_s, v.retrigger, v.pitch_follow};
    }
    auto& editor = Editor(request.voice);
    editor.edit_completed = request.request_id;
    editor.edit_error = error;
    if (!error)
        BumpVoiceRevision(request.voice);
    QueueLfoReply(request);
    return error == VOICE_ERROR_NONE;
}
VoiceModSyncMessage ReadModState(uint8_t voice, uint32_t voice_id) {
    VoiceModOpMessage request;
    request.voice = voice;
    request.voice_id = voice_id;
    VoiceModSyncMessage out;
    FillModReply(request, out);
    return out;
}
bool OnModOp(const VoiceModOpMessage& request) {
    if (!IsValidVoiceModOp(request)) {
        QueueModReply(request, VOICE_ERROR_BAD_FILE);
        return false;
    }
    auto* record = BeginSoundEdit(
        request, VOICE_MOD_GET, [](const auto& r, uint8_t error) { QueueModReply(r, error); });
    if (!record)
        return false;
    auto& ins = record->sound;
    uint8_t error = VOICE_ERROR_NONE;
    if (ins.origin == VoiceOrigin::None || request.revision != record->revision)
        error = VOICE_ERROR_BAD_FILE;
    else if (request.op == VOICE_MOD_SET_ENV) {
        SoundUndo(request.voice).Capture(ins);
        const auto& e = request.envelope;
        ins.env[request.index] = {e.attack_s, e.decay_s, e.sustain, e.release_s};
    } else {
        SoundUndo(request.voice).Capture(ins);
        const auto& slot = request.slot;
        ins.mod_slots[request.index] = {
            slot.source, slot.destination, slot.depth, slot.curve, slot.flags};
        PublishVoiceMods(request.voice);
    }
    auto& editor = Editor(request.voice);
    editor.edit_completed = request.request_id;
    editor.edit_error = error;
    if (!error)
        BumpVoiceRevision(request.voice);
    QueueModReply(request);
    return error == VOICE_ERROR_NONE;
}
VoiceOscSyncMessage ReadOscState(uint8_t voice, uint32_t voice_id) {
    VoiceOscOpMessage request;
    request.voice = voice;
    request.voice_id = voice_id;
    VoiceOscSyncMessage out;
    FillOscReply(request, out);
    return out;
}
bool OnOscOp(const VoiceOscOpMessage& request) {
    if (!IsValidVoiceOscOp(request)) {
        QueueOscReply(request, VOICE_ERROR_BAD_FILE);
        return false;
    }
    auto* record = BeginSoundEdit(
        request, VOICE_OSC_GET, [](const auto& r, uint8_t error) { QueueOscReply(r, error); });
    if (!record)
        return false;
    auto& ins = record->sound;
    auto& osc = ins.osc;
    uint8_t error = VOICE_ERROR_NONE;
    if (ins.origin == VoiceOrigin::None || request.revision != record->revision) {
        error = VOICE_ERROR_BAD_FILE;
    } else if (request.op == VOICE_OSC_SET_PLAYBACK) {
        SoundUndo(request.voice).Capture(ins);
        osc.playback = request.playback;
    } else {
        SoundUndo(request.voice).Capture(ins);
        osc.level = request.value.level;
        osc.coarse_tune = request.value.coarse;
        osc.fine_tune = request.value.fine;
        osc.keytrack = request.value.keytrack;
        osc.mono = request.value.mono != 0;
    }
    auto& editor = Editor(request.voice);
    editor.edit_completed = request.request_id;
    editor.edit_error = error;
    if (!error)
        BumpVoiceRevision(request.voice);
    QueueOscReply(request);
    return error == VOICE_ERROR_NONE;
}

bool OnKeyMapOp(const VoiceKeyMapOpMessage& request) {
    if (!IsValidKeyMapOp(request)) {
        QueueKeyReply(request.request_id, request.voice, request.voice_id, VOICE_ERROR_BAD_FILE);
        return false;
    }
    auto* record = FindVoice(request.voice, request.voice_id);
    if (request.op == KEY_MAP_GET ||
        (record && Editor(request.voice).edit_completed == request.request_id)) {
        QueueKeyReply(request.request_id, request.voice, request.voice_id);
        return false;
    }
    if (Busy()) {
        QueueKeyReply(request.request_id, request.voice, request.voice_id, VOICE_ERROR_BUSY);
        return false;
    }
    if (!record) {  // a stale address: nothing at that slot is edited
        QueueKeyReply(request.request_id, request.voice, request.voice_id, VOICE_ERROR_BAD_FILE);
        return false;
    }
    s_key_request = request;
    auto& ins = record->sound;
    auto& z = ins.osc.zones[request.zone];
    const auto sample = z.in_use ? z.sample_id : uint16_t{0};
    if (ins.origin == VoiceOrigin::None || ins.mode != VoiceMode::Keyboard ||
        request.revision != record->revision || sample != request.expected_sample) {
        FinishKey(VOICE_ERROR_BAD_FILE);
        return false;
    }
    if (request.op == KEY_MAP_ASSIGN || request.op == KEY_MAP_ASSIGN_RANGE) {
        s_key_assignment = true;
        s_request = VoiceOpMessage(request.request_id, request.voice, 0, "");
        s_request.voice_id = request.voice_id;
        s_phase = Phase::AwaitVoiceStop;
        QueueKeyReply(request.request_id, request.voice, request.voice_id);
        return false;
    }
    const Zone saved = z;
    z.key_lo = request.value.key_lo;
    z.key_hi = request.value.key_hi;
    z.vel_lo = request.value.vel_lo;
    z.vel_hi = request.value.vel_hi;
    z.root_note = request.value.root_note;
    if (!PresetsFitVoice(record->id)) {
        z = saved;
        FinishKey(VOICE_ERROR_PRESET_TOO_MANY_KEYS);
        return false;
    }
    BumpVoiceRevision(request.voice);
    FinishKey();
    return true;
}
bool OnPadSoundOp(const VoicePadSoundOpMessage& request) {
    s_sound_reply = VoicePadSoundSyncMessage{};
    auto& reply = s_sound_reply;
    reply.request_id = request.request_id;
    reply.voice = request.voice;
    reply.voice_id = request.voice_id;
    reply.pad = request.pad;
    reply.revision = kNoVoiceRevision;
    reply.busy = Busy();
    s_sound_pending = true;
    if (!IsValidVoiceAddress(request.voice, request.voice_id) || request.pad >= VOICE_PAD_COUNT ||
        !request.request_id) {
        reply.completed_request_id = request.request_id;
        reply.error = VOICE_ERROR_BAD_FILE;
        return false;
    }
    auto* record = FindVoice(request.voice, request.voice_id);
    if (!record) {  // a stale address: reads answer `valid` = 0, mutations are refused
        if (request.op != PAD_SOUND_GET) {
            reply.completed_request_id = request.request_id;
            reply.error = VOICE_ERROR_BAD_FILE;
        }
        return false;
    }
    auto& editor = Editor(request.voice);
    bool changed = false;
    if (request.op != PAD_SOUND_GET && editor.sound_completed != request.request_id) {
        uint8_t error = VOICE_ERROR_NONE;
        if (!IsValidPadSoundOp(request) || request.revision != record->revision)
            error = VOICE_ERROR_BAD_FILE;
        else if (Busy())
            error = VOICE_ERROR_BUSY;
        else if (!KitEdit::SetSound(record->sound, request))
            error = VOICE_ERROR_BAD_FILE;
        else
            changed = true;
        editor.sound_completed = request.request_id;
        editor.sound_error = error;
    }
    reply.completed_request_id = editor.sound_completed;
    reply.error = editor.sound_error;
    if (!IsValidPadSoundOp(request)) {
        reply.completed_request_id = request.request_id;
        reply.error = VOICE_ERROR_BAD_FILE;
    }
    if (changed)
        BumpVoiceRevision(request.voice);
    reply.revision = record->revision;
    KitEdit::ReadSound(record->sound, request.pad, reply);
    return changed;
}
void OnTrackStateRequest(const TrackStateRequest& request) {
    s_track_reply = TrackStateMessage{};
    auto& out = s_track_reply;
    out.request_id = request.request_id;
    out.track = request.track;
    s_track_pending = true;
    if (!request.request_id || request.track >= kNumTracks)
        return;
    const auto& track = s_bank->At(request.track);
    const auto& ins = s_bank->VoiceSoundAt(request.track);
    out.valid = 1;
    out.busy = Busy();
    out.loaded = ins.origin != VoiceOrigin::None;
    out.mode = static_cast<uint8_t>(ins.mode);
    out.midi_in = track.midi_in;
    out.poly_limit = track.poly_limit;
    out.priority = track.priority;
    out.program_change = track.program_change;
    out.sample_id = BoundSample(request.track);
    Protocol::detail::CopyWireString(out.name, sizeof(out.name), ins.name);
}
void PumpEditorReply() {
    if (s_load_result_pending &&
        WaveX::Comm::LinkSend(MSG_VOICE_STATUS, &s_load_result, sizeof(s_load_result)) >= 0)
        s_load_result_pending = false;
    if (s_probe_result_pending &&
        WaveX::Comm::LinkSend(MSG_VOICE_STATUS, &s_probe_result, sizeof(s_probe_result)) >= 0)
        s_probe_result_pending = false;
    if (s_allocation_pending &&
        WaveX::Comm::LinkSend(MSG_ALLOC_SYNC, &s_allocation_reply, sizeof(s_allocation_reply)) >= 0)
        s_allocation_pending = false;
    if (s_action_pending &&
        WaveX::Comm::LinkSend(MSG_VOICE_EDIT_SYNC, &s_action_reply, sizeof(s_action_reply)) >= 0)
        s_action_pending = false;
    if (s_arp_pending &&
        WaveX::Comm::LinkSend(MSG_VOICE_ARP_SYNC, &s_arp_reply, sizeof(s_arp_reply)) >= 0)
        s_arp_pending = false;
    if (s_lfo_pending &&
        WaveX::Comm::LinkSend(MSG_VOICE_LFO_SYNC, &s_lfo_reply, sizeof(s_lfo_reply)) >= 0)
        s_lfo_pending = false;
    if (s_mod_pending &&
        WaveX::Comm::LinkSend(MSG_VOICE_MOD_SYNC, &s_mod_reply, sizeof(s_mod_reply)) >= 0)
        s_mod_pending = false;
    if (s_osc_pending &&
        WaveX::Comm::LinkSend(MSG_VOICE_OSC_SYNC, &s_osc_reply, sizeof(s_osc_reply)) >= 0)
        s_osc_pending = false;
    if (s_key_pending &&
        WaveX::Comm::LinkSend(MSG_VOICE_KEY_MAP_SYNC, &s_key_reply, sizeof(s_key_reply)) >= 0)
        s_key_pending = false;
    if (s_track_pending &&
        WaveX::Comm::LinkSend(MSG_TRACK_STATE, &s_track_reply, sizeof(s_track_reply)) >= 0)
        s_track_pending = false;
    if (s_sound_pending &&
        WaveX::Comm::LinkSend(MSG_VOICE_PAD_SOUND_SYNC, &s_sound_reply, sizeof(s_sound_reply)) >= 0)
        s_sound_pending = false;
    if (s_zone_pending &&
        WaveX::Comm::LinkSend(MSG_VOICE_ZONE_SYNC, &s_zone_reply, sizeof(s_zone_reply)) >= 0)
        s_zone_pending = false;
}

void Pump(SamplePool& pool, SampleMemMgr& memory, uint8_t* io_buffer, uint32_t io_buffer_bytes) {
    if (s_project_bank && !s_in_project_step)
        return;
    if (s_phase == Phase::Idle || s_phase == Phase::AwaitVoiceStop)
        return;
    if (!memory.initialized() || !io_buffer || io_buffer_bytes < 512) {
        Fail(&pool, &memory, VOICE_ERROR_NO_MEMORY);
        return;
    }

    switch (s_phase) {
        case Phase::OpenSfz: {
            const FRESULT fr = f_open(&s_file, s_request.path, FA_READ);
            if (fr != FR_OK) {
                Fail(&pool, &memory, VOICE_ERROR_BAD_FILE);
                return;
            }
            s_file_open = true;
            s_phase = VoiceMap::PathIsSfz(s_request.path) ? Phase::ParseLine : Phase::ReadWxv;
        } break;

        case Phase::ReadWxv: {
            Wxv::VoiceFile& doc = *s_doc;
            const WaveX::Wxcf::IoContext io{&s_file, &WxvReadCb, nullptr, &WxvEofCb};
            const Wxv::Result result = Wxv::Read(io, doc);
            CloseFile();
            if (result != Wxv::Result::Ok) {
                // A file that is not a Voice at all, or is from a
                // future major, is a bad file to this build; too many zones
                // gets its own code so the UI can say which limit was hit.
                Fail(&pool,
                     &memory,
                     result == Wxv::Result::TooManyZones ? VOICE_ERROR_TOO_MANY_REGIONS
                                                         : VOICE_ERROR_BAD_FILE);
                return;
            }
            VoiceMap::FromFile(doc, s_mapped, s_request.path);
            Sfz::Status status;
            if (!Sfz::BuildSamplePlan(s_mapped, s_plan, status)) {
                Fail(&pool, &memory, VOICE_ERROR_BAD_FILE);
                return;
            }
            s_status.zone_count = s_mapped.zone_count;
            s_status.sample_count = s_plan.count;
            s_index = 0;
            s_phase = Phase::ProbeSample;
        } break;

        case Phase::ParseLine: {
            const LineRead read = ReadLine();
            if (read == LineRead::Line || read == LineRead::TooLong) {
                ++s_line_number;
                if (read == LineRead::TooLong || !s_parser.FeedLine(s_line, s_line_number)) {
                    WaveX::Log::PrintLine("SFZ: parse failed at line %u of '%s'",
                                          (unsigned)s_line_number,
                                          ParsePath());
                    Fail(&pool,
                         &memory,
                         s_parser.GetStatus().error == Sfz::Error::TooManyRegions
                             ? VOICE_ERROR_TOO_MANY_REGIONS
                             : VOICE_ERROR_BAD_FILE);
                    return;
                }
                if (const char* include = s_parser.TakeInclude()) {
                    if (!EnterInclude(include)) {
                        Fail(&pool, &memory, VOICE_ERROR_BAD_FILE);
                        return;
                    }
                }
            } else {
                if (read == LineRead::Error) {
                    Fail(&pool, &memory, VOICE_ERROR_IO);
                    return;
                }
                if (s_include_depth) {
                    if (!LeaveInclude())
                        Fail(&pool, &memory, VOICE_ERROR_IO);
                    return;
                }
                CloseFile();
                s_phase = Phase::FinishParse;
            }
        } break;

        case Phase::FinishParse: {
            Sfz::Status status;
            if (!s_parser.Finish() ||
                !Sfz::MapDocument(s_parser.GetDocument(), s_request.path, s_mapped, status) ||
                s_mapped.zone_count == 0 || !Sfz::BuildSamplePlan(s_mapped, s_plan, status)) {
                const Sfz::Error error = s_parser.GetStatus().error != Sfz::Error::None
                                             ? s_parser.GetStatus().error
                                             : status.error;
                Fail(&pool,
                     &memory,
                     error == Sfz::Error::TooManyRegions ? VOICE_ERROR_TOO_MANY_REGIONS
                                                         : VOICE_ERROR_BAD_FILE);
                return;
            }
            s_status.zone_count = s_mapped.zone_count;
            s_status.sample_count = s_plan.count;
            s_index = 0;
            s_phase = Phase::ProbeSample;
        } break;

        case Phase::ProbeSample: {
            if (s_index < s_plan.count) {
                const ProbeResult result = ProbeCurrent(pool);
                if (result == ProbeResult::Pending)
                    return;
                if (result == ProbeResult::Missing) {
                    ++s_status.missing_count;
                    s_status.flags |= VOICE_STATUS_MISSING_FILES;
                } else if (result == ProbeResult::Invalid) {
                    ++s_status.invalid_count;
                    s_status.flags |= VOICE_STATUS_INVALID_FILES;
                }
                ++s_index;
                return;
            }
            s_status.total_bytes = s_total_bytes;
            s_status.available_bytes = AvailableBytes(pool, memory, s_request.slot);
            if (s_total_bytes > s_status.available_bytes || !LargestSampleFits(memory)) {
                s_status.flags |= VOICE_STATUS_EXCEEDS_MEMORY;
            }
            if (s_request.op == VOICE_OP_SFZ_PROBE) {
                SendStatus(VOICE_STATUS_PROBE_COMPLETE);
                s_phase = Phase::Idle;
                return;
            }
            if (s_status.flags & VOICE_STATUS_MISSING_FILES) {
                Fail(&pool, &memory, VOICE_ERROR_MISSING_SAMPLES);
            } else if (s_status.flags & VOICE_STATUS_INVALID_FILES) {
                Fail(&pool, &memory, VOICE_ERROR_UNSUPPORTED_SAMPLE);
            } else if (s_status.flags & VOICE_STATUS_EXCEEDS_MEMORY) {
                Fail(&pool, &memory, VOICE_ERROR_TOO_LARGE);
            } else if (LivePoolOnly()) {
                BeginAllocation();  // a new unassigned sound: no Track voice to stop
            } else {
                s_phase = Phase::AwaitVoiceStop;
            }
        } break;

        case Phase::AllocateSample: {
            if (s_index >= s_plan.count) {
                s_index = 0;
                s_phase = Phase::OpenSample;
                return;
            }
            LoadedSample& ls = s_loaded_samples[s_index];
            if (ls.hit) {
                // Releasing this Track above may have freed the sample this
                // hit pointed at (it was only this Track's). Re-check; a
                // vanished hit is loaded like any other file.
                if (pool.Find(ls.pool_id)) {
                    ++s_index;
                    return;
                }
                ls.hit = false;
                ls.pool_id = 0;
                s_total_bytes += ls.resident.data_size;
            }
            // Admission first: an entry, then the bytes. Neither evicts.
            SamplePool::Record* record = nullptr;
            const auto admit =
                pool.AdmitPath(s_mapped.sample_paths[s_plan.entries[s_index].path_zone], &record);
            if (admit == SamplePool::Admit::AlreadyResident) {
                // Two plan entries can name one file; the second is a hit.
                ls.hit = true;
                ls.pool_id = record->sample_id;
                ++s_index;
                return;
            }
            if (admit != SamplePool::Admit::Ok) {
                Fail(&pool, &memory, VOICE_ERROR_NO_MEMORY);
                return;
            }
            ls.pool_id = record->sample_id;
            ls.admitted = true;
            if (!memory.alloc(ls.resident.data_size, &ls.handle)) {
                Fail(&pool, &memory, VOICE_ERROR_NO_MEMORY);
                return;
            }
            ++s_allocated;
            ++s_index;
        } break;

        case Phase::OpenSample: {
            // Hits have nothing to read.
            while (s_index < s_plan.count && s_loaded_samples[s_index].hit) {
                ++s_index;
            }
            if (s_index >= s_plan.count) {
                s_phase = Phase::Commit;
                return;
            }
            const char* path = s_mapped.sample_paths[s_plan.entries[s_index].path_zone];
            if (WaveX::Audio::RomWaveforms::IsRomPath(path)) {
                // Stage 8b: the table copies straight from flash into the destination
                // (one 4 KiB memcpy), with its fixed playback record; no card access.
                auto* rom_record = pool.Find(s_loaded_samples[s_index].pool_id);
                void* destination = nullptr;
                const int table = WaveX::Audio::RomWaveforms::ParsePath(path);
                if (!rom_record || table < 0 ||
                    !memory.ptr(s_loaded_samples[s_index].handle, &destination) || !destination) {
                    Fail(&pool, &memory, VOICE_ERROR_NO_MEMORY);
                    return;
                }
                RomSamples::CopyTable(static_cast<uint8_t>(table), destination);
                rom_record->payload.meta = RomSamples::Document().sample;
                s_loaded_bytes += s_loaded_samples[s_index].resident.data_size;
                s_status.loaded_bytes = s_loaded_bytes;
                ++s_index;  // stay in OpenSample for the next distinct file
                return;
            }
            FRESULT fr = f_open(&s_file, path, FA_READ);
            if (fr == FR_OK) {
                s_file_open = true;
                fr = f_lseek(&s_file, s_loaded_samples[s_index].data_offset);
            }
            if (fr != FR_OK) {
                Fail(&pool, &memory, VOICE_ERROR_IO);
                return;
            }
            // Prepare this newly admitted record's edit defaults while yielding
            // between files. Explicit Project snapshots override defaults later.
            auto* record = pool.Find(s_loaded_samples[s_index].pool_id);
            SampleFile::Document saved;
            const auto& resident = s_loaded_samples[s_index].resident;
            saved.file_bytes = f_size(&s_file);
            saved.data_offset = s_loaded_samples[s_index].data_offset;
            saved.sample.sample_rate = resident.sample_rate;
            saved.sample.total_frames = resident.total_frames;
            saved.sample.channels = resident.channels;
            saved.sample.bits_per_sample = resident.bit_depth;
            saved.sample.Resolve();
            if (!record) {
                Fail(&pool, &memory, VOICE_ERROR_NO_MEMORY);
                return;
            }
            if (s_metadata_authority == SampleMetadataAuthority::AssetSidecar) {
                const auto result = Storage::ReadSampleSidecar(path, saved, saved.sample);
                if (result == Storage::SampleSidecarResult::Invalid ||
                    result == Storage::SampleSidecarResult::IoError) {
                    Fail(&pool, &memory, VOICE_ERROR_IO);
                    return;
                }
            }
            record->payload.meta = saved.sample;
            s_current_written = 0;
            FillCurrentStatus();
            SendStatus(VOICE_STATUS_LOAD_PROGRESS);
            s_phase = Phase::ReadSample;
        } break;

        case Phase::ReadSample: {
            LoadedSample& loaded = s_loaded_samples[s_index];
            void* destination = nullptr;
            if (!memory.ptr(loaded.handle, &destination) || !destination) {
                Fail(&pool, &memory, VOICE_ERROR_NO_MEMORY);
                return;
            }
            const uint32_t remaining = loaded.resident.data_size - s_current_written;
            const UINT chunk = PickReadChunk(s_file, io_buffer_bytes);
            const UINT requested = remaining > chunk ? chunk : static_cast<UINT>(remaining);
            UINT bytes_read = 0;
            const FRESULT fr = f_read(&s_file, io_buffer, requested, &bytes_read);
            if (fr != FR_OK || bytes_read == 0) {
                Fail(&pool, &memory, VOICE_ERROR_IO);
                return;
            }
            std::memcpy(
                static_cast<uint8_t*>(destination) + s_current_written, io_buffer, bytes_read);
            s_current_written += bytes_read;
            s_loaded_bytes += bytes_read;
            s_status.loaded_bytes = s_loaded_bytes;
            FillCurrentStatus();
            const uint8_t pct =
                s_total_bytes == 0
                    ? 100
                    : static_cast<uint8_t>((static_cast<uint64_t>(s_loaded_bytes) * 100ull) /
                                           s_total_bytes);
            if (pct != s_last_percent) {
                s_last_percent = pct;
                SendStatus(VOICE_STATUS_LOAD_PROGRESS);
            }
            if (s_current_written == loaded.resident.data_size) {
                CloseFile();
                ++s_index;
                s_phase = Phase::OpenSample;
            }
        } break;

        case Phase::Commit: {
            // Validate all admitted records before creating a Voice or publishing PCM.
            for (uint8_t i = 0; i < s_plan.count; ++i) {
                if (!pool.Find(s_loaded_samples[i].pool_id)) {
                    Fail(&pool, &memory, VOICE_ERROR_NO_MEMORY);
                    return;
                }
            }
            VoicePool::Record* created = nullptr;
            if (!s_project_samples_only && !s_project_pool_only &&
                !s_bank->CanBindVoice(s_request.slot)) {
                Fail(&pool, &memory, VOICE_ERROR_NO_MEMORY);  // no free Preset slot
                return;
            }
            if (!s_project_samples_only) {
                created = s_project_slot != kNoVoice ? s_bank->Voices().CreateAt(s_project_slot)
                                                     : s_bank->Voices().Create();
                if (!created) {
                    Fail(&pool, &memory, VOICE_ERROR_NO_MEMORY);
                    return;
                }
            }
            // Every freshly read sample becomes a Pool record now, in one
            // pass, so a half-committed import never exists: before this
            // point nothing references them; after it the Track does.
            for (uint8_t i = 0; i < s_plan.count; ++i) {
                LoadedSample& loaded = s_loaded_samples[i];
                if (loaded.hit) {
                    continue;
                }
                SamplePool::Record* record = pool.Find(loaded.pool_id);
                SampleFile::Document saved;
                saved.sample = record->payload.meta;
                FillLoadedSample(record->payload,
                                 loaded.pool_id,
                                 s_mapped.sample_paths[s_plan.entries[i].path_zone],
                                 loaded.resident,
                                 loaded.handle);
                SampleFile::Apply(saved, record->payload.meta);
                loaded.admitted = false;  // committed: no longer this load's to abandon
                // Not pushed one by one: a burst of N records overruns the
                // 4-deep TX queue. The frontend pages the Pool
                // (MSG_SAMPLE_META_PAGE_REQ) and sees them there.
            }
            if (s_project_samples_only) {
                // Explicit preload pins every dependency in the private Pool.
                // Tracks and their ownership bits are never changed here.
                for (uint8_t i = 0; i < s_plan.count; ++i)
                    pool.SetPinned(s_loaded_samples[i].pool_id, true);
            } else {
                // The mapper numbered samples 1..N within this document; the
                // zones now name their Pool ids, and the Track takes its refs.
                s_last_import_id = created->id;
                if (LivePoolOnly())
                    s_status.slot = s_bank->Voices().Slot(created->id);
                if (!s_project_pool_only)
                    ReleaseTrack(pool, memory, s_request.slot);
                Voice& ins = created->sound;
                ins = s_mapped.voice;
                for (uint8_t z = 0; z < kMaxZones; ++z) {
                    Zone& zone = ins.osc.zones[z];
                    if (!zone.in_use || zone.sample_id == 0 || zone.sample_id > s_plan.count) {
                        continue;
                    }
                    const LoadedSample& loaded = s_loaded_samples[zone.sample_id - 1];
                    if (s_mapped.root_from_sample[z] && loaded.smpl_root >= 0)
                        zone.root_note = static_cast<uint8_t>(loaded.smpl_root);
                    zone.sample_id = loaded.pool_id;
                    pool.SetUsedBy(zone.sample_id, s_request.slot, true);
                }
                // The mapper knows zones, not where the document came from, so the
                // display name is stamped here - the one place still holding the
                // .sfz path. Truncation is fine; it is a label, not an identifier.
                if (VoiceMap::PathIsSfz(s_request.path) || !ins.name[0])
                    std::snprintf(ins.name, sizeof(ins.name), "%s", Basename(s_request.path));
                // The Track plays the Voice through a one-ref Preset named after it.
                if (!s_project_pool_only)
                    s_bank->BindVoice(s_request.slot, created->id);
                RefreshOwnership(pool);
                if (!LivePoolOnly())
                    PublishModSlots(s_request.slot);
            }
            s_status.loaded_bytes = s_total_bytes;
            s_status.current_loaded_bytes = s_status.current_bytes;
            SendStatus(VOICE_STATUS_LOAD_COMPLETE);
            WaveX::Log::PrintLine(
                "SFZ_LOAD: %s '%s' %s %u (%u zones, %u samples, %lu B)",
                s_project_samples_only ? "preloaded"
                : LivePoolOnly()       ? "imported"
                                       : "bound",
                s_request.path,
                LivePoolOnly() ? "Pool slot" : "Track",
                LivePoolOnly() ? (unsigned)s_status.slot + 1u : (unsigned)s_request.slot,
                (unsigned)s_mapped.zone_count,
                (unsigned)s_plan.count,
                (unsigned long)s_total_bytes);
            s_phase = Phase::Idle;
        } break;

        case Phase::PrepareSave: {
            bool ready = false;
            uint8_t error = MaterializeResidentSamples(pool, memory, ready);
            if (error == VOICE_ERROR_NONE && ready)
                error = PrepareSave(pool);
            if (error != VOICE_ERROR_NONE)
                FinishEdit(error);
        } break;
        case Phase::ProbeSaveSample:
            ProbeSaveSample(pool);
            break;
        case Phase::PlanSampleCopy:
        case Phase::CopyOpen:
        case Phase::CopyChunk: {
            const uint8_t error = s_phase == Phase::PlanSampleCopy ? PlanSampleCopy(pool)
                                  : s_phase == Phase::CopyOpen
                                      ? CopyOpen(pool)
                                      : CopyChunk(io_buffer, io_buffer_bytes);
            if (error != VOICE_ERROR_NONE)
                FinishEdit(FailCopy(error));
        } break;
        case Phase::SaveCopy:
            FinishEdit(SaveCopy());
            break;
        case Phase::Idle:
        case Phase::AwaitVoiceStop:
            break;
    }
}

bool Load(const char* path,
          uint8_t slot,
          SamplePool& pool,
          SampleMemMgr& memory,
          uint8_t* io_buffer,
          uint32_t io_buffer_bytes) {
    VoiceOpMessage request(0, slot, VOICE_OP_SFZ_LOAD, path);
    if (!Begin(request))
        return false;
    while (Busy()) {
        Pump(pool, memory, io_buffer, io_buffer_bytes);
        if (VoiceStopPending()) {
            ConfirmVoicesStopped(pool, memory);  // audio has not started at boot
        }
    }
    // A failed preflight preserves the old Voice. Its continued
    // presence must not turn this failed replacement into a successful load.
    return s_status.state == VOICE_STATUS_LOAD_COMPLETE && TrackLoaded(slot);
}

bool BeginProjectLoad(Tracks& candidate, SampleMetadataAuthority metadata, bool retain_voices) {
    if (!s_doc || Busy())
        return false;
    if (!candidate.HasVoices() || candidate.Voices().Count())
        return false;
    if (retain_voices)
        candidate.CopyStateFrom(*s_bank);
    // Bank/Voice staging inherits performance; Project commit supplies its saved values.
    for (uint8_t track = 0; track < kNumTracks; ++track)
        candidate.At(track).arp = s_bank->At(track).arp;
    s_project_failed = false;
    s_project_loaded_tracks = 0;
    s_project_retains_voices = retain_voices;
    s_metadata_authority = metadata;
    s_project_bank = &candidate;
    return true;
}
bool ProjectLoadActive() {
    return s_project_bank != nullptr;
}
bool ProjectTrackBusy() {
    return s_project_bank && s_phase != Phase::Idle;
}
uint8_t ProjectTrackError() {
    return s_status.error;
}
bool BeginProjectTrack(uint8_t track, const char* path) {
    if (!s_project_bank || s_project_failed || s_phase != Phase::Idle || track >= kNumTracks ||
        !path || strnlen(path, sizeof(s_request.path)) == sizeof(s_request.path) ||
        (s_project_loaded_tracks & (1u << track)))
        return false;
    s_in_project_step = true;
    s_project_samples_only = s_probe_begin;  // a probe loads nothing, so a full Pool is no obstacle
    s_project_pool_only = false;
    s_project_slot = kNoVoice;
    s_project_close_failed = false;
    s_last_import_id = 0;
    auto* live = s_bank;
    s_bank = s_project_bank;
    const bool accepted = Begin(VoiceOpMessage(0, track, VOICE_OP_SFZ_LOAD, path));
    if (!accepted)
        s_project_failed = true;
    s_bank = live;
    s_in_project_step = false;
    if (accepted)
        s_project_loaded_tracks |= static_cast<uint16_t>(1u << track);
    return accepted;
}
bool BeginProjectVoice(const char* path, uint8_t slot) {
    if (slot >= VoicePool::kCapacity)
        return false;
    s_project_loaded_tracks &= static_cast<uint16_t>(~1u);
    if (!BeginProjectTrack(0, path))
        return false;
    s_project_loaded_tracks &= static_cast<uint16_t>(~1u);
    s_project_pool_only = true;
    s_project_slot = slot;
    return true;
}
uint32_t ProjectVoiceId() {
    return s_last_import_id;
}
void RefreshProjectOwnership(SamplePool& pool) {
    if (!s_project_bank || s_phase != Phase::Idle)
        return;
    auto* live = s_bank;
    s_bank = s_project_bank;
    RefreshOwnership(pool);
    s_bank = live;
}
bool BeginProjectDocument(uint8_t track, const Wxv::VoiceFile& document) {
    if (!BeginProjectTrack(track, "Bank.wxv"))
        return false;
    VoiceMap::FromFile(document, s_mapped);
    Sfz::Status status;
    if (!Sfz::BuildSamplePlan(s_mapped, s_plan, status)) {
        s_project_failed = true;
        s_status.error = VOICE_ERROR_BAD_FILE;
        s_phase = Phase::Idle;
        return false;
    }
    s_status.zone_count = s_mapped.zone_count;
    s_status.sample_count = s_plan.count;
    s_index = 0;
    s_phase = Phase::ProbeSample;
    return true;
}
bool BeginProjectDocumentAt(const Wxv::VoiceFile& document, uint8_t slot) {
    if (slot >= VoicePool::kCapacity || !s_project_bank || !s_project_retains_voices ||
        s_project_bank->Voices().At(slot).id)
        return false;
    s_project_loaded_tracks &= static_cast<uint16_t>(~1u);
    if (!BeginProjectDocument(0, document))
        return false;
    s_project_loaded_tracks &= static_cast<uint16_t>(~1u);
    s_project_pool_only = true;
    s_project_slot = slot;
    return true;
}
bool BeginProjectDocumentProbe(const Wxv::VoiceFile& document) {
    if (!s_project_bank)
        return false;
    s_project_loaded_tracks &= static_cast<uint16_t>(~1u);
    s_probe_begin = true;
    const bool begun = BeginProjectDocument(0, document);
    s_probe_begin = false;
    if (!begun)
        return false;
    s_project_loaded_tracks &= static_cast<uint16_t>(~1u);
    s_project_samples_only = true;      // never reclaim a Track's PCM in the estimate
    s_request.op = VOICE_OP_SFZ_PROBE;  // ProbeSample ends the job without loading
    return true;
}
void ForEachProbedSample(void* context, ProbedSampleVisitor visit) {
    if (!visit || s_phase != Phase::Idle)
        return;
    for (uint8_t i = 0; i < s_plan.count; ++i)
        visit(context,
              s_mapped.sample_paths[s_plan.entries[i].path_zone],
              s_loaded_samples[i].resident.data_size,
              s_loaded_samples[i].hit);
}
bool ProbedMissingOrInvalid() {
    return (s_status.flags & (VOICE_STATUS_MISSING_FILES | VOICE_STATUS_INVALID_FILES)) != 0;
}
uint32_t FreeSampleBytes(SampleMemMgr& memory) {
    wxsamp_stats_t stats{};
    memory.stats(&stats);
    const uint64_t free_bytes =
        static_cast<uint64_t>(stats.large_free_bytes) + stats.small_free_bytes;
    if (free_bytes <= WAVEX_VOICE_LOAD_RESERVE_BYTES)
        return 0;
    const uint64_t usable = free_bytes - WAVEX_VOICE_LOAD_RESERVE_BYTES;
    return usable > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(usable);
}
namespace {
bool Kept(uint32_t hash, const uint32_t* keep, uint16_t keep_count) {
    for (uint16_t i = 0; i < keep_count; ++i)
        if (keep[i] == hash)
            return true;
    return false;
}
}  // namespace
uint64_t ReclaimableWorkingSet(SamplePool& pool,
                               const uint32_t* keep,
                               uint16_t keep_count,
                               uint16_t& records) {
    uint64_t bytes = 0;
    records = 0;
    pool.ForEach([&](const SamplePool::Record& r) {
        if (!r.voice_owners.Any() || r.pinned || r.leases || r.retired ||
            Kept(r.path_hash, keep, keep_count))
            return;
        bytes += r.payload.handle.len;
        ++records;
    });
    return bytes;
}
bool ClearWorkingSet(SamplePool& pool,
                     SampleMemMgr& memory,
                     const uint32_t* keep,
                     uint16_t keep_count,
                     uint8_t (&track_slots)[kNumTracks]) {
    if (Busy() || s_project_bank || !s_bank->HasVoices())
        return false;
    // Tracks keep their Presets and the Presets keep their refs, which name Voice
    // slots: every Track is silent until its slot is filled again.
    for (uint8_t track = 0; track < kNumTracks; ++track) {
        const auto* bound = s_bank->Bound(track);
        track_slots[track] = bound ? s_bank->Voices().Slot(bound->id) : kNoVoice;
    }
    for (uint8_t slot = 0; slot < VoicePool::kCapacity; ++slot)
        if (const uint32_t id = s_bank->Voices().At(slot).id)
            s_bank->Voices().Remove(id);
    ApplyAllSoundUndo();
    RefreshOwnership(pool);
    pool.ForEach([&](SamplePool::Record& r) {
        if (pool.Releasable(r.sample_id) && !Kept(r.path_hash, keep, keep_count))
            FreeFromPool(pool, memory, r.sample_id);
    });
    for (uint8_t track = 0; track < kNumTracks; ++track)
        PublishModSlots(track);
    return true;
}
bool ClearAllSounds(SamplePool& pool) {
    if (Busy() || s_project_bank || !s_bank->HasPresets())
        return false;
    for (uint8_t track = 0; track < kNumTracks; ++track)
        s_bank->Assign(track, 0);
    auto& presets = s_bank->Presets();
    for (uint8_t slot = 0; slot < PresetPool::kCapacity; ++slot)
        if (const uint32_t id = presets.At(slot).id)
            presets.Remove(id);
    auto& voices = s_bank->Voices();
    for (uint8_t slot = 0; slot < VoicePool::kCapacity; ++slot)
        if (const uint32_t id = voices.At(slot).id)
            voices.Remove(id);
    ApplyAllSoundUndo();
    RefreshOwnership(pool);
    for (uint8_t track = 0; track < kNumTracks; ++track)
        PublishModSlots(track);
    return true;
}
bool InstallInitSounds(SamplePool& pool, SampleMemMgr& memory) {
    namespace Rom = WaveX::Audio::RomWaveforms;
    if (Busy() || s_project_bank || !s_bank->HasVoices() || !s_bank->HasPresets() ||
        s_bank->Voices().Count() != 0 || s_bank->Presets().Count() != 0)
        return false;
    struct Init {
        const char* name;
        Rom::Wave wave;
    };
    static constexpr Init kInit[] = {{"Init Saw", Rom::Wave::Saw},
                                     {"Init Square", Rom::Wave::Square},
                                     {"Init Triangle", Rom::Wave::Triangle},
                                     {"Init Sine", Rom::Wave::Sine}};
    uint32_t first_preset = 0;
    for (uint8_t slot = 0; slot < sizeof(kInit) / sizeof(kInit[0]); ++slot) {
        const uint32_t id = CreateVoice(pool, kInit[slot].name, VoiceMode::Keyboard, slot);
        auto* record = id ? s_bank->Voices().Find(id) : nullptr;
        bool ok = record != nullptr;
        if (ok) {
            Voice& voice = record->sound;
            const bool sine = kInit[slot].wave == Rom::Wave::Sine;
            const uint8_t zones = sine ? 1 : Rom::kZones;
            for (uint8_t z = 0; ok && z < zones; ++z) {
                const uint16_t sample =
                    RomSamples::Register(pool, memory, Rom::TableIndex(kInit[slot].wave, z));
                ok = sample != 0;
                if (!ok)
                    break;
                Zone& zone = voice.osc.zones[z];
                zone = Zone{};
                zone.sample_id = sample;
                zone.key_lo = sine ? 0 : Rom::ZoneKeyLow(z);
                zone.key_hi = sine ? 127 : Rom::ZoneKeyHigh(z);
                zone.root_note = Rom::kRootNote;
                zone.loop_mode = ZONE_LOOP_FORWARD;
                zone.in_use = true;
            }
            // Filter open (LP at the top of its range, no resonance), amp envelope as
            // specified; poly with the default allocation.
            voice.filter.type = Protocol::VOICE_FILTER_LP;
            voice.filter.cutoff_hz = 20000.0f;
            voice.filter.resonance = 0.0f;
            voice.env[0] = VoiceEnv{0.002f, 0.1f, 1.0f, 0.15f};
            VoicePool::Changed(*record);
            s_sound_undo[slot].Apply();
            RefreshOwnership(pool);
        }
        uint32_t preset = 0;
        ok = ok && NewPreset(kInit[slot].name, slot, PresetType::Melodic, slot, preset) ==
                       Protocol::PRESET_OK;
        if (!ok) {
            ClearAllSounds(pool);
            return false;
        }
        if (slot == 0)
            first_preset = preset;
    }
    const auto* preset = s_bank->Presets().Find(first_preset);
    if (!preset || AssignPreset(pool, 0, first_preset, preset->revision) != Protocol::PRESET_OK) {
        ClearAllSounds(pool);
        return false;
    }
    return true;
}
void ReleaseUnownedSamples(SamplePool& pool,
                           SampleMemMgr& memory,
                           const uint32_t* keep,
                           uint16_t keep_count) {
    if (Busy() || s_project_bank)
        return;
    RefreshOwnership(pool);
    pool.ForEach([&](SamplePool::Record& r) {
        if (pool.Releasable(r.sample_id) && Kept(r.path_hash, keep, keep_count))
            FreeFromPool(pool, memory, r.sample_id);
    });
}
bool FinishPoolImport(bool commit, const VoiceSlotMask& slots, uint16_t retargeted) {
    if (!s_project_bank || s_phase != Phase::Idle || !s_project_retains_voices ||
        (commit && s_project_failed))
        return false;
    if (commit) {
        // Only the candidate's Voice table and the retargeted bindings
        // move; every other Track keeps its live identity, routing and mix.
        s_bank->Voices() = s_project_bank->Voices();
        s_bank->Presets() = s_project_bank->Presets();
        // A Bank import keeps each overwritten Preset's identity, so Tracks keep
        // their Preset slot numbers; only Tracks whose Preset the import removed
        // (a complete-set replace) change binding, to none.
        for (uint8_t track = 0; track < kNumTracks; ++track)
            if (retargeted & (1u << track))
                s_bank->At(track).preset_id = s_project_bank->At(track).preset_id;
    }
    s_project_bank = nullptr;
    s_metadata_authority = SampleMetadataAuthority::AssetSidecar;
    s_project_samples_only = false;
    if (commit) {
        for (uint8_t slot = 0; slot < VoicePool::kCapacity; ++slot)
            if (slots.Test(slot) && s_sound_undo)
                s_sound_undo[slot].Apply();
        for (uint8_t track = 0; track < kNumTracks; ++track) {
            if (!(retargeted & (1u << track)))
                continue;
            PublishModSlots(track);
        }
    }
    return true;
}
void PumpProjectLoad(SamplePool& pool, SampleMemMgr& memory, uint8_t* io, uint32_t bytes) {
    if (!s_project_bank || s_phase == Phase::Idle)
        return;
    auto* live = s_bank;
    s_bank = s_project_bank;
    s_in_project_step = true;
    // Candidate Tracks have never sounded; their stop acknowledgement is
    // immediate. The live bank and its callback publications are untouched.
    if (VoiceStopPending())
        ConfirmVoicesStopped(pool, memory);
    else
        Pump(pool, memory, io, bytes);
    if (s_project_close_failed)
        Fail(&pool, &memory, VOICE_ERROR_IO);
    s_in_project_step = false;
    s_bank = live;
}
void CancelProjectTrack(SamplePool& pool, SampleMemMgr& memory) {
    if (!s_project_bank || s_phase == Phase::Idle)
        return;
    auto* live = s_bank;
    s_bank = s_project_bank;
    s_in_project_step = true;
    Fail(&pool, &memory, VOICE_ERROR_BAD_FILE);
    s_in_project_step = false;
    s_bank = live;
}
bool FinishProjectLoad(bool commit) {
    if (!s_project_bank || s_phase != Phase::Idle || (commit && s_project_failed))
        return false;
    if (commit)
        s_bank->CopyStateFrom(*s_project_bank);
    s_project_bank = nullptr;
    s_metadata_authority = SampleMetadataAuthority::AssetSidecar;
    s_project_samples_only = false;
    if (commit) {
        ApplyAllSoundUndo();
        for (uint8_t track = 0; track < kNumTracks; ++track) {
            s_allocation_dirty[track] = false;
            ++s_track_allocation_revision[track];
            BumpArpRevision(track);
            s_arp_completed[track] = 0;
            s_arp_error[track] = 0;
            PublishModSlots(track);
        }
    }
    return true;
}

bool ApplyProjectTracks(SamplePool& pool, const ProjectTrackState (&states)[kNumTracks]) {
    if (Busy() || s_project_bank || !s_bank->HasPresets())
        return false;
    uint32_t ids[kNumTracks]{};
    for (uint8_t track = 0; track < kNumTracks; ++track) {
        const uint8_t slot = states[track].preset_slot;
        if (slot == kNoPreset)
            continue;
        if (slot >= PresetPool::kCapacity || !s_bank->Presets().At(slot).id)
            return false;
        ids[track] = s_bank->Presets().At(slot).id;
    }
    for (uint8_t track = 0; track < kNumTracks; ++track) {
        auto& target = s_bank->At(track);
        const auto& source = states[track];
        target.preset_id = ids[track];
        target.allocation = source.allocation;
        target.arp = source.arp;
        target.midi_in = source.midi_in;
        target.poly_limit = source.poly_limit;
        target.priority = source.priority;
        target.program_change = source.program_change ? 1 : 0;
        s_allocation_dirty[track] = false;
        ++s_track_allocation_revision[track];
        BumpArpRevision(track);
        s_arp_completed[track] = 0;
        s_arp_error[track] = 0;
        PublishModSlots(track);
    }
    ApplyAllSoundUndo();
    RefreshOwnership(pool);
    return true;
}
uint32_t SoundsEditToken(SamplePool& pool) {
    if (!s_bank->HasPresets())
        return 0;
    uint32_t hash = 2166136261u;  // FNV-1a over 32-bit words
    const auto mix = [&hash](uint32_t word) { hash = (hash ^ word) * 16777619u; };
    const auto& voices = s_bank->Voices();
    for (uint8_t slot = 0; slot < VoicePool::kCapacity; ++slot) {
        mix(voices.At(slot).id);
        mix(voices.At(slot).revision);
    }
    const auto& presets = s_bank->Presets();
    for (uint8_t slot = 0; slot < PresetPool::kCapacity; ++slot) {
        mix(presets.At(slot).id);
        mix(presets.At(slot).revision);
    }
    // The sample edits a Project saves, for every sample some Voice uses.
    pool.ForEach([&](const SamplePool::Record& record) {
        if (!record.voice_owners.Any())
            return;
        const auto& m = record.payload.meta;
        mix(record.path_hash);
        mix(m.start_frame);
        mix(m.end_frame);
        mix(m.loop_start);
        mix(m.loop_end);
        mix(static_cast<uint32_t>(static_cast<uint16_t>(m.gain_db_x10)) |
            (static_cast<uint32_t>(m.fade_in_ms) << 16));
        mix(m.fade_out_ms | (static_cast<uint32_t>(m.loop_crossfade_ms) << 16) |
            (static_cast<uint32_t>(m.channel_mode) << 24));
        mix((m.flags & Protocol::SAMPLE_META_PERSISTENT_MASK) | (m.loop_enabled ? 0x100u : 0u));
    });
    return hash ? hash : 1;
}
uint32_t TracksEditToken() {
    uint32_t hash = 2166136261u;
    const auto mix = [&hash](uint32_t word) { hash = (hash ^ word) * 16777619u; };
    for (uint8_t track = 0; track < kNumTracks; ++track) {
        const auto& t = s_bank->At(track);
        mix(TrackPresetSlot(track));
        mix(t.midi_in | (static_cast<uint32_t>(t.poly_limit) << 8) |
            (static_cast<uint32_t>(t.priority) << 16) |
            (static_cast<uint32_t>(t.program_change) << 24));
        mix(static_cast<uint32_t>(t.allocation.policy.mode) |
            (static_cast<uint32_t>(t.allocation.policy.limit) << 8) |
            (static_cast<uint32_t>(t.allocation.policy.steal) << 16) |
            (t.allocation.inherit ? 1u << 24 : 0u));
        uint32_t arp[2];
        static_assert(sizeof(arp) == sizeof(t.arp), "Arp::Config is eight bytes");
        std::memcpy(arp, &t.arp, sizeof(arp));
        mix(arp[0]);
        mix(arp[1]);
    }
    return hash ? hash : 1;
}

bool ReadSampleEditBinding(uint8_t voice, uint32_t voice_id, uint8_t zone, SampleEditBinding& out) {
    const auto* record = FindVoice(voice, voice_id);
    if (!record || zone >= kMaxZones || record->sound.origin == VoiceOrigin::None)
        return false;
    const auto& ins = record->sound;
    if (!ins.osc.zones[zone].in_use)
        return false;
    out.zone = ins.osc.zones[zone];
    out.revision = record->revision;
    out.epoch = record->id;  // the Voice's identity: a replacement Voice is a new epoch
    out.edited = Editor(voice).pcm_dirty;
    return out.zone.sample_id != 0;
}
bool ReplaceSampleEditBinding(SamplePool& pool,
                              uint8_t voice,
                              uint32_t voice_id,
                              uint8_t index,
                              const SampleEditBinding& expected,
                              const Zone& replacement,
                              bool edited) {
    SampleEditBinding current;
    if (Busy() || !ReadSampleEditBinding(voice, voice_id, index, current) ||
        current.revision != expected.revision || current.epoch != expected.epoch ||
        current.zone.sample_id != expected.zone.sample_id || !pool.Find(replacement.sample_id))
        return false;
    auto& ins = s_bank->VoiceAtSlot(voice)->sound;
    auto& zone = ins.osc.zones[index];
    const uint16_t old = zone.sample_id;
    // Only fields owned by PCM replacement: preserve later tuning/filter/key edits on Undo.
    zone.sample_id = replacement.sample_id;
    zone.start_frame = replacement.start_frame;
    zone.end_frame = replacement.end_frame;
    zone.loop_start = replacement.loop_start;
    zone.loop_end = replacement.loop_end;
    zone.loop_mode = replacement.loop_mode;
    if (old != zone.sample_id) {
        if (auto* r = pool.Find(old))
            r->retired = true;
    }
    RefreshOwnership(pool);
    Editor(voice).pcm_dirty = edited;
    BumpVoiceRevision(voice);
    return true;
}

bool TrackLoaded(uint8_t slot) {
    return slot < kNumTracks && s_bank->VoiceSoundAt(slot).origin != VoiceOrigin::None;
}

// --- Track settings and MIDI routing (track-and-patch-model.md §2) ---------
//
// Main-loop only, like every other Tracks mutation in this file. The audio
// callback never reads midi_in: routing happens in the note handler before a
// NoteEvent is queued, so the callback still sees a resolved track index.

bool SetTrackMidiIn(uint8_t track, uint8_t midi_in) {
    if (track >= kNumTracks || !TrackMidiInValid(midi_in))
        return false;
    s_bank->At(track).midi_in = midi_in;
    return true;
}

uint8_t TrackMidiIn(uint8_t track) {
    return track < kNumTracks ? s_bank->At(track).midi_in : static_cast<uint8_t>(TRACK_MIDI_IN_OFF);
}

bool SetTrackPolyLimit(uint8_t track, uint8_t limit) {
    if (track >= kNumTracks || limit > WAVEX_NUM_VOICE_INSTANCES)
        return false;
    s_bank->At(track).poly_limit = limit;
    return true;
}

uint8_t TrackPolyLimit(uint8_t track) {
    return track < kNumTracks ? s_bank->At(track).poly_limit : 0;
}

bool SetTrackPriority(uint8_t track, uint8_t priority) {
    if (track >= kNumTracks)
        return false;
    s_bank->At(track).priority = priority;
    return true;
}

uint8_t TrackPriority(uint8_t track) {
    return track < kNumTracks ? s_bank->At(track).priority : 0;
}

bool SetTrackProgramChange(uint8_t track, bool enabled) {
    if (track >= kNumTracks)
        return false;
    s_bank->At(track).program_change = enabled ? 1 : 0;
    return true;
}

bool TrackProgramChange(uint8_t track) {
    return track < kNumTracks && s_bank->At(track).program_change != 0;
}

uint8_t TracksForMidiChannel(uint8_t channel, uint8_t* out, uint8_t max) {
    return s_bank->TracksForMidiChannel(channel, out, max);
}

void SetLoadedSampleResolver(const SampleResolver& resolver) {
    s_loaded_resolver = resolver;
}

const VoicePool* WorkingVoices() {
    return s_bank->HasVoices() ? &s_bank->Voices() : nullptr;
}
uint32_t TrackVoiceId(uint8_t track) {
    const auto* bound = s_bank->Bound(track);
    return bound ? bound->id : 0;
}
uint8_t TrackVoiceSlot(uint8_t track) {
    const auto* bound = s_bank->Bound(track);
    return bound ? s_bank->Voices().Slot(bound->id) : uint8_t{0xFF};
}
uint16_t LinkedTracks(uint8_t track) {
    const auto* bound = s_bank->Bound(track);
    return bound ? s_bank->References(bound->id) : uint16_t(track < kNumTracks ? 1u << track : 0);
}
// Tracks and Preset refs (layers) that play the Voice at Voice Pool slot `slot`; none
// for an unassigned Voice, so editing one republishes nothing to a Track.
uint16_t VoiceTracks(uint8_t slot) {
    return TracksPlayingSlot(slot);
}
uint8_t TrackRefVoices(uint8_t track, uint8_t (&slots)[kMaxPresetRefs]) {
    const auto* preset = track < kNumTracks ? s_bank->BoundPreset(track) : nullptr;
    const uint8_t count = preset ? std::min<uint8_t>(preset->preset.count, kMaxPresetRefs) : 0;
    for (uint8_t i = 0; i < count; ++i)
        slots[i] = preset->preset.refs[i].voice;
    return count;
}
uint8_t VoiceLayers(uint8_t slot, uint8_t track) {
    return track < kNumTracks && slot < VoicePool::kCapacity ? s_bank->Layers(track, slot)
                                                             : uint8_t{0};
}
// Preset refs (layers) of linked Track `track` that play the first Voice of the
// Track-level control's Track `edited`. At least layer 0 for the edited Track
// itself, so a Preset-less Track still publishes one live update.
uint8_t LinkedLayers(uint8_t edited, uint8_t track) {
    if (edited >= kNumTracks || track >= kNumTracks)
        return 0;
    const uint8_t slot = TrackVoiceSlot(edited);
    const uint8_t layers = slot < VoicePool::kCapacity ? s_bank->Layers(track, slot) : uint8_t{0};
    return layers ? layers : (track == edited ? uint8_t{1} : uint8_t{0});
}
// Every layer (Preset ref) of the Track's Preset; layer 0 for a Preset-less Track.
uint8_t TrackLayers(uint8_t track) {
    const auto* preset = track < kNumTracks ? s_bank->BoundPreset(track) : nullptr;
    const uint8_t count = preset ? preset->preset.count : uint8_t{0};
    return count ? static_cast<uint8_t>((1u << count) - 1u) : uint8_t{1};
}
bool AssignVoice(SamplePool& pool, uint8_t track, uint32_t id, uint32_t revision) {
    if (Busy() || track >= kNumTracks || !s_bank->HasVoices())
        return false;
    const auto* record = s_bank->Voices().Find(id);
    if (id && (!record || record->revision != revision))
        return false;
    if (!s_bank->BindVoice(track, id))  // through a one-ref Preset named after the Voice
        return false;
    RefreshOwnership(pool);
    PublishModSlots(track);
    return true;
}
static VoicePool::Record* CreateRecord(uint8_t slot) {
    auto& voices = s_bank->Voices();
    return slot == kNoVoice ? voices.Create() : voices.CreateAt(slot);
}
uint32_t CreateVoice(SamplePool& pool, const char* name, VoiceMode mode, uint8_t slot) {
    if (Busy() || !s_bank->HasVoices() || !IsValidVoiceName(name) ||
        (mode != VoiceMode::Keyboard && mode != VoiceMode::Drum))
        return 0;
    auto* record = CreateRecord(slot);
    if (!record)
        return 0;
    record->sound.origin = VoiceOrigin::Built;
    record->sound.mode = mode;
    Protocol::detail::CopyWireString(record->sound.name, sizeof(record->sound.name), name);
    s_sound_undo[s_bank->Voices().Slot(record->id)].Apply();
    RefreshOwnership(pool);
    return record->id;
}
uint32_t DuplicateVoice(
    SamplePool& pool, uint32_t id, uint32_t revision, const char* name, uint8_t slot) {
    if (Busy() || !s_bank->HasVoices() || !IsValidVoiceName(name))
        return 0;
    const auto* source = s_bank->Voices().Find(id);
    if (!source || source->revision != revision)
        return 0;
    auto* record = CreateRecord(slot);
    if (!record)
        return 0;
    record->sound = source->sound;
    Protocol::detail::CopyWireString(record->sound.name, sizeof(record->sound.name), name);
    s_sound_undo[s_bank->Voices().Slot(record->id)].Apply();
    RefreshOwnership(pool);
    return record->id;
}
bool RemoveVoice(
    SamplePool& pool, SampleMemMgr& memory, uint32_t id, uint32_t revision, bool keep_preset_refs) {
    if (Busy() || !s_bank->HasVoices())
        return false;
    const auto* record = s_bank->Voices().Find(id);
    // A Voice some Track still plays is removed only to be replaced in place
    // (Preset refs name the slot and stay), never while a Preset would dangle.
    if (!record || record->revision != revision || (!keep_preset_refs && s_bank->References(id)))
        return false;
    uint16_t dependencies[kMaxZones]{};
    uint8_t count = 0;
    for (const auto& zone: record->sound.osc.zones)
        if (zone.in_use)
            dependencies[count++] = zone.sample_id;
    const auto slot = s_bank->Voices().Slot(id);
    if (keep_preset_refs)
        s_bank->Voices().Remove(id);  // refs name the slot; the replacement lands there
    else
        s_bank->Remove(id);
    s_sound_undo[slot].Apply();
    RefreshOwnership(pool);
    for (uint8_t i = 0; i < count; ++i)
        if (pool.Releasable(dependencies[i]))
            FreeFromPool(pool, memory, dependencies[i]);
    return true;
}
bool MoveVoice(SamplePool& pool, uint32_t id, uint32_t revision, uint8_t slot) {
    if (Busy() || !s_bank->HasVoices() || slot >= VoicePool::kCapacity)
        return false;
    auto& voices = s_bank->Voices();
    const auto* record = voices.Find(id);
    const uint8_t from = voices.Slot(id);
    if (!record || record->revision != revision || from == slot)
        return false;
    // Tracks follow the sounds by id; only their shown slot numbers change.
    s_bank->SwapVoiceSlots(from, slot);  // Presets follow the sounds
    std::swap(s_sound_undo[from], s_sound_undo[slot]);
    std::swap(s_editor[from], s_editor[slot]);  // retained outcomes follow their Voice
    RefreshOwnership(pool);                     // Sample owner bits are kept per slot
    return true;
}
bool RenameVoice(uint32_t id, uint32_t revision, const char* name) {
    if (Busy() || !s_bank->HasVoices() || !IsValidVoiceName(name))
        return false;
    auto* record = s_bank->Voices().Find(id);
    if (!record || record->revision != revision)
        return false;
    // An interim Preset named after this Voice keeps following its name.
    const uint8_t voice_slot = s_bank->Voices().Slot(id);
    for (uint8_t i = 0; i < PresetPool::kCapacity; ++i) {
        auto& named = s_bank->Presets().At(i);
        if (named.id && named.preset.count == 1 && named.preset.refs[0].voice == voice_slot &&
            Tracks::IsInterimPreset(named)) {
            std::strncpy(named.preset.name, name, sizeof(named.preset.name) - 1);
            PresetPool::Changed(named);
        }
    }
    Protocol::detail::CopyWireString(record->sound.name, sizeof(record->sound.name), name);
    VoicePool::Changed(*record);
    return true;
}
uint32_t PoolGeneration() {
    if (!s_bank->HasVoices())
        return 0;
    uint32_t hash = 2166136261u;  // FNV-1a over 32-bit words
    const auto mix = [&hash](uint32_t word) { hash = (hash ^ word) * 16777619u; };
    const auto& voices = s_bank->Voices();
    for (uint8_t slot = 0; slot < VoicePool::kCapacity; ++slot) {
        mix(voices.At(slot).id);
        mix(voices.At(slot).revision);
    }
    for (uint8_t t = 0; t < kNumTracks; ++t) {
        const auto* preset = s_bank->BoundPreset(t);
        mix(s_bank->At(t).preset_id);
        mix(preset ? preset->revision : 0);
    }
    return hash ? hash : 1;
}
bool BindSample(
    SamplePool& pool, SampleMemMgr& memory, uint8_t slot, uint16_t sample_id, uint8_t root_note) {
    if (slot >= kNumTracks || Busy() || !s_bank->HasVoices())
        return false;
    if (!sample_id) {
        ReleaseTrack(pool, memory, slot);
        PublishModSlots(slot);
        return true;
    }
    if (!pool.Find(sample_id))
        return false;
    if (!s_bank->CanBindVoice(slot))
        return false;
    auto* created = s_bank->Voices().Create();
    if (!created)
        return false;
    // Explicit Quick-Voice assignment creates a sound in the Pool first.
    // Replacing/unassigning the Track never destroys its previous sound.
    ReleaseTrack(pool, memory, slot);
    auto& ins = created->sound;
    auto& zone = ins.osc.zones[0];
    zone.sample_id = sample_id;
    zone.root_note = root_note;
    zone.flags = 0;
    zone.in_use = true;
    ins.mode = VoiceMode::Keyboard;
    ins.origin = VoiceOrigin::Built;
    s_bank->BindVoice(slot, created->id);  // a one-ref Preset binds the Quick Voice
    RefreshOwnership(pool);
    PublishModSlots(slot);
    return true;
}

const char* TrackName(uint8_t slot) {
    if (slot >= kNumTracks)
        return "";
    // A load in flight has not reached Commit, so the bank still holds the
    // PREVIOUS voice for this slot - naming that would be actively
    // misleading. The request's own path is the truth until Commit runs.
    if (!s_project_bank && TrackLoading(slot) && !s_key_assignment &&
        s_request.op != VOICE_OP_SET_PAD_SAMPLE)
        return Basename(s_request.path);
    // The bound Preset's name; the interim Preset carries its Voice's name.
    const auto* preset = s_bank->BoundPreset(slot);
    return preset ? preset->preset.name : "";
}

bool TrackIsKit(uint8_t slot) {
    const auto* preset = s_bank->BoundPreset(slot);
    return slot < kNumTracks && preset && preset->preset.type == PresetType::Drum &&
           s_bank->VoiceSoundAt(slot).origin != VoiceOrigin::None;
}

uint16_t BoundSample(uint8_t slot) {
    if (slot >= kNumTracks)
        return 0;
    const Voice& ins = s_bank->VoiceSoundAt(slot);
    // Only the unnamed full-keyboard Quick Voice represents a bare
    // sample binding. Named or edited maps must not masquerade as their
    // first sample in Track replacement/assignment flows.
    if (ins.origin != VoiceOrigin::Built || ins.mode != VoiceMode::Keyboard || ins.name[0])
        return 0;
    const auto& z = ins.osc.zones[0];
    if (!z.in_use || z.key_lo != 0 || z.key_hi != 127 || z.vel_lo != 1 || z.vel_hi != 127)
        return 0;
    for (uint8_t i = 1; i < kMaxZones; ++i)
        if (ins.osc.zones[i].in_use)
            return 0;
    return z.sample_id;
}

uint32_t ReclaimableBytes(SamplePool&, uint8_t) {
    return 0;  // Unassign/replacement retains the old Voice and its Samples.
}

uint8_t ResolveNote(
    uint8_t slot, uint8_t note, uint8_t velocity, VoiceTriggerParams* out, uint8_t max) {
    if (slot >= kNumTracks)
        return 0;
    if (s_bank->VoiceSoundAt(slot).origin == VoiceOrigin::None)
        return 0;
    return s_bank->ResolveNote(slot, note, velocity, s_loaded_resolver, out, max);
}

void PrepareSequencerVoices(SequencerVoiceMap& map, uint16_t tracks) {
    for (uint8_t track = 0; track < kNumTracks; ++track) {
        if (!(tracks & (1u << track)))
            continue;
        if (TrackLoading(track))
            map.Revoke(static_cast<uint16_t>(1u << track));
        else {
            const auto& source = s_bank->At(track);
            const auto* preset = s_bank->BoundPreset(track);
            if (!map.PrepareTrack(track,
                                  preset ? &preset->preset : nullptr,
                                  s_bank->HasVoices()
                                      ? SequencerVoiceMap::VoiceSource::Of(s_bank->Voices())
                                      : SequencerVoiceMap::VoiceSource{},
                                  s_loaded_resolver,
                                  source.arp,
                                  source.allocation))
                Log::PrintLine("PRESET: Track %u keys exceed %u; extra keys dropped",
                               (unsigned)track + 1u,
                               (unsigned)kMaxPresetKeys);
        }
    }
}

bool SetVoiceSoundFilter(uint8_t track, const VoiceSoundFilter& filter) {
    if (track >= kNumTracks || Busy() || !s_bank->Bound(track))
        return false;
    auto& ins = s_bank->Bound(track)->sound;
    const auto& old = ins.filter;
    if (old.type != filter.type || old.topology != filter.topology || old.slope != filter.slope ||
        old.drive != filter.drive || old.cutoff_hz != filter.cutoff_hz ||
        old.resonance != filter.resonance || old.keytrack != filter.keytrack ||
        old.env2_amount != filter.env2_amount) {
        if (ins.origin != VoiceOrigin::None)
            SoundUndo(TrackVoiceSlot(track)).Capture(ins);
        BumpKeyRevision(track);
    }
    ins.filter = filter;
    return true;
}

bool SetVoiceEnv(uint8_t track, const VoiceEnv& env) {
    if (track >= kNumTracks || Busy() || !s_bank->Bound(track))
        return false;
    const auto& old = s_bank->VoiceSoundAt(track).env[0];
    if (old.attack_s != env.attack_s || old.decay_s != env.decay_s || old.sustain != env.sustain ||
        old.release_s != env.release_s) {
        if (s_bank->VoiceSoundAt(track).origin != VoiceOrigin::None)
            SoundUndo(TrackVoiceSlot(track)).Capture(s_bank->VoiceSoundAt(track));
        BumpKeyRevision(track);
    }
    s_bank->Bound(track)->sound.env[0] = env;
    return true;
}

void PrepareLiveParams(uint8_t track, uint8_t layer, VoiceLiveParams& live) {
    if (track >= kNumTracks)
        return;
    live.layer = layer;
    // The Voice of the Preset ref this layer plays; the Track's first Voice when
    // the layer is out of range (a Preset-less Track still publishes layer 0).
    const auto* preset = s_bank->BoundPreset(track);
    const auto* record = preset && layer < preset->preset.count
                             ? s_bank->VoiceAtSlot(preset->preset.refs[layer].voice)
                             : nullptr;
    PrepareVoiceLive(record ? record->sound : s_bank->VoiceSoundAt(track), live);
}

const VoiceSoundFilter* GetVoiceSoundFilter(uint8_t track) {
    return track < kNumTracks ? &s_bank->VoiceSoundAt(track).filter : nullptr;
}

const VoiceEnv* GetVoiceEnv(uint8_t track) {
    return track < kNumTracks ? &s_bank->VoiceSoundAt(track).env[0] : nullptr;
}

const VoiceSoundFilter* VoiceFilterAt(uint8_t voice_slot) {
    const auto* record = s_bank->VoiceAtSlot(voice_slot);
    return record ? &record->sound.filter : nullptr;
}

const VoiceEnv* VoiceEnvAt(uint8_t voice_slot) {
    const auto* record = s_bank->VoiceAtSlot(voice_slot);
    return record ? &record->sound.env[0] : nullptr;
}

bool SetModSlot(uint8_t voice,
                uint32_t voice_id,
                uint32_t revision,
                uint8_t mod_slot_index,
                const ModSlot& value) {
    auto* record = FindVoice(voice, voice_id);
    if (!record || Busy() || mod_slot_index >= kMaxModSlots || !revision ||
        revision != record->revision)
        return false;
    if (!IsValidVoiceModSlot({value.source, value.dest, value.depth, value.curve, value.flags}))
        return false;
    if (record->sound.origin != VoiceOrigin::None)
        SoundUndo(voice).Capture(record->sound);
    record->sound.mod_slots[mod_slot_index] = value;
    BumpVoiceRevision(voice);
    PublishVoiceMods(voice);
    return true;
}

const ModSlot* GetModSlots(uint8_t slot, uint8_t layer) {
    if (slot >= kNumTracks || layer >= kMaxPresetRefs || !s_mod_store)
        return nullptr;
    auto& mailbox = s_mod_store->mailboxes[slot][layer];
    mailbox.AcquireLatest();
    return mailbox.ConsumerValue().data();
}

// --- Preset Pool (Voice/Preset roadmap Stage 6a) -----------------------------
// Main loop only. The callers (PresetSession) stop every Track a command moves
// and republish prepared maps afterwards; nothing here touches the callback.

const PresetPool* WorkingPresets() {
    return s_bank->HasPresets() ? &s_bank->Presets() : nullptr;
}
uint32_t TrackPresetId(uint8_t track) {
    return track < kNumTracks ? s_bank->At(track).preset_id : 0;
}
uint16_t PresetUsers(uint32_t preset_id) {
    return s_bank->PresetUsers(preset_id);
}
uint32_t PresetGeneration() {
    if (!s_bank->HasPresets())
        return 0;
    uint32_t hash = 2166136261u;  // FNV-1a over 32-bit words
    const auto mix = [&hash](uint32_t word) { hash = (hash ^ word) * 16777619u; };
    const auto& presets = s_bank->Presets();
    for (uint8_t slot = 0; slot < PresetPool::kCapacity; ++slot) {
        mix(presets.At(slot).id);
        mix(presets.At(slot).revision);
    }
    for (uint8_t t = 0; t < kNumTracks; ++t)
        mix(s_bank->At(t).preset_id);
    return hash ? hash : 1;
}
namespace {
// A Preset a Track plays changed: its prepared map, Voice binding and callback
// modulation table are all derived from it.
void PresetMoved(SamplePool& pool, uint16_t tracks) {
    for (uint8_t t = 0; t < kNumTracks; ++t) {
        if (!(tracks & (1u << t)))
            continue;
        PublishModSlots(t);
    }
    RefreshOwnership(pool);
}
PresetPool::Record* PresetAt(uint32_t id, uint32_t revision, uint8_t& error) {
    if (!s_bank->HasPresets()) {
        error = Protocol::PRESET_NO_MEMORY;
        return nullptr;
    }
    auto* record = s_bank->Presets().Find(id);
    if (!record) {
        error = Protocol::PRESET_STALE;
        return nullptr;
    }
    if (record->revision != revision) {
        error = Protocol::PRESET_STALE;
        return nullptr;
    }
    return record;
}
PresetPool::Record* PresetCreateRecord(uint8_t dest) {
    auto& presets = s_bank->Presets();
    return dest == kNoPreset ? presets.Create() : presets.CreateAt(dest);
}
}  // namespace

// Creates a Preset. `voice_slot` != kNoVoice builds the interim one-ref Preset
// from that Voice (type from its mode); otherwise an empty Preset of `type`.
// `name` overrides the generated name when non-empty. dest kNoPreset = first free.
uint8_t NewPreset(const char* name,
                  uint8_t voice_slot,
                  PresetType type,
                  uint8_t dest,
                  uint32_t& id_out,
                  bool bridge) {
    id_out = 0;
    if (!s_bank->HasPresets())
        return Protocol::PRESET_NO_MEMORY;
    const auto* voice = voice_slot == kNoVoice ? nullptr : s_bank->VoiceAtSlot(voice_slot);
    if (voice_slot != kNoVoice && !voice)
        return Protocol::PRESET_BAD_REF;
    if (dest == kNoPreset ? s_bank->Presets().Count() >= PresetPool::kCapacity
                          : (dest >= PresetPool::kCapacity || s_bank->Presets().At(dest).id))
        return dest == kNoPreset ? Protocol::PRESET_FULL : Protocol::PRESET_STALE;
    auto* record = PresetCreateRecord(dest);
    if (!record)
        return Protocol::PRESET_FULL;
    if (voice)
        FillOneRefPreset(record->preset, voice->sound, voice_slot, bridge);
    else
        record->preset.type = type;
    if (name && name[0])
        Protocol::detail::CopyWireString(record->preset.name, sizeof(record->preset.name), name);
    if (FlattenedKeyCount(record->preset, s_bank->Voices()) > kMaxPresetKeys) {
        s_bank->Presets().Remove(record->id);
        return Protocol::PRESET_TOO_MANY_KEYS;
    }
    id_out = record->id;
    return Protocol::PRESET_OK;
}
uint8_t DuplicatePreset(
    uint32_t id, uint32_t revision, const char* name, uint8_t dest, uint32_t& id_out) {
    id_out = 0;
    uint8_t error = Protocol::PRESET_OK;
    const auto* source = PresetAt(id, revision, error);
    if (!source)
        return error;
    if (dest == kNoPreset ? s_bank->Presets().Count() >= PresetPool::kCapacity
                          : (dest >= PresetPool::kCapacity || s_bank->Presets().At(dest).id))
        return dest == kNoPreset ? Protocol::PRESET_FULL : Protocol::PRESET_STALE;
    auto* record = PresetCreateRecord(dest);
    if (!record)
        return Protocol::PRESET_FULL;
    record->preset = source->preset;
    record->preset.flags = 0;  // a copy is the user's, never the bridge's
    Protocol::detail::CopyWireString(record->preset.name, sizeof(record->preset.name), name);
    id_out = record->id;
    return Protocol::PRESET_OK;
}
uint8_t RenamePreset(uint32_t id, uint32_t revision, const char* name) {
    uint8_t error = Protocol::PRESET_OK;
    auto* record = PresetAt(id, revision, error);
    if (!record)
        return error;
    Protocol::detail::CopyWireString(record->preset.name, sizeof(record->preset.name), name);
    record->preset.flags &= static_cast<uint8_t>(~kPresetFlagBridge);  // the user named it
    PresetPool::Changed(*record);
    return Protocol::PRESET_OK;
}
// Removes the Preset; the Tracks that played it become empty (reported through
// `tracks`). The caller stopped them first.
uint8_t RemovePreset(SamplePool& pool, uint32_t id, uint32_t revision, uint16_t& tracks) {
    tracks = 0;
    uint8_t error = Protocol::PRESET_OK;
    if (!PresetAt(id, revision, error))
        return error;
    tracks = s_bank->RemovePreset(id);
    PresetMoved(pool, tracks);
    return Protocol::PRESET_OK;
}
// id 0 unbinds the Track. Refuses a Preset whose flattened keys exceed the Track
// capacity (a Voice may have grown a zone since it was edited).
uint8_t AssignPreset(SamplePool& pool, uint8_t track, uint32_t id, uint32_t revision) {
    if (track >= kNumTracks)
        return Protocol::PRESET_STALE;
    if (!s_bank->HasPresets())
        return Protocol::PRESET_NO_MEMORY;
    if (id) {
        uint8_t error = Protocol::PRESET_OK;
        const auto* record = PresetAt(id, revision, error);
        if (!record)
            return error;
        if (FlattenedKeyCount(record->preset, s_bank->Voices()) > kMaxPresetKeys)
            return Protocol::PRESET_TOO_MANY_KEYS;
    }
    if (!s_bank->Assign(track, id))
        return Protocol::PRESET_STALE;
    PresetMoved(pool, static_cast<uint16_t>(1u << track));
    return Protocol::PRESET_OK;
}
namespace {
uint8_t EditPreset(
    SamplePool& pool, uint32_t id, uint32_t revision, uint16_t& tracks, const Preset& edited) {
    uint8_t error = Protocol::PRESET_OK;
    auto* record = PresetAt(id, revision, error);
    if (!record)
        return error;
    tracks = s_bank->PresetUsers(id);
    if (!PresetCheck::Valid(edited))
        return Protocol::PRESET_BAD_REF;
    // Refuse a stack that no longer flattens into a Track, never truncate it.
    if (FlattenedKeyCount(edited, s_bank->Voices()) > kMaxPresetKeys)
        return Protocol::PRESET_TOO_MANY_KEYS;
    record->preset = edited;
    record->preset.flags &= static_cast<uint8_t>(~kPresetFlagBridge);  // the user shaped it
    PresetPool::Changed(*record);
    PresetMoved(pool, tracks);
    return Protocol::PRESET_OK;
}
const Preset* PresetBody(uint32_t id) {
    const auto* record = s_bank->HasPresets() ? s_bank->Presets().Find(id) : nullptr;
    return record ? &record->preset : nullptr;
}
}  // namespace
// `index` == count appends; otherwise it replaces the row. The ref must name an
// occupied Voice slot.
uint8_t SetPresetRef(SamplePool& pool,
                     uint32_t id,
                     uint32_t revision,
                     uint8_t index,
                     const VoiceRef& ref,
                     uint16_t& tracks) {
    tracks = 0;
    uint8_t error = Protocol::PRESET_OK;
    if (!PresetAt(id, revision, error))
        return error;
    Preset edited = *PresetBody(id);
    if (index > edited.count || index >= kMaxPresetRefs || !PresetCheck::Ref(ref) ||
        !s_bank->VoiceAtSlot(ref.voice))
        return Protocol::PRESET_BAD_REF;
    if (index == edited.count)
        ++edited.count;
    edited.refs[index] = ref;
    return EditPreset(pool, id, revision, tracks, edited);
}
uint8_t RemovePresetRef(
    SamplePool& pool, uint32_t id, uint32_t revision, uint8_t index, uint16_t& tracks) {
    tracks = 0;
    uint8_t error = Protocol::PRESET_OK;
    if (!PresetAt(id, revision, error))
        return error;
    Preset edited = *PresetBody(id);
    if (!PresetRemoveRef(edited, index))
        return Protocol::PRESET_BAD_REF;
    return EditPreset(pool, id, revision, tracks, edited);
}
uint8_t SetPresetGlobals(SamplePool& pool,
                         uint32_t id,
                         uint32_t revision,
                         float master_volume,
                         int8_t transpose,
                         float effect_send,
                         uint16_t& tracks) {
    tracks = 0;
    uint8_t error = Protocol::PRESET_OK;
    if (!PresetAt(id, revision, error))
        return error;
    Preset edited = *PresetBody(id);
    edited.master_volume = master_volume;
    edited.transpose = transpose;
    edited.effect_send = effect_send;
    return EditPreset(pool, id, revision, tracks, edited);
}
uint8_t SetPresetType(
    SamplePool& pool, uint32_t id, uint32_t revision, PresetType type, uint16_t& tracks) {
    tracks = 0;
    uint8_t error = Protocol::PRESET_OK;
    if (!PresetAt(id, revision, error))
        return error;
    Preset edited = *PresetBody(id);
    edited.type = type;
    return EditPreset(pool, id, revision, tracks, edited);
}
// Removing a Voice clears every ref to it first (the UI asked). Returns the
// Tracks whose Preset changed so the caller can republish them.
// Tracks whose Preset has at least one ref to the Voice.
uint16_t VoiceUsers(uint32_t voice_id) {
    return s_bank->HasPresets() ? s_bank->References(voice_id) : uint16_t{0};
}
// The Voice behind these Tracks' Presets was replaced in place: refresh what
// derives from it (binding identity, callback modulation, sample ownership).
void TracksRebound(SamplePool& pool, uint16_t tracks) {
    PresetMoved(pool, tracks);
}
uint16_t ClearVoiceReferences(SamplePool& pool, uint8_t voice_slot) {
    if (!s_bank->HasPresets() || voice_slot >= VoicePool::kCapacity)
        return 0;
    uint16_t tracks = 0;
    for (uint8_t t = 0; t < kNumTracks; ++t)
        if (s_bank->Layers(t, voice_slot))
            tracks |= static_cast<uint16_t>(1u << t);
    s_bank->ClearVoiceRefs(voice_slot);
    PresetMoved(pool, tracks);
    return tracks;
}
bool ReadPreset(uint8_t slot, Protocol::PresetEditSyncMessage& out) {
    const auto* presets = WorkingPresets();
    if (!presets || slot >= PresetPool::kCapacity || !presets->At(slot).id)
        return false;
    const auto& record = presets->At(slot);
    const Preset& p = record.preset;
    out.id = record.id;
    out.revision = record.revision;
    out.slot = slot;
    out.type = static_cast<uint8_t>(p.type);
    out.count = p.count;
    out.tags = p.tags;
    out.transpose = p.transpose;
    out.master_volume = p.master_volume;
    out.effect_send = p.effect_send;
    Protocol::detail::CopyWireString(out.name, sizeof(out.name), p.name);
    for (uint8_t i = 0; i < p.count; ++i)
        out.refs[i] = Protocol::ToWire(p.refs[i]);
    return true;
}
// Drops a Preset the interim bridge made once no Track plays it, so rebinding a
// Track does not leak Preset slots before the Preset UI exists (6b).
bool DropOrphanInterimPreset(uint32_t id) {
    auto* record = s_bank->HasPresets() ? s_bank->Presets().Find(id) : nullptr;
    if (!record || s_bank->PresetUsers(id) || !Tracks::IsInterimPreset(*record))
        return false;
    return s_bank->Presets().Remove(id);
}
uint8_t TrackPresetSlot(uint8_t track) {
    const auto* presets = WorkingPresets();
    const uint8_t slot = presets ? presets->Slot(TrackPresetId(track)) : PresetPool::kCapacity;
    return slot < PresetPool::kCapacity ? slot : kNoPreset;
}
uint8_t PresetTypeOf(uint8_t track) {
    const auto* preset = s_bank->BoundPreset(track);
    return preset ? static_cast<uint8_t>(preset->preset.type) : 0;
}

}  // namespace SfzLoader
}  // namespace AudioEngine
}  // namespace WaveX
