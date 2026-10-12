#pragma once
#include "audio/preset_pool.hpp"
#include "audio/sequencer_voice_map.hpp"

// Target-side SFZ resident loader. Runtime work is cooperative: Begin() only
// accepts a request and Pump() performs at most one parse/probe/allocation/read
// step. FatFs and allocation never run in the audio callback.

#include "spi_protocol/protocol.h"

#include "mod_matrix.hpp"
#include "sample_edit_binding.hpp"
#include "sample_pool.hpp"
#include "snapshot_mailbox.hpp"
#include "voice.hpp"
#include "voice_manager.hpp"
#include "wxv/wxv.hpp"
#include <cstdint>

class SampleMemMgr;

namespace WaveX {
namespace AudioEngine {
namespace SfzLoader {

// Every imported sample is an ordinary Sample Pool entry, shared by path with
// other imports. Voice ownership retains dependencies independently of
// Track bindings. The engine supplies the Sample Pool/allocator; this service
// owns the foreground Voice Pool, Track references and load state machine.

// Construct foreground scratch after SDRAM bring-up; false leaves storage
// operations unavailable without touching external memory.
void Reset(bool document_available = true);
bool Begin(const WaveX::Protocol::VoiceOpMessage& request);
void Pump(SamplePool& pool, SampleMemMgr& memory, uint8_t* io_buffer, uint32_t io_buffer_bytes);
bool Busy();
// Project restore: private Voice/Track tables plus staged Sample records
// with borrowed live PCM retained. Busy() covers the entire lease; normal
// Pump/Begin cannot touch it. Queries keep reporting live state. The caller
// freezes edits, owns candidate storage and drives only PumpProjectLoad. No editor undo,
// revision or callback modulation state changes until FinishProjectLoad(true).
enum class SampleMetadataAuthority { ProjectSnapshot, AssetSidecar };
bool BeginProjectLoad(Tracks& candidate,
                      SampleMetadataAuthority metadata = SampleMetadataAuthority::ProjectSnapshot,
                      bool retain_voices = false);
bool ProjectLoadActive();
// Loads one Project table entry into the candidate Pool at that same slot number.
bool BeginProjectVoice(const char* path, uint8_t slot);
uint32_t ProjectVoiceId();
void RefreshProjectOwnership(SamplePool& pool);
bool BeginVoiceSnapshot(uint32_t id, const char* destination);
bool BeginProjectTrack(uint8_t track, const char* path);
bool ProjectTrackBusy();
uint8_t ProjectTrackError();
void PumpProjectLoad(SamplePool&, SampleMemMgr&, uint8_t* io, uint32_t bytes);
void CancelProjectTrack(SamplePool&, SampleMemMgr&);
// Project 4.0 (Stage 7c): the sounds are installed first (a Bank's Replace complete
// set), then the Project's Track records land on the live Tracks: the Preset each
// binds by slot number, its allocation override, Arp and MIDI settings. Every
// Track must be stopped and no load active. Refuses, changing nothing, when a
// bound Preset slot holds no Preset. Republishes callback modulation and bumps the
// Track revisions the way a Project commit always did.
struct ProjectTrackState {
    uint8_t preset_slot = kNoPreset;
    Allocation::Override allocation;
    Arp::Config arp;
    uint8_t midi_in = Protocol::TRACK_MIDI_IN_OMNI;
    uint8_t poly_limit = 0, priority = 0;
    bool program_change = true;
};
bool ApplyProjectTracks(SamplePool& pool, const ProjectTrackState (&tracks)[kNumTracks]);
// Digest of everything the Project's sounds comprise that an edit can change: every
// Voice and Preset slot's identity and revision, and the edit fields of every
// sample a Voice uses. Equal digests mean nothing was edited in between.
uint32_t SoundsEditToken(SamplePool& pool);
// The same for the Tracks' own records: Preset binding, allocation override, Arp
// and MIDI settings.
uint32_t TracksEditToken();
// Commit only after every dependency loads and the engine's audio stop fence.
// Keep notes/transport gated until Pool commit, Track commit and publication
// of all prepared voice maps finish. A failed/cancelled session cannot commit.
// Abort requires CancelProjectTrack first, then caller rolls back staged PCM.
bool FinishProjectLoad(bool commit);
// Stages one decoded WXV document under the private lease for `track` of the
// candidate; Bank import uses it through BeginProjectDocumentAt/Probe below.
bool BeginProjectDocument(uint8_t track, const Wxv::VoiceFile& document);
// Bank import (architecture.md §5.3) under the same private lease, begun with
// BeginProjectLoad(..., retain_voices = true). DocumentAt stages one
// decoded Voice into a chosen empty candidate Voice Pool slot and binds no Track.
// FinishPoolImport publishes the candidate Voice and Preset Pools and, for the
// retargeted Tracks only, their Preset binding and a fresh binding revision,
// after the caller has stopped those Tracks. The caller edits the candidate's
// Preset Pool (Bank Presets are written into it keeping any existing record's
// identity) before the commit.
bool BeginProjectDocumentAt(const Wxv::VoiceFile& document, uint8_t slot);
bool FinishPoolImport(bool commit, const VoiceSlotMask& slots, uint16_t retargeted);
// Import preflight under the same lease: reads one WAV header per pump for a
// document and changes no Pool, Track or memory. When ProjectTrackBusy() ends,
// ForEachProbedSample visits each distinct dependency with its resident bytes
// and whether the candidate Pool already holds it; ProbedMissingOrInvalid
// reports files that would refuse the load.
bool BeginProjectDocumentProbe(const Wxv::VoiceFile& document);
using ProbedSampleVisitor = void (*)(void* context,
                                     const char* path,
                                     uint32_t bytes,
                                     bool resident);
void ForEachProbedSample(void* context, ProbedSampleVisitor visit);
bool ProbedMissingOrInvalid();
// Sample memory a load may use, after the shared load reserve. Same formula
// the loader applies to each Voice, without reclaiming any Track's PCM.
uint32_t FreeSampleBytes(SampleMemMgr& memory);
// Replace complete set (architecture.md §5.3). `keep` lists path hashes of
// samples the incoming set already uses; they stay resident throughout.
// ReclaimableWorkingSet estimates what releasing every working sound frees.
// ClearWorkingSet, with every Track already stopped and no load active,
// removes every working Voice, recording the Pool slot of each Track's Voice,
// then frees samples nothing else retains (pins, leases and retired voices
// hold theirs). Tracks keep their Presets and Presets keep their refs, which
// name Voice slots, until the import installs the Bank's Presets over them.
// ReleaseUnownedSamples later frees
// kept samples that no loaded sound adopted.
uint64_t ReclaimableWorkingSet(SamplePool& pool,
                               const uint32_t* keep,
                               uint16_t keep_count,
                               uint16_t& records);
bool ClearWorkingSet(SamplePool& pool,
                     SampleMemMgr& memory,
                     const uint32_t* keep,
                     uint16_t keep_count,
                     uint8_t (&track_slots)[kNumTracks]);
// Clear all sounds (Voice/Preset roadmap Stage 8a, decision 23): unbinds every Track,
// then empties every Preset slot and every Voice slot. Every Track must already be
// stopped and no load active; false (nothing changed) otherwise. Samples stay
// resident: only their Voice ownership is released, so those no Voice uses become
// Releasable() and Unload remains the user's explicit choice.
bool ClearAllSounds(SamplePool& pool);
// Boot defaults (Stage 8b, decision 22): Voices 1-4 are Init Saw, Init Square, Init
// Triangle and Init Sine over the ROM waveforms (the caller registered the tables), Presets
// 1-4 each wrap the same-numbered Voice, and Track 1 binds Preset 1. Only an empty session
// takes them: false (nothing changed) when any Voice or Preset exists, a load is active or
// a table is missing from the Pool. The result is the clean baseline of the Project's
// unsaved-changes digests, so the caller must not baseline before it.
bool InstallInitSounds(SamplePool& pool, SampleMemMgr& memory);
void ReleaseUnownedSamples(SamplePool& pool,
                           SampleMemMgr& memory,
                           const uint32_t* keep,
                           uint16_t keep_count);
// Preflight a working Voice (by identity) into an in-memory WXV snapshot, without
// a temporary standalone file, so a Voice can be written to a Bank (Save as
// Bank). The caller serializes all edits until its borrowed document is no
// longer used.
bool BeginBankSnapshotId(uint32_t id);
const Wxv::VoiceFile& BankSnapshot();
// Project-owned WXV copy. Uses normal sample admission, but does not rename
// the live Voice, apply its undo point, or emit an editor completion.
// Parent directory must already exist; destination is never overwritten.
bool BeginProjectSnapshot(uint8_t track, const char* destination);
uint8_t ProjectSnapshotError();  // meaningful after Busy() becomes false
// Voice-slot addressing (protocol 24): the zone of the Voice at `voice` whose
// boot-scoped id is `voice_id`. A stale id reads and replaces nothing.
bool ReadSampleEditBinding(uint8_t voice, uint32_t voice_id, uint8_t zone, SampleEditBinding& out);
bool ReplaceSampleEditBinding(SamplePool& pool,
                              uint8_t voice,
                              uint32_t voice_id,
                              uint8_t zone,
                              const SampleEditBinding& expected,
                              const Zone& replacement,
                              bool edited);
// Returns true only for a newly applied edit; caller republishes all LinkedTracks.
// The Voice editors address a Voice slot plus its boot-scoped id (protocol 24).
// A reply for a stale address answers valid = 0; a mutation for one is refused.
WaveX::Protocol::VoiceOscSyncMessage ReadOscState(uint8_t voice, uint32_t voice_id);
WaveX::Protocol::VoiceEditSyncMessage ReadEditState(uint8_t voice, uint32_t voice_id);
Allocation::Override TrackAllocation(uint8_t track);
// `scope` ALLOC_SOUND reads the Voice (track must be 0); ALLOC_TRACK reads the
// Track's override (voice and voice_id must be 0 / 0).
WaveX::Protocol::AllocationSyncMessage ReadAllocationState(uint8_t scope,
                                                           uint8_t track,
                                                           uint8_t voice,
                                                           uint32_t voice_id);
bool OnAllocationOp(const WaveX::Protocol::AllocationOpMessage& request);
bool OnEditOp(const WaveX::Protocol::VoiceEditOpMessage& request);
WaveX::Protocol::VoiceArpSyncMessage ReadArpState(uint8_t track);
bool OnArpOp(const WaveX::Protocol::VoiceArpOpMessage& request, bool external_busy = false);
bool OnLfoOp(const WaveX::Protocol::VoiceLfoOpMessage& request);
WaveX::Protocol::VoiceLfoSyncMessage ReadLfoState(uint8_t voice, uint32_t voice_id);
bool OnModOp(const WaveX::Protocol::VoiceModOpMessage& request);
WaveX::Protocol::VoiceModSyncMessage ReadModState(uint8_t voice, uint32_t voice_id);
bool OnOscOp(const WaveX::Protocol::VoiceOscOpMessage& request);
bool OnKeyMapOp(const WaveX::Protocol::VoiceKeyMapOpMessage& request);
bool OnPadSoundOp(const WaveX::Protocol::VoicePadSoundOpMessage& request);
void OnTrackStateRequest(const WaveX::Protocol::TrackStateRequest& request);
void PumpEditorReply();  // retained pad-map reply; main loop only
bool TrackLoading(uint8_t track);
// A load or PCM-replacing edit waits for the callback to stop the voices it would
// release. VoiceStopMask() lists those Tracks (every Track that plays the Voice;
// none for an unassigned Voice, whose stop is then immediate). The engine asks
// the callback to stop them and calls ConfirmVoicesStopped() on the ack.
bool VoiceStopPending();
uint16_t VoiceStopMask();
void ConfirmVoicesStopped(SamplePool& pool, SampleMemMgr& memory);

// Boot compatibility: runs the same cooperative state machine to completion
// before audio starts. request_id 0 suppresses frontend status messages.
bool Load(const char* path,
          uint8_t track,
          SamplePool& pool,
          SampleMemMgr& memory,
          uint8_t* io_buffer,
          uint32_t io_buffer_bytes);

// True when Track `track` holds ANY Voice - imported from an .sfz or built
// on-device by BindSample() - i.e. when a note on it can resolve at all.
bool TrackLoaded(uint8_t track);

// The Tracks are the one note-resolution path (roadmap Phase 2.5 item 1): a
// bare sample bound to a Track is a one-zone Voice in it, not a second
// registry beside it. Its zone spans the whole keyboard, pitch-tracks from
// `root_note`, and takes filter/ADSR from the live params at trigger
// (ZONE_FLAG_LIVE_FILTER_ENV) - exactly what the retired bare-WAV note path
// did, now as editable zone state rather than constants in the note path.
//
// sample_id is a Pool id. sample_id 0 unbinds. Whatever the Track held -
// a bare sample or an import - is released: its Pool refs are dropped and
// any sample nobody else holds is freed, which is why the CALLER must have
// stopped the Track's voices first (the engine's per-track barrier). Keeps
// the Track's mod slots either way; a bind is not an edit of them.
// Foreground identity APIs. Callers stop the destination Track before Assign.
// Removing is allowed only for an unassigned sound with the expected revision.
// Create and Duplicate place the sound in `slot`, which must be empty, or the
// first free slot for kNoVoice. Move exchanges two slots; no Track changes
// sound, so no stop is needed. Rename bumps the sound's revision.
const VoicePool* WorkingVoices();
// The Track's first Voice: its boot-scoped id (0 = none) and Voice Pool slot (0xFF = none).
uint32_t TrackVoiceId(uint8_t track);
uint8_t TrackVoiceSlot(uint8_t track);
// Tracks that play the Track's first Voice (or just `track` when it has none).
uint16_t LinkedTracks(uint8_t track);
// Tracks, and per Track the Preset refs (bit i = ref i), that play the Voice at
// Voice Pool slot `slot`. Both are empty for an unassigned Voice.
uint16_t VoiceTracks(uint8_t slot);
// The Voice Pool slot each ref of the Track's Preset names, in order; returns the ref count.
uint8_t TrackRefVoices(uint8_t track, uint8_t (&slots)[kMaxPresetRefs]);
uint8_t VoiceLayers(uint8_t slot, uint8_t track);
// Preset refs (layers) of linked Track `track` that play the first Voice of Track
// `edited`; bit i = ref i. At least layer 0 for the edited Track itself.
uint8_t LinkedLayers(uint8_t edited, uint8_t track);
uint8_t TrackLayers(uint8_t track);  // every ref of the Track's Preset (bit i = ref i)
// A Track binds a Preset, never a Voice: AssignVoice (id 0 unbinds) gives the
// Track a one-ref Preset named after the Voice (Tracks::BindVoice, the Stage 6a
// bridge), rewriting the Track's own unedited bridge Preset when it has one.
bool AssignVoice(SamplePool& pool, uint8_t track, uint32_t id, uint32_t revision);
uint32_t CreateVoice(SamplePool& pool, const char* name, VoiceMode mode, uint8_t slot = kNoVoice);
uint32_t DuplicateVoice(
    SamplePool& pool, uint32_t id, uint32_t revision, const char* name, uint8_t slot = kNoVoice);
bool RemoveVoice(SamplePool& pool,
                 SampleMemMgr& memory,
                 uint32_t id,
                 uint32_t revision,
                 bool keep_preset_refs = false);
bool MoveVoice(SamplePool& pool, uint32_t id, uint32_t revision, uint8_t slot);
bool RenameVoice(uint32_t id, uint32_t revision, const char* name);
// Digest of every Pool slot's identity and revision and every Track's Preset;
// the Pool view compares it to decide whether its cached pages are current.
uint32_t PoolGeneration();
bool BindSample(SamplePool& pool,
                SampleMemMgr& memory,
                uint8_t track,
                uint16_t sample_id,
                uint8_t root_note = 60);
// Bytes the Pool would free if `track` released what it holds: samples only
// this Track references and the user did not pin.
uint32_t ReclaimableBytes(SamplePool& pool, uint8_t track);
// Bare-sample id only for an unnamed, one-zone, full-range Quick Voice;
// named, sparse or split keyboard maps and drum Voices return 0.
uint16_t BoundSample(uint8_t track);

// Display name for what Track `track` holds: an import's .sfz basename, or - while
// that import is still loading - the basename of the request in flight, so
// the UI can name a Voice before Commit stamps it. Never null; empty when
// the Track holds nothing, or holds a Built voice whose name is the
// bound sample's own metadata and already known to the frontend.
const char* TrackName(uint8_t track);
// True when the Voice bound to the Track is a kit (VoiceMode::Drum). Main loop only.
bool TrackIsKit(uint8_t track);
// A Pool sample is going away (the user unloaded it): drop every zone on
// every Track that names it (and the Track's binding if that empties it), so
// no note resolves to a freed block. The engine calls this before it
// releases the memory.

// The one resolver, over the Pool, registered by the engine because the
// allocator that turns a handle into a pointer lives there.
void SetLoadedSampleResolver(const SampleResolver& resolver);

// Filter/envelope come from the Track's Voice (or a zone that
// overrides it), so this takes no engine state.
uint8_t ResolveNote(
    uint8_t track, uint8_t note, uint8_t velocity, VoiceTriggerParams* out, uint8_t max);

// Main-loop only: publish complete prepared zones, excluding loading Tracks.
void PrepareSequencerVoices(SequencerVoiceMap& map, uint16_t tracks = 0xFFFFu);

// Voice-level filter and envelope (track-and-patch-model.md §3.2) -
// the defaults every zone follows unless it sets ZONE_FLAG_OWN_FILTER_ENV.
// Main-loop only, like every other Tracks mutation here. These are what the
// Voice page's Filter and Env tabs edit, per Track, which is why they
// take a track rather than writing one engine-wide value.
bool SetVoiceSoundFilter(uint8_t track, const VoiceSoundFilter& filter);
bool SetVoiceEnv(uint8_t track, const VoiceEnv& env);
const VoiceSoundFilter* GetVoiceSoundFilter(uint8_t track);
const VoiceEnv* GetVoiceEnv(uint8_t track);
// The same for the Voice at Voice Pool slot `voice_slot` (null when empty).
const VoiceSoundFilter* VoiceFilterAt(uint8_t voice_slot);
const VoiceEnv* VoiceEnvAt(uint8_t voice_slot);
// `layer` is the Preset ref (0-7) whose Voice the values describe.
void PrepareLiveParams(uint8_t track, uint8_t layer, VoiceLiveParams& live);

// Modulation matrix (param-locks-and-modulation.md §9 stage 4). Main-loop
// context only (message dispatch) - mirrors every other Tracks
// mutation in this file. Out-of-range track/mod_slot_index is a no-op
// returning false.
//
// GetModSlots is callback-only: it acquires a complete table into private
// callback storage, independent of the main-loop Voice record. A
// published edit never mutates a table currently being evaluated. Reset()
// initializes these mailboxes before audio starts.
// Voice-addressed (slot, id, expected revision); a stale address changes nothing.
bool SetModSlot(uint8_t voice,
                uint32_t voice_id,
                uint32_t revision,
                uint8_t mod_slot_index,
                const ModSlot& value);
// Modulation tables are keyed by (Track, layer) like live params: layer is the
// Preset ref (0-7), and each layer uses its own Voice's mod slots. The returned
// table stays valid until the next GetModSlots call for the same (Track, layer).
const ModSlot* GetModSlots(uint8_t track, uint8_t layer = 0);

// The 128 callback modulation mailboxes (about 20 KB). Too large for internal
// SRAM, so the engine places them in its SDRAM allocation and binds them once;
// host tests use an internal instance. Unbound, GetModSlots returns null.
using ModTable = std::array<ModSlot, kMaxModSlots>;
struct ModTableStorage {
    SnapshotMailbox<ModTable> mailboxes[kNumTracks][kMaxPresetRefs];
};
void BindModStorage(ModTableStorage* storage);

// Track settings (track-and-patch-model.md §2.1). Main-loop only, same as
// every other Tracks mutation here. Each setter rejects an out-of-range
// track or value and returns false rather than clamping, so a malformed
// MSG_TRACK_OP is visible instead of silently landing on Track 0.
//
// midi_in routes notes and enabled Program Changes; poly_limit/priority
// remain stored pending the measured allocation policy.
bool SetTrackMidiIn(uint8_t track, uint8_t midi_in);  // TrackMidiIn encoding
uint8_t TrackMidiIn(uint8_t track);
bool SetTrackPolyLimit(uint8_t track, uint8_t limit);  // legacy metadata only
uint8_t TrackPolyLimit(uint8_t track);
bool SetTrackPriority(uint8_t track, uint8_t priority);
uint8_t TrackPriority(uint8_t track);
bool SetTrackProgramChange(uint8_t track, bool enabled);
bool TrackProgramChange(uint8_t track);

// Which Tracks hear a note-on that arrived on MIDI `channel` (0-based)?
// Fan-out: several Tracks listening on one channel is a layer (§2.2).
// Writes up to `max` indices, returns the count.
uint8_t TracksForMidiChannel(uint8_t channel, uint8_t* out, uint8_t max);

// --- Preset Pool (Voice/Preset roadmap Stage 6a) -----------------------------
// A Track binds a Preset (Tracks always use Presets); a Preset names Voices by
// Voice Pool slot. Main loop only; the callers stop the Tracks a command moves
// and republish prepared maps. Results are Protocol::PresetError values.
const PresetPool* WorkingPresets();
uint32_t TrackPresetId(uint8_t track);
uint8_t TrackPresetSlot(uint8_t track);  // kNoPreset when the Track binds none
uint8_t PresetTypeOf(uint8_t track);     // Protocol::PresetTypeWire of the bound Preset
uint16_t PresetUsers(uint32_t preset_id);
uint32_t PresetGeneration();
// voice_slot != kNoVoice: the interim one-ref Preset from that Voice; otherwise
// an empty Preset of `type`. A non-empty `name` overrides the generated one.
// dest kNoPreset = first free slot.
// `bridge` marks the Preset as the Stage 6a bridge's (see kPresetFlagBridge).
uint8_t NewPreset(const char* name,
                  uint8_t voice_slot,
                  PresetType type,
                  uint8_t dest,
                  uint32_t& id_out,
                  bool bridge = false);
uint8_t DuplicatePreset(
    uint32_t id, uint32_t revision, const char* name, uint8_t dest, uint32_t& id_out);
uint8_t RenamePreset(uint32_t id, uint32_t revision, const char* name);
uint8_t RemovePreset(SamplePool& pool, uint32_t id, uint32_t revision, uint16_t& tracks);
// id 0 unbinds. Refuses a Preset whose flattened keys exceed kMaxPresetKeys.
uint8_t AssignPreset(SamplePool& pool, uint8_t track, uint32_t id, uint32_t revision);
uint8_t SetPresetRef(SamplePool& pool,
                     uint32_t id,
                     uint32_t revision,
                     uint8_t index,
                     const VoiceRef& ref,
                     uint16_t& tracks);
uint8_t RemovePresetRef(
    SamplePool& pool, uint32_t id, uint32_t revision, uint8_t index, uint16_t& tracks);
uint8_t SetPresetGlobals(SamplePool& pool,
                         uint32_t id,
                         uint32_t revision,
                         float master_volume,
                         int8_t transpose,
                         float effect_send,
                         uint16_t& tracks);
uint8_t SetPresetType(
    SamplePool& pool, uint32_t id, uint32_t revision, PresetType type, uint16_t& tracks);
// Clears every Preset ref to Voice `voice_slot`; returns the Tracks that changed.
uint16_t ClearVoiceReferences(SamplePool& pool, uint8_t voice_slot);
// Tracks whose Preset has at least one ref to the Voice (the Voice Pool view's Track mask).
uint16_t VoiceUsers(uint32_t voice_id);
void TracksRebound(SamplePool& pool, uint16_t tracks);
bool ReadPreset(uint8_t slot, WaveX::Protocol::PresetEditSyncMessage& out);
// Removes an interim (bridge-made or empty) Preset no Track plays any more.
bool DropOrphanInterimPreset(uint32_t id);

}  // namespace SfzLoader
}  // namespace AudioEngine
}  // namespace WaveX
