#pragma once

#include "config/logging_config.h"

#include "../config.hpp"
#include "stop_state.hpp"
#include "storage/storage_arbiter.hpp"
#include <cstdint>
#if WAVEX_AUDIO_ENGINE_ENABLED

#include "daisy_seed.h"
#include "spi_protocol/protocol.h"

#include "sequencer/sequencer_context.hpp"

namespace WaveX {
namespace AudioEngine {

struct BlockMeters {
    float rmsL;
    float rmsR;
    float peakL;
    float peakR;
};

enum class AudioOutputMode : uint8_t {
    StereoSAI1 = 2,
    VoiceSAI2 = 8,
};

void Init(daisy::DaisySeed& hw, float sample_rate, bool sdram_available);
void Callback(daisy::AudioHandle::InputBuffer in,
              daisy::AudioHandle::OutputBuffer out,
              size_t size);

void OnRecordOp(const WaveX::Protocol::RecordOpMessage& request);
void PumpRecording();
void PumpSaveRecovery();  // mount-time recovery of interrupted saves (save_recovery.hpp)

// Control/message hook APIs
void OnControlChange(const WaveX::Protocol::ControlChangeMessage& m);

/// Applies one mixer control change (MSG_MIX_OP). Main loop only: it writes
/// the track table the audio callback reads, and every field is a single
/// aligned word, so a change lands whole on the next block.
void OnMixStateRequest(const WaveX::Protocol::MixStateRequest& request);
void OnMixOp(const WaveX::Protocol::MixOpMessage& m);
void OnTrackOp(const WaveX::Protocol::TrackOpMessage& m);
void OnNoteOn(const WaveX::Protocol::NoteMessage& m);
void OnNoteOff(const WaveX::Protocol::NoteMessage& m);
void OnSampleCtrl(const WaveX::Protocol::SampleCtrlMessage& m);
// Waveform envelope (roadmap 1.5.5 item 2). OnEnvelopeReq only accepts the
// request - measuring a min/max envelope touches every sample in the window,
// which is ~16 M reads for a three-minute stereo file and would stall the main
// loop past the ring's headroom if it ran here. PumpEnvelopeJob does the work
// in budgeted slices from the main loop and sends each chunk as it is
// measured; a new request replaces whatever was in flight.
void OnEnvelopeReq(const WaveX::Protocol::EnvelopeReqMessage& m);
void PumpEnvelopeJob();
void OnSampleLoad(const WaveX::Protocol::SampleLoadMessage& sl, uint32_t request_id = 0);
void PumpSampleLoad();
bool SampleLoadBusy();
void GetSampleMemStatus(WaveX::Protocol::SampleMemStatusMessage& out);
// The heartbeat's sample memory figures. Main loop only (walks the pool).
void FillHeartbeatSampleMem(WaveX::Protocol::HeartbeatMessage& out);

// SFZ v1 boot importer. Parses and loads one resident voice into `slot`
// from the main loop before StartAudio(); false is non-fatal (missing/invalid
// file, unsupported WAV, or RAM budget refusal). Runtime rebinding and UI are
// deliberately outside the narrow first slice.
bool LoadSfzVoice(const char* path, uint8_t slot);
void OnTrackStateRequest(const WaveX::Protocol::TrackStateRequest& request);
void OnAllocationOp(const WaveX::Protocol::AllocationOpMessage& request);
void OnEditOp(const WaveX::Protocol::VoiceEditOpMessage& request);
void OnGlobalLfoOp(const WaveX::Protocol::GlobalLfoOpMessage&);
void OnArpOp(const WaveX::Protocol::VoiceArpOpMessage& request);
void OnLfoOp(const WaveX::Protocol::VoiceLfoOpMessage& request);
void OnModOp(const WaveX::Protocol::VoiceModOpMessage& request);
void OnOscOp(const WaveX::Protocol::VoiceOscOpMessage& request);
void OnKeyMapOp(const WaveX::Protocol::VoiceKeyMapOpMessage& request);
void OnPadSoundOp(const WaveX::Protocol::VoicePadSoundOpMessage& request);
void OnVoiceOp(const WaveX::Protocol::VoiceOpMessage& request);
void PumpVoiceLoad();

// Meter helpers
void GetMeters(BlockMeters& out);

// Non-destructive playback edit for the streaming audition (frames, absolute,
// at the file's own rate). The backend clamps: start <= loop_start <
// loop_end <= end, with 0 meaning "to the end" for end_frame and loop_end. A
// loop shorter than 256 frames is refused rather than allowed to re-seek every
// pass and starve the ring - the frontend cannot know that limit.
// fade_in_ms / fade_out_ms are the playback-time region fades (roadmap 1.5.6
// item 3): a region that starts mid-waveform starts on a step, and a step is a
// click. Clamped to the region length here, since only the backend knows what
// the region ended up being after its own clamping.
void OnSampleSeam(const WaveX::Protocol::SampleSeamRequest& request);
void SetEditParams(uint16_t sample_id,
                   bool loop_enabled,
                   int16_t gain_db_x10,
                   uint32_t start_frame,
                   uint32_t end_frame,
                   uint32_t loop_start_frame,
                   uint32_t loop_end_frame,
                   uint16_t fade_in_ms,
                   uint16_t fade_out_ms,
                   uint8_t loop_crossfade_ms = 0,
                   uint8_t channel_mode = WaveX::Protocol::SAMPLE_CH_AS_RECORDED);

// Read position of the streaming audition within its region, in frames.
// Runs ahead of the audible position by the ring + filled SD slots (~42 ms):
// fine for a progress bar, not a playhead. False when nothing is open.
bool GetPlaybackPosition(uint32_t& frames_played, uint32_t& region_frames);

// Silence inserted between loop passes of the streaming audition, in ms.
// A property of the current audition rather than of the sample: the browser
// asks for a gap so a short file does not read as a drone, the editor asks
// for none so the loop seam is heard as it will actually play.
void SetLoopGapMs(uint16_t gap_ms);

// Which loaded sample plays on `slot` (0..15, MSG_NOTE_ON's channel & 0x0F -
// param-locks-and-modulation.md's slot numbering). Binds it as a one-zone
// Voice in SfzLoader's bank (SfzLoader::BindSample) - the same
// resolution path an .sfz import uses, so there is no separate bare-sample
// note path any more (roadmap Phase 2.5 item 1). sample_id 0 clears that
// slot's binding, so its note-on drops rather than falling back to any other
// channel's or the most-recently-loaded sample. Refused with a log line when
// the slot holds an SFZ import (see BindSample for why).
void SelectSample(uint16_t sample_id, uint8_t slot);
uint16_t SelectedSample(uint8_t slot);

// Queues backend-authoritative state for one Track (0..15), or every Track
// when `track` is 0xFF. The result covers both a bare selected sample and an
// imported SFZ Voice, which the ESP32 cannot derive from sample metadata.
// Queues rather than sends: PumpTrackBinding does the sending.
void PushTrackBinding(uint8_t track);
// One window of the Sample Pool (MSG_SAMPLE_META_PAGE_REQ -> _PAGE): built
// and sent as one frame; kept pending and retried from PumpTrackBinding()
// when the TX queue is full, so the page is delayed rather than lost.
void RequestSampleMetaPage(uint16_t first, uint8_t count);

// Drains a bounded number of queued Track-binding replies onto the link.
// Main loop only; see the TX queue depth note on s_track_binding_pending.
void PumpTrackBinding();

// Republishes the voice map for Tracks whose Voice filter or envelope a
// control change edited, once per pass however many CCs arrived. Main loop only.
void PumpControlEdits();

// Frees a loaded sample's RAM, stopping any voice sounding from it first.
// True when freed now; false when refused (id 0, not loaded, in use) or still
// waiting for the callback's stop, which completes from the main loop later.
// Either way a completed unload reports the resident set to the frontend.
bool UnloadSample(uint16_t sample_id);

// Re-sends the per-sample record. sample_id 0 means every loaded sample.
void PushAllSampleMeta(uint16_t sample_id);

// WAV playback control
bool OpenWav(const char* path);
// SD-backed audition; leaves all Track bindings intact.
bool AuditionSample(uint16_t sample_id);
void CloseWav();
void PumpWavIO();
bool IsWavPlaying();
bool ShouldPumpWavIO();   // Adaptive polling helper
bool IsPrebufferReady();  // Check if pre-buffering is complete

// Performance monitoring
void GetIOStats(uint32_t& count, uint32_t& max_duration, uint32_t& last_duration);

// Audio callbacks executed since boot. Advances at sample_rate/block_size
// (1 kHz here) whenever the SAI DMA is running, independent of the main loop.
uint32_t GetCallbackBlocks();
// Sequencer-context counters (roadmap 2.S; sequencer-context §8). Reset is
// applied by each counter's writer at its next run, not immediately.
WaveX::Sequencer::ContextCounters GetSequencerContextCounters();
void ResetSequencerContextCounters();
void TakeMidiDiagnostics(WaveX::Protocol::DiagPushMessage& out);

// Lowest ring-buffer occupancy (frames) seen since the previous call, sampled
// per audio callback. Reading resets it. Ring capacity is 2048 frames / ~42 ms.
uint32_t TakeRingLowWater();

// True once if playback stopped for a storage reason (card removed, or reads
// failing past recovery) rather than a user request. Reading clears it. The
// frontend must be told, or it stays in audition mode over a dead card.
bool TakePlaybackAborted();
void MarkPlaybackAborted();

// Failed SD reads and the last FatFS result code. Counted separately from
// GetIOStats()'s count, which only tracks successful reads.
void GetIOErrors(uint32_t& errors, uint32_t& last_result);

// SD read throughput and latency for the interval since the previous call.
// Reading RESETS the accumulators, so each report describes its own interval
// rather than the whole run - which is what makes a degradation visible.
void TakeIOThroughput(
    uint32_t& bytes, uint32_t& reads, uint32_t& avg_us, uint32_t& min_us, uint32_t& max_us);

// Ring pushes, discarded passes and underrun episodes for the interval since
// the previous call. Reading RESETS them. Discards deserve their own counter:
// skip-without-consume is how two separate playback stalls began, and it is
// invisible in every other figure - the ring simply stops filling.
void TakeStreamCounters(uint32_t& pushes, uint32_t& discards, uint32_t& underruns);

// Streaming telemetry (see WAVEX_DAISY_STREAM_DEBUG in hardware_config.h).
void GetStreamDebug(uint32_t& prebuf_filled,
                    uint32_t& prebuf_target,
                    uint32_t& wav_sample_rate,
                    uint8_t& wav_channels,
                    uint8_t& wav_bits);
void GetStreamDiscardDebug(uint32_t& free_frames,
                           uint32_t& want_frames,
                           uint32_t& resampled,
                           uint32_t& pushes);
void SetOutputMode(AudioOutputMode mode);
AudioOutputMode GetOutputMode();
uint32_t GetOutputChannelCount();
void GetDwtStats(uint32_t& callback_cycles, uint32_t& io_cycles);

// CPU load monitoring (audio processing performance)
float GetAvgCpuLoad();     // Smoothed fraction of block budget; >1 is overload
float GetMinCpuLoad();     // Minimum fraction of block budget, last 1-2 s
float GetMaxCpuLoad();     // Maximum fraction, last 1-2 s; not clamped at 1
float GetBlockPeriodMs();  // Block period in milliseconds

// Underrun monitoring (called from main loop to avoid blocking audio)
void CheckAndLogUnderruns();

// Stage A CV flush (roadmap item 5): performs the blocking MCP4728 I2C
// write for CV values staged at the control tick. Main-loop only.
void FlushCv();

// CV calibration workflow (item 5 stage 4) - main-loop message handlers.
void OnCvCalSet(const WaveX::Protocol::CvCalMessage& m);
void OnCvCalGet(const WaveX::Protocol::CvCalGetMessage& m);
void OnCvTest(const WaveX::Protocol::CvTestMessage& m);
// Load the persisted calibration table (call once at boot, after SD mount).
void LoadCvCalFromSd();
// Main loop: writes a requested CV calibration save once storage is idle and
// reports the outcome in MSG_CV_CAL_RESP (CvCalSaveSchedule).
void PumpCvCalSave();
// Storage arbitration (storage/storage_arbiter.hpp). Main-loop only.
WaveX::Storage::Owners BusyStorageOwners();
bool StorageBusy(WaveX::Storage::Owners conflicts);
bool StorageJobBusy();  // StorageBusy(Conflicts::kAnyJob): every job but card format
bool SampleFileBusy();
bool UsbStorageBusy();
bool UsbResidentPlaybackAllowed();
void OnUsbStorageOp(const WaveX::Protocol::UsbStorageOpMessage& request);
void PumpUsbStorage();
void OnSampleFileOp(const WaveX::Protocol::SampleFileOpMessage& request);
void PumpSampleFile();
void OnSampleProcessOp(const WaveX::Protocol::SampleProcessOpMessage&);
void PumpSampleProcess();
bool SampleProcessBusy();
bool ProjectBusy();
bool BankBusy();
#if WAVEX_DEBUG_HARNESS_ENABLED
// Foreground-only diagnostic snapshot for the most recently accepted Bank job.
// Timings include interrupt preemption; they are not callback CPU measurements.
struct BankJobMetrics {
    const char* max_step = "none";
    uint32_t request_id = 0, pumps = 0, max_pump_us = 0, work_us = 0;
    uint8_t op = 0, error = 0;
    bool busy = false;
};
BankJobMetrics DebugBankJobMetrics();
#endif
void OnMidiProgram(const WaveX::Protocol::MidiProgramMessage&);
void OnBankImport(const WaveX::Protocol::BankImportMessage&);
void OnBankExport(const WaveX::Protocol::BankExportMessage&);
void OnBankOp(const WaveX::Protocol::BankOpMessage&);
void OnPoolOp(const WaveX::Protocol::PoolOpMessage&);
void OnPoolPageReq(const WaveX::Protocol::PoolPageReqMessage&);
void OnPresetOp(const WaveX::Protocol::PresetOpMessage&);
void OnPresetPageReq(const WaveX::Protocol::PresetPageReqMessage&);
void OnVoicePreviewOp(const WaveX::Protocol::VoicePreviewOpMessage&);
void OnPresetEditOp(const WaveX::Protocol::PresetEditOpMessage&);
void OnSeqSlotEdit(const WaveX::Protocol::SeqSlotEditMessage&);
void OnSeqNotesRequest(const WaveX::Protocol::SeqPatternRequestMessage&);
void OnSeqSlotPageRequest(const WaveX::Protocol::SeqPatternRequestMessage&);
void OnSongOp(const WaveX::Protocol::SeqSongOpMessage& request);
void OnSceneOp(const WaveX::Protocol::SceneOpMessage& request);
void OnPatternSlotOp(const WaveX::Protocol::SeqSlotOpMessage& request);
void OnProjectOp(const WaveX::Protocol::ProjectOpMessage& request);
void PumpProjectSession();
// Card format's audio boundary: stops every Track without blocking. Pending
// asks again on a later pass; Abandon restores the voice maps when the format
// will not run after all, Finish once it has.
StopState PrepareCardFormat();
void AbandonCardFormat();
void FinishCardFormat();

// Sequencer / transport / MIDI-clock hooks (Phase 2). These forward to the
// engine-owned SequencerTransport (firmware/daisy/src/sequencer/), which
// drives the step scheduler from the control tick. Main-loop dispatch.
void OnSeqTransport(const WaveX::Protocol::SeqTransportMessage& m);
void PumpSequencerState();
void PumpMixMeters();
void OnSamplePlayheadRequest(const WaveX::Protocol::SamplePlayheadRequest& request);
void PumpSamplePlayhead();
void OnSeqFileOp(const WaveX::Protocol::SeqFileOpMessage& request);
void OnSeqPatternRequest(const WaveX::Protocol::SeqPatternRequestMessage& request);
void OnSeqPatternOp(const WaveX::Protocol::SeqPatternOpMessage& m);
void OnMidiClockEvent(const WaveX::Protocol::MidiClockEventMessage& m);
void OnMidiPressure(const WaveX::Protocol::MidiPressureMessage& m);
void OnMidiCc(const WaveX::Protocol::MidiCcMessage& m);

#if WAVEX_DEBUG_HARNESS_ENABLED
// Debug harness (docs/features/debug-harness-and-hil.md §4): read-only
// snapshots for the console's STATE / TRACKS / SAMPLES verbs. Main loop
// only; none of these touch the callback's state except through values it
// publishes itself.
void DebugTrackBinding(uint8_t track, WaveX::Protocol::TrackBindingMessage& out);
uint8_t DebugActiveVoices();
// Releases every live key that was pressed and never released; returns how many.
uint32_t DebugReleaseAllNotes();
// Bench state the HIL harness otherwise reads through the UI: occupied Voice and
// Preset slots and whether the recorder holds the pools busy.
struct DebugSoundState {
    uint8_t voices = 0;
    uint8_t presets = 0;
    bool recorder_busy = false;
};
DebugSoundState DebugSounds();
// Every Track to 0 dB, centred, unmuted; no mute mask, no Solo.
void DebugResetMixer();
struct StreamDebugState {
    uint16_t sample_id = 0;
    uint32_t sample_rate = 0;
    uint8_t channels = 0, bits = 0;
    uint32_t start = 0, end = 0, loop_start = 0, loop_end = 0, rewinds = 0;
    int32_t gain_q15 = 0;
    bool open = false, loop = false;
    // Streaming refill reads (f_read) since the last stream opened; kept after
    // it closes, so a bench can read them once playback stops.
    uint32_t reads = 0, read_avg_us = 0, read_max_us = 0;
};
StreamDebugState DebugStreamState();
// Foreground-only copy of the authoritative playback markers for bench checks.
bool DebugSampleMeta(uint16_t sample_id, Protocol::SampleMetadata& out);
size_t DebugLoadedSamples(uint16_t* ids, size_t cap);
// Foreground allocator telemetry; no wire-contract or callback change.
struct SampleAllocationStats {
    uint32_t requested, reserved, objects, largest_free, failures, page_bytes;
    uint32_t size_bins[5];  // <=1, <=4, <=16, <=64 KiB, then larger
};
SampleAllocationStats DebugSampleAllocationStats();

/// A resident sample's card path, for naming it in a saved Voice.
/// False when the id is unknown or the path would not fit, which fails the
/// save rather than writing an unloadable zone.
bool SamplePathForId(uint16_t sample_id, char* out, size_t out_len);
uint32_t DebugUnderruns();
// Republishes the voice map of `tracks` (bit per Track) as a filter or
// envelope CC does, and times it. Refused (ok false) under the same
// conditions PumpControlEdits waits out. Main loop only.
struct VoiceMapCost {
    bool ok = false;
    uint32_t cycles = 0, keys = 0;
};
VoiceMapCost DebugRepublishCost(uint16_t tracks);
#endif

}  // namespace AudioEngine
}  // namespace WaveX

#endif  // WAVEX_AUDIO_ENGINE_ENABLED
