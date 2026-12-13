#include "audio/sfz_loader.hpp"

#include <gtest/gtest.h>

#include "comm/daisy_uart_link.h"
#include "fatfs_mock.h"

#include "audio/global_lfo.hpp"
#include "audio/note_pitch_table.hpp"
#include "audio/rom_samples.hpp"
#include "audio/sample_pool_stage.hpp"
#include "storage/bank_session.hpp"
#include "storage/pattern_store.hpp"
#include "storage/pool_session.hpp"
#include "storage/project_session.hpp"
#include "storage/sample_file_job.hpp"
#include "wxv/wxv.hpp"
#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace WaveX::Comm {
static WaveX::Protocol::VoiceKeyMapSyncMessage last_key_map;
static WaveX::Protocol::VoiceOscSyncMessage last_osc;
static WaveX::Protocol::TrackStateMessage last_track_state;
static WaveX::Protocol::VoiceZoneSyncMessage last_pad_map;
static WaveX::Protocol::VoicePadSoundSyncMessage last_pad_sound;
static bool reject_voice_status = false;
static std::vector<WaveX::Protocol::VoiceStatusMessage> voice_status_replies;
int UartLinkSend(uint16_t type, const void* payload, uint16_t length) {
    if (type == WaveX::Protocol::MSG_VOICE_STATUS) {
        if (reject_voice_status)
            return -1;
        WaveX::Protocol::VoiceStatusMessage reply;
        std::memcpy(&reply, payload, sizeof(reply));
        voice_status_replies.push_back(reply);
    }
    if (type == WaveX::Protocol::MSG_VOICE_OSC_SYNC && length == sizeof(last_osc))
        std::memcpy(&last_osc, payload, length);
    if (type == WaveX::Protocol::MSG_VOICE_KEY_MAP_SYNC && length == sizeof(last_key_map))
        std::memcpy(&last_key_map, payload, length);
    if (type == WaveX::Protocol::MSG_VOICE_ZONE_SYNC && length == sizeof(last_pad_map))
        std::memcpy(&last_pad_map, payload, length);
    if (type == WaveX::Protocol::MSG_VOICE_PAD_SOUND_SYNC && length == sizeof(last_pad_sound))
        std::memcpy(&last_pad_sound, payload, length);
    if (type == WaveX::Protocol::MSG_TRACK_STATE && length == sizeof(last_track_state))
        std::memcpy(&last_track_state, payload, length);
    return length;
}
}  // namespace WaveX::Comm

namespace {
using namespace WaveX::AudioEngine;
using namespace WaveX::Protocol;

// Loader admission includes the production 8 MiB reserve. Keep real limits
// rather than weakening them for the tests.
alignas(32) std::array<uint8_t, 24 * 1024 * 1024> arena;
std::array<SamplePool::Record, WAVEX_SAMPLE_POOL_CAPACITY> records;

std::vector<uint8_t> PcmWave(uint32_t data_bytes = 8, uint16_t channels = 1) {
    const uint8_t header[] = {'R', 'I', 'F', 'F',  44, 0, 0, 0, 'W', 'A', 'V', 'E',  'f',
                              'm', 't', ' ', 16,   0,  0, 0, 1, 0,   1,   0,   0x80, 0xbb,
                              0,   0,   0,   0x77, 1,  0, 2, 0, 16,  0,   'd', 'a',  't',
                              'a', 8,   0,   0,    0,  1, 0, 2, 0,   3,   0,   4,    0};
    std::vector<uint8_t> wave(std::begin(header), std::end(header));
    wave.resize(44 + data_bytes);
    auto put32 = [&](size_t at, uint32_t value) {
        for (unsigned byte = 0; byte < 4; ++byte)
            wave[at + byte] = static_cast<uint8_t>(value >> (8 * byte));
    };
    put32(4, 36 + data_bytes);
    put32(28, 48000u * channels * 2u);
    put32(40, data_bytes);
    wave[22] = static_cast<uint8_t>(channels);
    wave[32] = static_cast<uint8_t>(channels * 2);
    return wave;
}

// Protocol 24: the Voice editors address a Voice Pool slot plus its boot-scoped id. These
// helpers resolve the Voice a Track plays first, which is what the old (Track) address meant.
template <typename Message>
void AddressTrackVoice(Message& message, uint8_t track) {
    message.voice = SfzLoader::TrackVoiceSlot(track);
    message.voice_id = SfzLoader::TrackVoiceId(track);
}
VoiceEditSyncMessage EditOf(uint8_t track) {
    return SfzLoader::ReadEditState(SfzLoader::TrackVoiceSlot(track),
                                    SfzLoader::TrackVoiceId(track));
}
VoiceOscSyncMessage OscOf(uint8_t track) {
    return SfzLoader::ReadOscState(SfzLoader::TrackVoiceSlot(track),
                                   SfzLoader::TrackVoiceId(track));
}
VoiceLfoSyncMessage LfoOf(uint8_t track) {
    return SfzLoader::ReadLfoState(SfzLoader::TrackVoiceSlot(track),
                                   SfzLoader::TrackVoiceId(track));
}
VoiceModSyncMessage ModOf(uint8_t track) {
    return SfzLoader::ReadModState(SfzLoader::TrackVoiceSlot(track),
                                   SfzLoader::TrackVoiceId(track));
}
// Sound scope reads the Track's first Voice; Track scope reads the Track override.
AllocationSyncMessage AllocOf(uint8_t track, uint8_t scope) {
    if (scope == ALLOC_TRACK)
        return SfzLoader::ReadAllocationState(scope, track, 0, 0);
    return SfzLoader::ReadAllocationState(
        scope, 0, SfzLoader::TrackVoiceSlot(track), SfzLoader::TrackVoiceId(track));
}

// SetModSlot addresses the Voice and expects its Pool-record revision.
bool SetModSlotOf(uint8_t track, uint8_t index, const ModSlot& value) {
    const uint8_t slot = SfzLoader::TrackVoiceSlot(track);
    const uint32_t id = SfzLoader::TrackVoiceId(track);
    const auto* record = SfzLoader::WorkingVoices()->Find(id);
    return SfzLoader::SetModSlot(slot, id, record ? record->revision : 0, index, value);
}

// The ops that name a Voice (slot + id + expected revision) rather than a Track. `track` picks
// the Voice that Track plays first; the revision defaults to the Voice Pool record's.
bool IsVoiceAddressedOp(uint8_t op) {
    return op == VOICE_OP_SET_MOD_SLOT || op == VOICE_OP_SAVE || op == VOICE_OP_SET_NAME ||
           op == VOICE_OP_SET_PAD_SAMPLE || op == VOICE_OP_GET_PAD_MAP || op == VOICE_OP_SET_TAGS ||
           op == VOICE_OP_SET_MAP_MODE;
}
VoiceOpMessage VoiceOpFor(uint32_t request_id, uint8_t track, uint8_t op, const char* name) {
    VoiceOpMessage request(request_id, track, op, name);
    if (IsVoiceAddressedOp(op)) {
        request.slot = SfzLoader::TrackVoiceSlot(track);
        request.voice_id = SfzLoader::TrackVoiceId(track);
        const auto* record = SfzLoader::WorkingVoices()->Find(request.voice_id);
        request.revision = record ? record->revision : 0;
    }
    return request;
}

// Pad sound ops address the Voice (slot + id) a Track plays first and carry its record revision.
VoicePadSoundOpMessage PadOp(
    uint32_t request_id, uint8_t track, uint8_t pad, uint8_t op, uint16_t sample, uint16_t value) {
    const uint32_t id = SfzLoader::TrackVoiceId(track);
    const auto* record = SfzLoader::WorkingVoices()->Find(id);
    return VoicePadSoundOpMessage(request_id,
                                  SfzLoader::TrackVoiceSlot(track),
                                  id,
                                  record ? record->revision : 0,
                                  pad,
                                  op,
                                  sample,
                                  value);
}

// A Voice's address: Pool slot, boot-scoped id and the Pool record's current revision.
struct VoiceKey {
    uint8_t slot;
    uint32_t id;
    uint32_t revision;
};
VoiceKey KeyAt(uint8_t slot) {
    const auto& record = SfzLoader::WorkingVoices()->At(slot);
    return {slot, record.id, record.revision};
}
VoiceKey KeyOfId(uint32_t id) {
    return KeyAt(SfzLoader::WorkingVoices()->Slot(id));
}
template <typename Message>
void Address(Message& message, const VoiceKey& key) {
    message.voice = key.slot;
    message.voice_id = key.id;
    message.revision = key.revision;
}

class SfzLoaderTest : public ::testing::Test {
   protected:
    SfzLoaderTest() : pool_(records.data()) {}
    void SetUp() override {
        WaveX::Comm::reject_voice_status = false;
        WaveX::Comm::voice_status_replies.clear();
        MockFatFS::Instance().Reset();
        SfzLoader::Reset();
        ASSERT_TRUE(memory_.init(arena.data(), static_cast<uint32_t>(arena.size()), 256 * 1024));
        const char sfz[] = "<region> sample=a.wav key=60\n<region> sample=b.wav key=61\n";
        MockFatFS::Instance().AddFile("/kits/kit.sfz", {sfz, sfz + std::strlen(sfz)});
        MockFatFS::Instance().AddFile("/kits/a.wav", PcmWave());
        MockFatFS::Instance().AddFile("/kits/b.wav", PcmWave());
    }
    void TearDown() override {
        SfzLoader::SetLoadedSampleResolver({});
        SfzLoader::Reset();
        MockFatFS::Instance().Reset();
    }
    bool Load(uint8_t track) {
        return SfzLoader::Load(
            "/kits/kit.sfz", track, pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size()));
    }
    uint16_t SampleId(const char* path) {
        auto* record = pool_.FindByPath(path);
        return record ? record->sample_id : 0;
    }
    // Model the direct WAV loader's resident result, which admits samples
    // against the arena rather than the smaller Voice-import limit.
    void AddResidentWave(const char* path, uint32_t data_bytes, uint16_t channels = 1) {
        const auto wave = PcmWave(data_bytes, channels);
        MockFatFS::Instance().AddFile(path, wave);
        SamplePool::Record* record = nullptr;
        ASSERT_EQ(pool_.AdmitPath(path, &record), SamplePool::Admit::Ok);
        wxsamp_t handle{};
        ASSERT_TRUE(memory_.alloc(data_bytes, &handle));
        void* pcm = nullptr;
        ASSERT_TRUE(memory_.ptr(handle, &pcm));
        std::memcpy(pcm, wave.data() + 44, data_bytes);
        ResidentSampleInfo info{record->sample_id,
                                data_bytes,
                                48000,
                                data_bytes / (channels * 2u),
                                static_cast<uint8_t>(channels),
                                16};
        FillLoadedSample(record->payload, record->sample_id, path, info, handle);
    }
    void RemoveUnassignedVoices() {
        const auto* voices = SfzLoader::WorkingVoices();
        ASSERT_NE(voices, nullptr);
        for (uint8_t slot = 0; slot < VoicePool::kCapacity; ++slot) {
            const auto& record = voices->At(slot);
            if (record.id)
                SfzLoader::RemoveVoice(pool_, memory_, record.id, record.revision);
        }
    }
    uint32_t next_request_ = 100;
    VoiceZoneSyncMessage Edit(uint8_t op,
                              uint8_t track,
                              const char* name = "",
                              uint8_t pad = 0,
                              uint16_t sample = 0,
                              uint8_t choke = 0) {
        VoiceOpMessage request = VoiceOpFor(++next_request_, track, op, name);
        request.pad_index = pad;
        request.pad_sample_id = sample;
        request.pad_choke = choke;
        SfzLoader::Begin(request);
        for (int i = 0; i < 1000 && SfzLoader::Busy(); ++i) {
            if (SfzLoader::VoiceStopPending())
                SfzLoader::ConfirmVoicesStopped(pool_, memory_);
            else
                SfzLoader::Pump(pool_, memory_, io_.data(), io_.size());
        }
        SfzLoader::PumpEditorReply();
        return WaveX::Comm::last_pad_map;
    }
    VoiceZoneSyncMessage Run(const VoiceOpMessage& request) {
        SfzLoader::Begin(request);
        for (int i = 0; i < 1000 && SfzLoader::Busy(); ++i)
            SfzLoader::Pump(pool_, memory_, io_.data(), io_.size());
        SfzLoader::PumpEditorReply();
        return WaveX::Comm::last_pad_map;
    }
    uint8_t SaveWithSamples(uint8_t track, const char* name) {
        VoiceOpMessage request = VoiceOpFor(++next_request_, track, VOICE_OP_SAVE, name);
        request.flags = VOICE_OP_FLAG_WITH_SAMPLES;
        return Run(request).error;
    }
    SamplePool pool_;
    SampleMemMgr memory_;
    std::array<uint8_t, 512> io_{};
};

TEST_F(SfzLoaderTest, LateImportReadFailurePreservesSharedSoundAndReleasesCandidatePcm) {
    ASSERT_TRUE(Load(0));
    const auto* voices = SfzLoader::WorkingVoices();
    const auto id = SfzLoader::TrackVoiceId(0);
    ASSERT_TRUE(SfzLoader::AssignVoice(pool_, 15, id, voices->Find(id)->revision));
    auto filter = *SfzLoader::GetVoiceSoundFilter(0);
    filter.cutoff_hz = 1234;
    ASSERT_TRUE(SfzLoader::SetVoiceSoundFilter(0, filter));
    const auto before_edit = EditOf(15);
    const auto sample = SampleId("/kits/a.wav");
    const auto owners = pool_.Find(sample)->voice_owners;
    wxsamp_stats_t before{}, after{};
    memory_.stats(&before);
    const char sfz[] = "<region> sample=c.wav key=60\n";
    auto& fs = MockFatFS::Instance();
    fs.AddFile("/kits/new.sfz", {sfz, sfz + std::strlen(sfz)});
    fs.AddFile("/kits/c.wav", PcmWave(8192));
    ASSERT_TRUE(SfzLoader::Begin(VoiceOpMessage(70001, 0, VOICE_OP_SFZ_LOAD, "/kits/new.sfz")));
    for (unsigned pump = 0; pump < 200 && !pool_.FindByPath("/kits/c.wav"); ++pump) {
        SfzLoader::Pump(pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size()));
        if (SfzLoader::VoiceStopPending())
            SfzLoader::ConfirmVoicesStopped(pool_, memory_);
    }
    ASSERT_NE(pool_.FindByPath("/kits/c.wav"), nullptr);
    ASSERT_TRUE(SfzLoader::Busy());
    fs.read_result = FR_DISK_ERR;
    for (unsigned pump = 0; pump < 200 && SfzLoader::Busy(); ++pump)
        SfzLoader::Pump(pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size()));
    ASSERT_FALSE(SfzLoader::Busy());
    SfzLoader::PumpEditorReply();
    ASSERT_FALSE(WaveX::Comm::voice_status_replies.empty());
    EXPECT_EQ(WaveX::Comm::voice_status_replies.back().state, VOICE_STATUS_FAILED);
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), id);
    EXPECT_EQ(SfzLoader::TrackVoiceId(15), id);
    EXPECT_EQ(voices->Count(), 1);
    EXPECT_EQ(pool_.FindByPath("/kits/c.wav"), nullptr);
    EXPECT_EQ(pool_.Count(), 2);
    EXPECT_EQ(pool_.Find(sample)->voice_owners, owners);
    EXPECT_EQ(EditOf(15).revision, before_edit.revision);
    EXPECT_TRUE(EditOf(15).dirty);
    EXPECT_FLOAT_EQ(SfzLoader::GetVoiceSoundFilter(0)->cutoff_hz, 1234);
    memory_.stats(&after);
    EXPECT_EQ(after.in_use_bytes, before.in_use_bytes);
}

TEST_F(SfzLoaderTest, FullTransmitQueueRetainsLoadCompletionAcrossANewProbe) {
    WaveX::Comm::reject_voice_status = true;
    Edit(VOICE_OP_SFZ_LOAD, 0, "/kits/kit.sfz");
    ASSERT_FALSE(SfzLoader::Busy());
    ASSERT_TRUE(SfzLoader::TrackLoaded(0));
    const uint32_t load_request = next_request_;
    EXPECT_FALSE(SfzLoader::Begin(VoiceOpMessage(9000, 1, VOICE_OP_SFZ_LOAD, "/kits/kit.sfz")));
    EXPECT_FALSE(SfzLoader::TrackLoaded(1));
    Run(VoiceOpMessage(++next_request_, 0, VOICE_OP_SFZ_PROBE, "/kits/kit.sfz"));
    EXPECT_TRUE(WaveX::Comm::voice_status_replies.empty());
    WaveX::Comm::reject_voice_status = false;
    SfzLoader::PumpEditorReply();
    ASSERT_EQ(WaveX::Comm::voice_status_replies.size(), 2u);
    EXPECT_EQ(WaveX::Comm::voice_status_replies[0].request_id, load_request);
    EXPECT_EQ(WaveX::Comm::voice_status_replies[0].state, VOICE_STATUS_LOAD_COMPLETE);
    EXPECT_EQ(WaveX::Comm::voice_status_replies[1].request_id, next_request_);
    EXPECT_EQ(WaveX::Comm::voice_status_replies[1].state, VOICE_STATUS_PROBE_COMPLETE);
    SfzLoader::PumpEditorReply();
    EXPECT_EQ(WaveX::Comm::voice_status_replies.size(), 2u);
}

TEST_F(SfzLoaderTest, AskingAgainAnswersALostProbeOrLoadReplyWithoutRepeatingTheWork) {
    // The terminal reply was sent but never reached the frontend (its RX FIFO
    // overflowed). Asking again under the same request id replays the
    // retained result; a different id is a new probe.
    const auto terminal = [](uint32_t request) {
        size_t count = 0;
        for (const auto& reply: WaveX::Comm::voice_status_replies)
            count += reply.request_id == request && reply.state != VOICE_STATUS_PROBING &&
                     reply.state != VOICE_STATUS_LOAD_BEGIN &&
                     reply.state != VOICE_STATUS_LOAD_PROGRESS;
        return count;
    };
    const uint32_t probe = ++next_request_;
    Run(VoiceOpMessage(probe, 0, VOICE_OP_SFZ_PROBE, "/kits/kit.sfz"));
    ASSERT_EQ(terminal(probe), 1u);
    EXPECT_EQ(WaveX::Comm::voice_status_replies.back().state, VOICE_STATUS_PROBE_COMPLETE);
    const size_t before = WaveX::Comm::voice_status_replies.size();
    EXPECT_FALSE(SfzLoader::Begin(VoiceOpMessage(probe, 0, VOICE_OP_SFZ_PROBE, "/kits/kit.sfz")));
    EXPECT_FALSE(SfzLoader::Busy());  // answered from the retained result
    SfzLoader::PumpEditorReply();
    ASSERT_EQ(WaveX::Comm::voice_status_replies.size(), before + 1);  // no PROBING again
    EXPECT_EQ(terminal(probe), 2u);
    EXPECT_EQ(WaveX::Comm::voice_status_replies.back().state, VOICE_STATUS_PROBE_COMPLETE);
    EXPECT_EQ(WaveX::Comm::voice_status_replies.back().zone_count, 2u);
    SfzLoader::PumpEditorReply();
    EXPECT_EQ(WaveX::Comm::voice_status_replies.size(), before + 1);

    // A load is not repeated either: the Voice already sits on the Track.
    Edit(VOICE_OP_SFZ_LOAD, 0, "/kits/kit.sfz");
    ASSERT_TRUE(SfzLoader::TrackLoaded(0));
    const uint32_t load = next_request_;
    ASSERT_EQ(terminal(load), 1u);
    EXPECT_FALSE(SfzLoader::Begin(VoiceOpMessage(load, 0, VOICE_OP_SFZ_LOAD, "/kits/kit.sfz")));
    EXPECT_FALSE(SfzLoader::Busy());
    SfzLoader::PumpEditorReply();
    ASSERT_EQ(terminal(load), 2u);
    EXPECT_EQ(WaveX::Comm::voice_status_replies.back().state, VOICE_STATUS_LOAD_COMPLETE);

    // The same id while the probe is still running: its reply is coming.
    const uint32_t running = ++next_request_;
    ASSERT_TRUE(SfzLoader::Begin(VoiceOpMessage(running, 0, VOICE_OP_SFZ_PROBE, "/kits/kit.sfz")));
    ASSERT_TRUE(SfzLoader::Busy());
    EXPECT_FALSE(SfzLoader::Begin(VoiceOpMessage(running, 0, VOICE_OP_SFZ_PROBE, "/kits/kit.sfz")));
    EXPECT_TRUE(SfzLoader::Busy());  // not replaced, and not failed as busy
    for (int i = 0; i < 1000 && SfzLoader::Busy(); ++i)
        SfzLoader::Pump(pool_, memory_, io_.data(), io_.size());
    SfzLoader::PumpEditorReply();
    ASSERT_EQ(terminal(running), 1u);
    EXPECT_EQ(WaveX::Comm::voice_status_replies.back().state, VOICE_STATUS_PROBE_COMPLETE);
}

TEST_F(SfzLoaderTest, FullTransmitQueueRetainsFailureAndResetDiscardsIt) {
    WaveX::Comm::reject_voice_status = true;
    Run(VoiceOpMessage(++next_request_, 0, VOICE_OP_SFZ_LOAD, "/missing.sfz"));
    WaveX::Comm::reject_voice_status = false;
    SfzLoader::PumpEditorReply();
    ASSERT_EQ(WaveX::Comm::voice_status_replies.size(), 1u);
    EXPECT_EQ(WaveX::Comm::voice_status_replies[0].state, VOICE_STATUS_FAILED);
    EXPECT_EQ(WaveX::Comm::voice_status_replies[0].error, VOICE_ERROR_BAD_FILE);
    WaveX::Comm::reject_voice_status = true;
    Run(VoiceOpMessage(++next_request_, 0, VOICE_OP_SFZ_LOAD, "/missing.sfz"));
    SfzLoader::Reset();
    WaveX::Comm::reject_voice_status = false;
    SfzLoader::PumpEditorReply();
    EXPECT_EQ(WaveX::Comm::voice_status_replies.size(), 1u);
}

TEST_F(SfzLoaderTest, FailedSdramBringupRefusesDocumentJobsAndResetRecovers) {
    SfzLoader::Reset(false);
    EXPECT_FALSE(Load(0));
    EXPECT_FALSE(SfzLoader::Busy());
    EXPECT_FALSE(SfzLoader::BeginBankSnapshotId(1));
    EXPECT_FALSE(SfzLoader::BeginProjectSnapshot(0, "0:/wavex/projects/test/track.wxv"));
    VoicePool voices;
    Tracks candidate{&voices};
    EXPECT_FALSE(SfzLoader::BeginProjectLoad(candidate));
    SfzLoader::Reset(true);
    EXPECT_TRUE(Load(0));
}

TEST_F(SfzLoaderTest, QuickAssignmentRetainsThePreviousPoolVoice) {
    ASSERT_TRUE(Load(0));
    const uint16_t selected = SampleId("/kits/a.wav");
    const uint16_t discarded = SampleId("/kits/b.wav");
    ASSERT_NE(selected, 0);
    ASSERT_NE(discarded, 0);
    void* before = nullptr;
    ASSERT_TRUE(memory_.ptr(pool_.Find(selected)->payload.handle, &before));

    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, selected));
    const auto* retained = pool_.Find(selected);
    ASSERT_NE(retained, nullptr);
    EXPECT_EQ(retained->used_by, 1);
    EXPECT_FALSE(retained->pinned);
    EXPECT_EQ(SfzLoader::BoundSample(0), selected);
    EXPECT_NE(pool_.Find(discarded), nullptr);
    void* after = nullptr;
    ASSERT_TRUE(memory_.ptr(retained->payload.handle, &after));
    EXPECT_EQ(after, before);
    EXPECT_EQ(static_cast<int16_t*>(after)[3], 4);
    wxsamp_stats_t stats{};
    memory_.stats(&stats);
    EXPECT_EQ(stats.objects_alive, 2u);

    // Repeated Quick assignment and unassign retain every working sound.
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, selected));
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, 0));
    EXPECT_EQ(pool_.Count(), 2u);
    memory_.stats(&stats);
    EXPECT_EQ(stats.objects_alive, 2u);
}

TEST_F(SfzLoaderTest, SamplesRemainResidentUntilTheirLastVoiceIsRemoved) {
    ASSERT_TRUE(Load(0));
    const uint16_t sample = SampleId("/kits/a.wav");
    ASSERT_TRUE(Load(1));
    EXPECT_EQ(pool_.Count(), 2u);
    ASSERT_NE(pool_.Find(sample), nullptr);
    EXPECT_EQ(pool_.Find(sample)->used_by, 3);
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, 0));
    ASSERT_NE(pool_.Find(sample), nullptr);
    EXPECT_EQ(pool_.Find(sample)->used_by, 2);
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 1, 0));
    EXPECT_EQ(pool_.Count(), 2u);
    const auto* voices = SfzLoader::WorkingVoices();
    const auto first = voices->At(0);
    const auto second = voices->At(1);
    ASSERT_TRUE(SfzLoader::RemoveVoice(pool_, memory_, first.id, first.revision));
    ASSERT_NE(pool_.Find(sample), nullptr);
    EXPECT_EQ(pool_.Find(sample)->used_by, 0);
    EXPECT_TRUE(pool_.Find(sample)->voice_owners.Any());
    ASSERT_TRUE(SfzLoader::RemoveVoice(pool_, memory_, second.id, second.revision));
    EXPECT_EQ(pool_.Count(), 0u);
}

TEST_F(SfzLoaderTest, RuntimeReplacementWaitsForExplicitStopAcknowledgement) {
    ASSERT_TRUE(Load(0));
    const uint16_t original = SampleId("/kits/a.wav");
    ASSERT_TRUE(SfzLoader::Begin(VoiceOpMessage(1, 0, VOICE_OP_SFZ_LOAD, "/kits/kit.sfz")));
    for (int pass = 0; pass < 100 && !SfzLoader::VoiceStopPending(); ++pass) {
        SfzLoader::Pump(pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size()));
    }
    ASSERT_EQ(SfzLoader::VoiceStopMask(), 1u);
    for (int pass = 0; pass < 100; ++pass) {
        SfzLoader::Pump(pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size()));
    }
    EXPECT_NE(pool_.Find(original), nullptr);
    EXPECT_TRUE(SfzLoader::Busy());
    SfzLoader::ConfirmVoicesStopped(pool_, memory_);
    EXPECT_NE(pool_.Find(original), nullptr);
    for (int pass = 0; pass < 100 && SfzLoader::Busy(); ++pass) {
        SfzLoader::Pump(pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size()));
    }
    EXPECT_FALSE(SfzLoader::Busy());
    EXPECT_TRUE(SfzLoader::TrackLoaded(0));
}

TEST_F(SfzLoaderTest, PoolSlotImportCreatesAnUnassignedSoundWithoutStoppingATrack) {
    ASSERT_TRUE(Load(0));  // Pool slot 0, played by Track 0
    const auto kit = SfzLoader::TrackVoiceId(0);
    const auto* voices = SfzLoader::WorkingVoices();
    const auto import = [&](uint32_t id, uint8_t slot, uint8_t op = VOICE_OP_SFZ_LOAD) {
        VoiceOpMessage request(id, slot, op, "/kits/kit.sfz");
        request.flags = VOICE_OP_FLAG_POOL_SLOT;
        const bool accepted = SfzLoader::Begin(request);
        for (int pass = 0; pass < 200 && SfzLoader::Busy(); ++pass) {
            EXPECT_FALSE(SfzLoader::VoiceStopPending());
            EXPECT_FALSE(SfzLoader::TrackLoading(0));
            SfzLoader::Pump(pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size()));
        }
        SfzLoader::PumpEditorReply();
        return accepted;
    };
    WaveX::Comm::voice_status_replies.clear();
    ASSERT_TRUE(import(5, 9));
    ASSERT_FALSE(WaveX::Comm::voice_status_replies.empty());
    EXPECT_EQ(WaveX::Comm::voice_status_replies.back().state, VOICE_STATUS_LOAD_COMPLETE);
    EXPECT_EQ(WaveX::Comm::voice_status_replies.back().slot, 9);
    ASSERT_NE(voices->At(9).id, 0u);
    EXPECT_EQ(voices->Count(), 2);
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), kit);
    for (uint8_t track = 0; track < kNumTracks; ++track)
        EXPECT_NE(SfzLoader::TrackVoiceId(track), voices->At(9).id);
    const auto* shared = pool_.FindByPath("/kits/a.wav");
    ASSERT_NE(shared, nullptr);
    EXPECT_EQ(shared->used_by, 1u);  // Track 0 still, through slot 0 only
    EXPECT_TRUE(shared->voice_owners.Test(9));

    // The first free slot, then refusals that change nothing.
    ASSERT_TRUE(import(6, POOL_FIRST_FREE));
    EXPECT_EQ(WaveX::Comm::voice_status_replies.back().state, VOICE_STATUS_LOAD_COMPLETE);
    EXPECT_EQ(WaveX::Comm::voice_status_replies.back().slot, 1);
    EXPECT_NE(voices->At(1).id, 0u);
    const auto count = voices->Count();
    EXPECT_FALSE(import(7, 9));
    EXPECT_EQ(WaveX::Comm::voice_status_replies.back().state, VOICE_STATUS_FAILED);
    EXPECT_EQ(WaveX::Comm::voice_status_replies.back().error, VOICE_ERROR_EXISTS);
    EXPECT_EQ(WaveX::Comm::voice_status_replies.back().slot, 9);
    EXPECT_FALSE(import(8, VoicePool::kCapacity));
    EXPECT_EQ(WaveX::Comm::voice_status_replies.back().error, VOICE_ERROR_BAD_FILE);
    EXPECT_FALSE(import(9, 2, VOICE_OP_SFZ_PROBE));  // the flag is a load's only
    EXPECT_EQ(WaveX::Comm::voice_status_replies.back().error, VOICE_ERROR_BAD_FILE);
    EXPECT_EQ(voices->Count(), count);
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), kit);
}

TEST_F(SfzLoaderTest, DistinctCollidingPathsLoadIndependentPcmAllocations) {
    const char first[] = "0:/samples/d458dfeb4949ec65.wav";
    const char second[] = "0:/samples/06da2fcf0c771773.wav";
    ASSERT_EQ(WaveX::Audio::HashSamplePath(first), WaveX::Audio::HashSamplePath(second));
    const char sfz[] =
        "<region> sample=d458dfeb4949ec65.wav key=60\n"
        "<region> sample=06da2fcf0c771773.wav key=61\n";
    MockFatFS::Instance().AddFile("0:/samples/collision.sfz", {sfz, sfz + std::strlen(sfz)});
    auto first_pcm = PcmWave();
    auto second_pcm = PcmWave();
    second_pcm[44] = 99;
    MockFatFS::Instance().AddFile(first, first_pcm);
    MockFatFS::Instance().AddFile(second, second_pcm);
    ASSERT_TRUE(SfzLoader::Load("0:/samples/collision.sfz",
                                0,
                                pool_,
                                memory_,
                                io_.data(),
                                static_cast<uint32_t>(io_.size())));
    ASSERT_EQ(pool_.Count(), 2u);
    const auto* a = pool_.FindByPath(first);
    const auto* b = pool_.FindByPath(second);
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    EXPECT_NE(a->sample_id, b->sample_id);
    void* a_pcm = nullptr;
    void* b_pcm = nullptr;
    ASSERT_TRUE(memory_.ptr(a->payload.handle, &a_pcm));
    ASSERT_TRUE(memory_.ptr(b->payload.handle, &b_pcm));
    EXPECT_NE(a_pcm, b_pcm);
    EXPECT_EQ(static_cast<int16_t*>(a_pcm)[0], 1);
    EXPECT_EQ(static_cast<int16_t*>(b_pcm)[0], 99);
}

TEST_F(SfzLoaderTest, PublishedModulationCannotMutateTheCallbacksCurrentTable) {
    ASSERT_TRUE(Load(0));
    const ModSlot* callback_table = SfzLoader::GetModSlots(0);
    ASSERT_NE(callback_table, nullptr);
    ModSlot edited;
    edited.source = SRC_LFO1;
    edited.dest = DEST_CUTOFF;
    edited.depth = 16384;
    ASSERT_TRUE(SetModSlotOf(0, 0, edited));
    EXPECT_EQ(callback_table[0].depth, 0);
    EXPECT_EQ(SfzLoader::GetModSlots(0)[0].depth, edited.depth);
}

TEST_F(SfzLoaderTest, ModulationEditsToDifferentTracksDoNotCoalesceAway) {
    ASSERT_TRUE(Load(1));
    ASSERT_TRUE(Load(2));
    ModSlot first;
    first.depth = 1234;
    ModSlot second;
    second.depth = -5678;
    ASSERT_TRUE(SetModSlotOf(1, 0, first));
    ASSERT_TRUE(SetModSlotOf(2, 0, second));
    EXPECT_EQ(SfzLoader::GetModSlots(1)[0].depth, first.depth);
    EXPECT_EQ(SfzLoader::GetModSlots(2)[0].depth, second.depth);
}

TEST_F(SfzLoaderTest, RebindingIsRefusedWhileImportOwnsThePoolTransaction) {
    ASSERT_TRUE(Load(0));
    const uint16_t sample = SampleId("/kits/a.wav");
    ASSERT_TRUE(SfzLoader::Begin(VoiceOpMessage(1, 0, VOICE_OP_SFZ_LOAD, "/kits/kit.sfz")));
    EXPECT_FALSE(SfzLoader::BindSample(pool_, memory_, 0, sample));
    EXPECT_FALSE(SfzLoader::BindSample(pool_, memory_, 1, sample));
    ASSERT_NE(pool_.Find(sample), nullptr);
    EXPECT_EQ(pool_.Find(sample)->used_by, 1);
    EXPECT_EQ(pool_.Count(), 2u);
}

TEST_F(SfzLoaderTest, MissingSampleProbeLeavesOriginalTrackAndMemoryIntact) {
    ASSERT_TRUE(Load(0));
    const uint16_t original = SampleId("/kits/a.wav");
    const char invalid[] = "<region> sample=absent.wav key=60\n";
    MockFatFS::Instance().AddFile("/kits/bad.sfz", {invalid, invalid + std::strlen(invalid)});
    EXPECT_FALSE(SfzLoader::Load(
        "/kits/bad.sfz", 0, pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size())));
    EXPECT_TRUE(SfzLoader::TrackLoaded(0));
    EXPECT_NE(pool_.Find(original), nullptr);
    EXPECT_EQ(pool_.Count(), 2u);
}

// f_gets ended lines only at '\n', so a CR-only file read as one long line.
TEST_F(SfzLoaderTest, LoadsFilesWithCrOrCrLfLineEndings) {
    const char cr[] = "<region> sample=a.wav key=60\r<region> sample=b.wav key=61\r";
    MockFatFS::Instance().AddFile("/kits/cr.sfz", {cr, cr + std::strlen(cr)});
    ASSERT_TRUE(SfzLoader::Load(
        "/kits/cr.sfz", 0, pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size())));
    EXPECT_EQ(pool_.Count(), 2u);
    const char crlf[] = "<region> sample=a.wav key=60\r\n\r\n<region> sample=b.wav key=61";
    MockFatFS::Instance().AddFile("/kits/crlf.sfz", {crlf, crlf + std::strlen(crlf)});
    ASSERT_TRUE(SfzLoader::Load(
        "/kits/crlf.sfz", 1, pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size())));
    EXPECT_EQ(pool_.Count(), 2u);
}

// Enough free bytes in total, but no single extent holds the sample: the
// probe must say so before a load stops the Tracks for an alloc that fails.
TEST_F(SfzLoaderTest, ProbeFlagsASampleNoFreeExtentHolds) {
    std::vector<wxsamp_t> held;
    for (;;) {
        wxsamp_t h{};
        if (!memory_.alloc(16 * 1024, &h))
            break;
        held.push_back(h);
    }
    for (size_t i = 0; i < held.size(); i += 2)
        memory_.release(&held[i]);
    const char sfz[] = "<region> sample=big.wav key=60\n";
    MockFatFS::Instance().AddFile("/kits/big.sfz", {sfz, sfz + std::strlen(sfz)});
    MockFatFS::Instance().AddFile("/kits/big.wav", PcmWave(64 * 1024));
    SfzLoader::Begin(VoiceOpMessage(++next_request_, 0, VOICE_OP_SFZ_PROBE, "/kits/big.sfz"));
    for (int i = 0; i < 1000 && SfzLoader::Busy(); ++i)
        SfzLoader::Pump(pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size()));
    SfzLoader::PumpEditorReply();
    ASSERT_FALSE(WaveX::Comm::voice_status_replies.empty());
    const auto& reply = WaveX::Comm::voice_status_replies.back();
    EXPECT_EQ(reply.state, VOICE_STATUS_PROBE_COMPLETE);
    EXPECT_LT(reply.total_bytes, reply.available_bytes);
    EXPECT_NE(reply.flags & VOICE_STATUS_EXCEEDS_MEMORY, 0);
    for (size_t i = 1; i < held.size(); i += 2)
        memory_.release(&held[i]);
}

// #include reads the named file's lines in place, resolved against the root
// .sfz's folder (as its sample paths are), and resumes the including file
// on the next line, across a CRLF line end and a nested include.
TEST_F(SfzLoaderTest, IncludeIsFollowedRelativeToTheRootFile) {
    auto& fs = MockFatFS::Instance();
    const char root[] =
        "<group> lovel=1\r\n#include \"parts/low.sfz\"\r\n<region> sample=b.wav key=64\r\n";
    const char low[] = "<region> sample=a.wav key=60\n#include \"parts/mid.sfz\"";
    const char mid[] = "<region> sample=a.wav key=62\n";
    fs.AddFile("/kits/inc.sfz", {root, root + std::strlen(root)});
    fs.AddFile("/kits/parts/low.sfz", {low, low + std::strlen(low)});
    fs.AddFile("/kits/parts/mid.sfz", {mid, mid + std::strlen(mid)});
    ASSERT_TRUE(SfzLoader::Load(
        "/kits/inc.sfz", 0, pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size())));
    const auto* voice = SfzLoader::WorkingVoices()->Find(SfzLoader::TrackVoiceId(0));
    ASSERT_NE(voice, nullptr);
    const auto& zones = voice->sound.osc.zones;
    EXPECT_EQ(zones[0].root_note, 60);
    EXPECT_EQ(zones[1].root_note, 62);
    EXPECT_EQ(zones[2].root_note, 64);
    EXPECT_FALSE(zones[3].in_use);
    EXPECT_NE(pool_.FindByPath("/kits/a.wav"), nullptr);
}

// A missing include, or one that includes itself, fails the import rather
// than loading the instrument incomplete.
TEST_F(SfzLoaderTest, MissingOrRecursiveIncludeFailsTheImport) {
    auto& fs = MockFatFS::Instance();
    const char missing[] = "<region> sample=a.wav key=60\n#include \"gone.sfz\"\n";
    const char self[] = "<region> sample=a.wav key=60\n#include \"self.sfz\"\n";
    fs.AddFile("/kits/missing.sfz", {missing, missing + std::strlen(missing)});
    fs.AddFile("/kits/self.sfz", {self, self + std::strlen(self)});
    for (const char* path: {"/kits/missing.sfz", "/kits/self.sfz"}) {
        EXPECT_FALSE(
            SfzLoader::Load(path, 0, pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size())))
            << path;
        EXPECT_FALSE(SfzLoader::TrackLoaded(0)) << path;
        EXPECT_EQ(pool_.Count(), 0u) << path;
    }
}

// pitch_keycenter=sample takes the WAV's smpl unity note (written after the
// payload, as most editors do); a WAV without one keeps the mapped root.
TEST_F(SfzLoaderTest, SampleKeycenterReadsTheWavSmplRoot) {
    auto& fs = MockFatFS::Instance();
    const char sfz[] =
        "<region> sample=s.wav key=60 pitch_keycenter=sample\n"
        "<region> sample=b.wav key=61 pitch_keycenter=sample\n";
    fs.AddFile("/kits/smpl.sfz", {sfz, sfz + std::strlen(sfz)});
    auto wave = PcmWave();
    const uint8_t smpl[] = {'s', 'm', 'p', 'l', 36, 0, 0, 0};
    wave.insert(wave.end(), std::begin(smpl), std::end(smpl));
    const size_t body = wave.size();
    wave.resize(body + 36, 0);
    wave[body + 12] = 67;  // dwMIDIUnityNote
    fs.AddFile("/kits/s.wav", wave);
    ASSERT_TRUE(SfzLoader::Load(
        "/kits/smpl.sfz", 0, pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size())));
    const auto* voice = SfzLoader::WorkingVoices()->Find(SfzLoader::TrackVoiceId(0));
    ASSERT_NE(voice, nullptr);
    EXPECT_EQ(voice->sound.osc.zones[0].root_note, 67);
    EXPECT_EQ(voice->sound.osc.zones[1].root_note, 61);
}

// A pack whose Samples/ folder was renamed: velocity layers kept in
// same-named files under soft/ and hard/ must each resolve to their own
// folder, not collapse onto the first c4.wav the search meets.
TEST_F(SfzLoaderTest, FallbackSearchKeepsVelocityLayerFoldersApart) {
    auto& fs = MockFatFS::Instance();
    const char sfz[] =
        "<region> sample=samples/soft/c4.wav key=60 hivel=63\n"
        "<region> sample=samples/hard/c4.wav key=60 lovel=64\n";
    fs.AddFile("/inst/inst.sfz", {sfz, sfz + std::strlen(sfz)});
    fs.AddDirectory("/inst", {{"inst.sfz", false, 0, true}, {"Samples Folder", true, 0, true}});
    fs.AddDirectory("/inst/Samples Folder", {{"hard", true, 0, true}, {"soft", true, 0, true}});
    fs.AddDirectory("/inst/Samples Folder/soft", {{"c4.wav", false, 52, true}});
    fs.AddDirectory("/inst/Samples Folder/hard", {{"c4.wav", false, 52, true}});
    auto soft = PcmWave();
    auto hard = PcmWave();
    soft[44] = 11;
    hard[44] = 22;
    fs.AddFile("/inst/Samples Folder/soft/c4.wav", soft);
    fs.AddFile("/inst/Samples Folder/hard/c4.wav", hard);
    ASSERT_TRUE(SfzLoader::Load(
        "/inst/inst.sfz", 0, pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size())));
    const auto* a = pool_.FindByPath("/inst/Samples Folder/soft/c4.wav");
    const auto* b = pool_.FindByPath("/inst/Samples Folder/hard/c4.wav");
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    EXPECT_NE(a->sample_id, b->sample_id);
    void* a_pcm = nullptr;
    void* b_pcm = nullptr;
    ASSERT_TRUE(memory_.ptr(a->payload.handle, &a_pcm));
    ASSERT_TRUE(memory_.ptr(b->payload.handle, &b_pcm));
    EXPECT_EQ(static_cast<int16_t*>(a_pcm)[0], 11);
    EXPECT_EQ(static_cast<int16_t*>(b_pcm)[0], 22);
}

// The walk reads a bounded number of directory entries per main-loop pass,
// so a crowded folder costs passes, not one long stall, and still resolves.
TEST_F(SfzLoaderTest, FallbackSearchSpreadsALargeFolderOverPasses) {
    auto& fs = MockFatFS::Instance();
    const char sfz[] = "<region> sample=gone/kick.wav key=36\n";
    fs.AddFile("/big/big.sfz", {sfz, sfz + std::strlen(sfz)});
    std::vector<MockFileEntry> entries;
    for (int i = 0; i < 200; ++i)
        entries.push_back({"noise" + std::to_string(i) + ".wav", false, 52, true});
    entries.push_back({"kick.wav", false, 52, true});
    fs.AddDirectory("/big", {{"big.sfz", false, 0, true}, {"Drums", true, 0, true}});
    fs.AddDirectory("/big/Drums", entries);
    fs.AddFile("/big/Drums/kick.wav", PcmWave());

    SfzLoader::Begin(VoiceOpMessage(++next_request_, 0, VOICE_OP_SFZ_PROBE, "/big/big.sfz"));
    int passes = 0;
    for (; passes < 1000 && SfzLoader::Busy(); ++passes)
        SfzLoader::Pump(pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size()));
    ASSERT_FALSE(SfzLoader::Busy());
    SfzLoader::PumpEditorReply();
    ASSERT_FALSE(WaveX::Comm::voice_status_replies.empty());
    const auto& reply = WaveX::Comm::voice_status_replies.back();
    EXPECT_EQ(reply.state, VOICE_STATUS_PROBE_COMPLETE);
    EXPECT_EQ(reply.missing_count, 0);
    EXPECT_GE(passes, 200 / 32);
}

TEST_F(SfzLoaderTest, KitPadReferencesAreSharedAcrossPadsAndTracks) {
    ASSERT_TRUE(Load(0));
    ASSERT_TRUE(Load(1));
    const auto a = SampleId("/kits/a.wav"), b = SampleId("/kits/b.wav");
    EXPECT_EQ(Edit(VOICE_OP_NEW, 0, "Kit").error, VOICE_ERROR_NONE);
    EXPECT_EQ(pool_.Find(a)->used_by, 2);
    EXPECT_TRUE(SfzLoader::TrackLoaded(0));
    EXPECT_EQ(Edit(VOICE_OP_SET_PAD_SAMPLE, 0, "", 0, a, 3).error, VOICE_ERROR_NONE);
    Edit(VOICE_OP_SET_PAD_SAMPLE, 0, "", 15, a, 7);
    Edit(VOICE_OP_SET_PAD_SAMPLE, 0, "", 0, b, 2);
    EXPECT_EQ(pool_.Find(a)->used_by, 3);  // pad 16 still holds it
    auto map = Edit(VOICE_OP_SET_PAD_SAMPLE, 0, "", 15, 0);
    EXPECT_EQ(pool_.Find(a)->used_by, 2);  // other Track remains
    EXPECT_EQ(map.pads[0].sample_id, b);
    EXPECT_EQ(map.pads[0].choke_group, 2);
    EXPECT_EQ(map.pads[15].sample_id, 0);
    EXPECT_EQ(SfzLoader::BoundSample(0), 0);  // a kit is a Voice binding
    EXPECT_EQ(Edit(VOICE_OP_SET_PAD_SAMPLE, 0, "", 16, a).error, VOICE_ERROR_BAD_FILE);
    EXPECT_EQ(Edit(VOICE_OP_SET_PAD_SAMPLE, 1, "", 0, a).error, VOICE_ERROR_BAD_FILE);
}
TEST_F(SfzLoaderTest, SparseKitSaveReloadPreservesPadAndCardIdentity) {
    ASSERT_TRUE(Load(1));
    const auto a = SampleId("/kits/a.wav");
    Edit(VOICE_OP_NEW, 0, "Sparse");
    Edit(VOICE_OP_SET_PAD_SAMPLE, 0, "", 15, a, 7);
    AllocationOpMessage policy;
    policy.request_id = 939001;
    AddressTrackVoice(policy, 0);
    policy.revision = EditOf(0).revision;
    policy.op = ALLOC_SET;
    policy.policy = {Allocation::PlayMode::Poly, 4, Allocation::StealFrom::OwnOnly};
    ASSERT_TRUE(SfzLoader::OnAllocationOp(policy));
    auto saved = Edit(VOICE_OP_SAVE, 0, "Sparse saved");
    ASSERT_EQ(saved.error, VOICE_ERROR_NONE);
    ASSERT_NE(MockFatFS::Instance().GetFile("0:/wavex/voices/Sparse saved.wxv"), nullptr);
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, 0));
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 1, 0));
    RemoveUnassignedVoices();
    ASSERT_EQ(pool_.Count(), 0u);
    ASSERT_TRUE(SfzLoader::Load(
        "0:/wavex/voices/Sparse saved.wxv", 2, pool_, memory_, io_.data(), io_.size()));
    EXPECT_EQ(AllocOf(2, ALLOC_SOUND).sound, policy.policy);
    auto loaded = Edit(VOICE_OP_GET_PAD_MAP, 2);
    EXPECT_EQ(loaded.editable, 1);
    EXPECT_STREQ(loaded.name, "Sparse saved");
    EXPECT_EQ(loaded.pads[0].sample_id, 0);
    const auto reloaded = SampleId("/kits/a.wav");
    EXPECT_NE(reloaded, a);
    EXPECT_EQ(loaded.pads[15].sample_id, reloaded);
    EXPECT_EQ(loaded.pads[15].choke_group, 7);
    EXPECT_EQ(loaded.pads[15].note, VOICE_PAD_FIRST_NOTE + 15);
    EXPECT_EQ(pool_.Find(reloaded)->used_by, 4);
}
TEST_F(SfzLoaderTest, FailedSaveNeverReplacesAnExistingCopy) {
    Edit(VOICE_OP_NEW, 0, "Empty");
    ASSERT_EQ(Edit(VOICE_OP_SAVE, 0, "Saved").error, VOICE_ERROR_NONE);
    auto& fs = MockFatFS::Instance();
    const auto original = *fs.GetFile("0:/wavex/voices/Saved.wxv");
    EXPECT_EQ(Edit(VOICE_OP_SAVE, 0, "Saved").error, VOICE_ERROR_EXISTS);
    EXPECT_EQ(*fs.GetFile("0:/wavex/voices/Saved.wxv"), original);
    fs.write_limit = 31;
    EXPECT_EQ(Edit(VOICE_OP_SAVE, 0, "Short").error, VOICE_ERROR_IO);
    EXPECT_EQ(fs.GetFile("0:/wavex/voices/Short.wxv"), nullptr);
    fs.write_limit = -1;
    fs.close_result = FR_DISK_ERR;
    EXPECT_EQ(Edit(VOICE_OP_SAVE, 0, "Close").error, VOICE_ERROR_IO);
    EXPECT_EQ(fs.GetFile("0:/wavex/voices/Close.wxv"), nullptr);
    fs.close_result = FR_OK;
    fs.rename_result = FR_DISK_ERR;
    EXPECT_EQ(Edit(VOICE_OP_SAVE, 0, "Rename").error, VOICE_ERROR_IO);
    EXPECT_EQ(fs.GetFile("0:/wavex/voices/Rename.wxv"), nullptr);
    EXPECT_EQ(*fs.GetFile("0:/wavex/voices/Saved.wxv"), original);
}

TEST_F(SfzLoaderTest, SaveWithSamplesCopiesIntoAFolderThatLoadsOnItsOwn) {
    ASSERT_TRUE(Load(0));
    auto& fs = MockFatFS::Instance();
    const auto a = *fs.GetFile("/kits/a.wav");
    ASSERT_EQ(SaveWithSamples(0, "Copy"), VOICE_ERROR_NONE);
    ASSERT_NE(fs.GetFile("0:/wavex/voices/Copy.wxv"), nullptr);
    ASSERT_NE(fs.GetFile("0:/wavex/voices/Copy/a.wav"), nullptr);
    EXPECT_EQ(*fs.GetFile("0:/wavex/voices/Copy/a.wav"), a);
    ASSERT_NE(fs.GetFile("0:/wavex/voices/Copy/b.wav"), nullptr);
    // The zones name the copies relative to the .wxv, so the folder is all
    // a load needs: take the originals away and it still loads.
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, 0));
    RemoveUnassignedVoices();
    ASSERT_EQ(pool_.Count(), 0u);
    fs.RemoveFile("/kits/a.wav");
    fs.RemoveFile("/kits/b.wav");
    ASSERT_TRUE(
        SfzLoader::Load("0:/wavex/voices/Copy.wxv", 2, pool_, memory_, io_.data(), io_.size()));
    EXPECT_NE(SampleId("0:/wavex/voices/Copy/a.wav"), 0);
    EXPECT_NE(SampleId("0:/wavex/voices/Copy/b.wav"), 0);
}
TEST_F(SfzLoaderTest, SaveWithSamplesCopiesASharedSampleOnceAndSuffixesANameClash) {
    ASSERT_TRUE(Load(1));
    AddResidentWave("/other/a.wav", 2000);  // several io-buffer chunks
    const auto kits = SampleId("/kits/a.wav"), other = SampleId("/other/a.wav");
    Edit(VOICE_OP_NEW, 0, "Clash");
    Edit(VOICE_OP_SET_PAD_SAMPLE, 0, "", 0, kits);
    Edit(VOICE_OP_SET_PAD_SAMPLE, 0, "", 1, other);
    Edit(VOICE_OP_SET_PAD_SAMPLE, 0, "", 2, kits);
    ASSERT_EQ(SaveWithSamples(0, "Clash"), VOICE_ERROR_NONE);
    auto& fs = MockFatFS::Instance();
    const std::string suffixed = "0:/wavex/voices/Clash/a-" + std::to_string(other) + ".wav";
    ASSERT_NE(fs.GetFile(suffixed.c_str()), nullptr);
    EXPECT_EQ(*fs.GetFile(suffixed.c_str()), *fs.GetFile("/other/a.wav"));
    EXPECT_EQ(*fs.GetFile("0:/wavex/voices/Clash/a.wav"), *fs.GetFile("/kits/a.wav"));
    ASSERT_TRUE(
        SfzLoader::Load("0:/wavex/voices/Clash.wxv", 3, pool_, memory_, io_.data(), io_.size()));
    const auto saved_map = Edit(VOICE_OP_GET_PAD_MAP, 3);
    const auto& pads = saved_map.pads;
    EXPECT_NE(pads[0].sample_id, 0);
    EXPECT_EQ(pads[2].sample_id, pads[0].sample_id);
    EXPECT_NE(pads[1].sample_id, pads[0].sample_id);
}
TEST_F(SfzLoaderTest, SaveWithSamplesRefusesBeforeCopyingAndCleansUpAFailedCopy) {
    ASSERT_TRUE(Load(0));
    auto& fs = MockFatFS::Instance();
    ASSERT_EQ(Edit(VOICE_OP_SAVE, 0, "Taken").error, VOICE_ERROR_NONE);
    EXPECT_EQ(SaveWithSamples(0, "Taken"), VOICE_ERROR_EXISTS);
    EXPECT_EQ(fs.GetDirectory("0:/wavex/voices/Taken"), nullptr);
    fs.free_clusters = 4;
    EXPECT_EQ(SaveWithSamples(0, "Full"), VOICE_ERROR_NO_SPACE);
    EXPECT_EQ(fs.GetDirectory("0:/wavex/voices/Full"), nullptr);
    fs.free_clusters = 1024 * 1024;
    fs.write_limit = 60;  // a.wav fits, b.wav is cut short
    EXPECT_EQ(SaveWithSamples(0, "Short"), VOICE_ERROR_NO_SPACE);
    fs.write_limit = -1;
    EXPECT_EQ(fs.GetFile("0:/wavex/voices/Short/b.wav"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/voices/Short.wxv"), nullptr);
    VoiceOpMessage flagged = VoiceOpFor(++next_request_, 0, VOICE_OP_SET_NAME, "Renamed");
    flagged.flags = VOICE_OP_FLAG_WITH_SAMPLES;
    EXPECT_EQ(Run(flagged).error, VOICE_ERROR_BAD_FILE);
    VoiceOpMessage unknown = VoiceOpFor(++next_request_, 0, VOICE_OP_SAVE, "Unknown");
    unknown.flags = 0x80;
    EXPECT_EQ(Run(unknown).error, VOICE_ERROR_BAD_FILE);
}
TEST_F(SfzLoaderTest, SaveWithSamplesNeverCopiesAFileOverItself) {
    ASSERT_TRUE(Load(0));
    ASSERT_EQ(SaveWithSamples(0, "Home"), VOICE_ERROR_NONE);
    auto& fs = MockFatFS::Instance();
    ASSERT_TRUE(
        SfzLoader::Load("0:/wavex/voices/Home.wxv", 1, pool_, memory_, io_.data(), io_.size()));
    const auto copy = *fs.GetFile("0:/wavex/voices/Home/a.wav");
    // The document is gone but its folder is not: saving under that name
    // again finds every sample already where it would copy it to.
    fs.RemoveFile("0:/wavex/voices/Home.wxv");
    ASSERT_EQ(SaveWithSamples(1, "Home"), VOICE_ERROR_NONE);
    EXPECT_EQ(*fs.GetFile("0:/wavex/voices/Home/a.wav"), copy);
    EXPECT_NE(fs.GetFile("0:/wavex/voices/Home.wxv"), nullptr);
}

TEST_F(SfzLoaderTest, ProjectSnapshotPreservesLiveNameUndoAndEditorRevision) {
    ASSERT_TRUE(Load(0));
    const auto before = EditOf(0);
    VoiceEditOpMessage edit;
    AddressTrackVoice(edit, 0);
    edit.request_id = 7000;
    edit.revision = before.revision;
    edit.op = VOICE_EDIT_FILTER;
    edit.sound.cutoff_hz = 1234;
    ASSERT_TRUE(SfzLoader::OnEditOp(edit));
    const auto changed = EditOf(0);
    ASSERT_TRUE(changed.dirty);
    const auto sample = SampleId("/kits/a.wav");
    const auto mask = pool_.Find(sample)->used_by;
    const char* path = "0:/wavex/projects/Session/track01.wxv";
    ASSERT_TRUE(SfzLoader::BeginProjectSnapshot(0, path));
    for (int i = 0; i < 1000 && SfzLoader::Busy(); ++i)
        SfzLoader::Pump(pool_, memory_, io_.data(), io_.size());
    ASSERT_FALSE(SfzLoader::Busy());
    EXPECT_EQ(SfzLoader::ProjectSnapshotError(), VOICE_ERROR_NONE);
    EXPECT_STREQ(SfzLoader::TrackName(0), "kit.sfz");
    EXPECT_EQ(EditOf(0).revision, changed.revision);
    EXPECT_TRUE(EditOf(0).dirty);
    EXPECT_EQ(pool_.Find(sample)->used_by, mask);
    ASSERT_TRUE(SfzLoader::Load(path, 1, pool_, memory_, io_.data(), io_.size()));
    EXPECT_FLOAT_EQ(EditOf(1).sound.cutoff_hz, 1234);
    EXPECT_STREQ(SfzLoader::TrackName(1), "kit.sfz");
    edit.request_id++;
    edit.revision = changed.revision;
    edit.op = VOICE_EDIT_REVERT;
    EXPECT_TRUE(SfzLoader::OnEditOp(edit));
    EXPECT_FLOAT_EQ(EditOf(0).sound.cutoff_hz, before.sound.cutoff_hz);
}

TEST_F(SfzLoaderTest, ProjectSnapshotRefusesFullCardAndUnadmittedDependencies) {
    ASSERT_TRUE(Load(0));
    auto& fs = MockFatFS::Instance();
    const char* path = "0:/wavex/projects/Session/track01.wxv";
    fs.free_clusters = 0;
    ASSERT_TRUE(SfzLoader::BeginProjectSnapshot(0, path));
    for (int i = 0; i < 1000 && SfzLoader::Busy(); ++i)
        SfzLoader::Pump(pool_, memory_, io_.data(), io_.size());
    EXPECT_EQ(SfzLoader::ProjectSnapshotError(), VOICE_ERROR_NO_SPACE);
    EXPECT_EQ(fs.GetFile(path), nullptr);
    fs.free_clusters = 1024 * 1024;
    fs.AddFile("/kits/a.wav", PcmWave(WAVEX_VOICE_MAX_RAM_SAMPLE_BYTES + 2));
    ASSERT_TRUE(SfzLoader::BeginProjectSnapshot(0, path));
    for (int i = 0; i < 1000 && SfzLoader::Busy(); ++i)
        SfzLoader::Pump(pool_, memory_, io_.data(), io_.size());
    EXPECT_EQ(SfzLoader::ProjectSnapshotError(), VOICE_ERROR_UNSUPPORTED_SAMPLE);
    EXPECT_EQ(fs.GetFile(path), nullptr);
    EXPECT_TRUE(SfzLoader::TrackLoaded(0));
    EXPECT_FALSE(SfzLoader::BeginProjectSnapshot(0, "0:/wavex/projects/../escape.wxv"));
}

TEST_F(SfzLoaderTest, SaveRejectsOversizedResidentDependencyAndPreservesTrackAndUndo) {
    AddResidentWave("/kits/large.wav", WAVEX_VOICE_MAX_RAM_SAMPLE_BYTES + 2);
    const auto sample = SampleId("/kits/large.wav");
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, sample));
    const auto original = pool_.Find(sample)->payload;
    const auto before = EditOf(0);
    VoiceEditOpMessage op;
    AddressTrackVoice(op, 0);
    op.request_id = 9000;
    op.revision = before.revision;
    op.op = VOICE_EDIT_FILTER;
    op.sound.cutoff_hz = 1234;
    ASSERT_TRUE(SfzLoader::OnEditOp(op));
    const auto edited = EditOf(0);

    const auto saved = Edit(VOICE_OP_SAVE, 0, "Too large");
    EXPECT_EQ(saved.error, VOICE_ERROR_UNSUPPORTED_SAMPLE);
    EXPECT_EQ(saved.completed_request_id, next_request_);
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/voices/Too large.wxv"), nullptr);
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/voices/.Too large-00000065.tmp"), nullptr);
    EXPECT_EQ(SfzLoader::BoundSample(0), sample);
    ASSERT_NE(pool_.Find(sample), nullptr);
    EXPECT_EQ(pool_.Find(sample)->used_by, 1);
    EXPECT_EQ(pool_.Find(sample)->payload.handle.len, original.handle.len);
    EXPECT_EQ(pool_.Find(sample)->payload.loaded_bytes, original.loaded_bytes);
    wxsamp_stats_t stats{};
    memory_.stats(&stats);
    EXPECT_EQ(stats.objects_alive, 1u);
    auto state = EditOf(0);
    EXPECT_EQ(state.revision, edited.revision);
    EXPECT_TRUE(state.dirty);
    EXPECT_FLOAT_EQ(state.sound.cutoff_hz, 1234);
    op.request_id++;
    op.revision = state.revision;
    op.op = VOICE_EDIT_REVERT;
    ASSERT_TRUE(SfzLoader::OnEditOp(op));
    EXPECT_FLOAT_EQ(EditOf(0).sound.cutoff_hz, before.sound.cutoff_hz);
}

TEST_F(SfzLoaderTest, SaveAtVoiceLimitRecallsStereoAfterPoolRelease) {
    AddResidentWave("/kits/boundary.wav", WAVEX_VOICE_MAX_RAM_SAMPLE_BYTES, 2);
    const auto sample = SampleId("/kits/boundary.wav");
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, sample));
    ASSERT_EQ(Edit(VOICE_OP_SAVE, 0, "Boundary").error, VOICE_ERROR_NONE);
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, 0));
    RemoveUnassignedVoices();
    ASSERT_EQ(pool_.Count(), 0u);
    ASSERT_TRUE(SfzLoader::Load("0:/wavex/voices/Boundary.wxv",
                                0,
                                pool_,
                                memory_,
                                io_.data(),
                                static_cast<uint32_t>(io_.size())));
    const auto* record = pool_.FindByPath("/kits/boundary.wav");
    ASSERT_NE(record, nullptr);
    EXPECT_EQ(record->payload.loaded_bytes, WAVEX_VOICE_MAX_RAM_SAMPLE_BYTES);
    EXPECT_EQ(record->payload.channels, 2);
}

TEST_F(SfzLoaderTest, SaveChecksCardDependenciesEvenWhenPoolMetadataIsValid) {
    ASSERT_TRUE(Load(0));
    auto& fs = MockFatFS::Instance();
    ASSERT_TRUE(fs.RemoveFile("/kits/b.wav"));
    EXPECT_EQ(Edit(VOICE_OP_SAVE, 0, "Missing").error, VOICE_ERROR_MISSING_SAMPLES);
    EXPECT_EQ(fs.GetFile("0:/wavex/voices/Missing.wxv"), nullptr);
    auto truncated = PcmWave();
    truncated.pop_back();
    fs.AddFile("/kits/b.wav", truncated);
    EXPECT_EQ(Edit(VOICE_OP_SAVE, 0, "Truncated").error, VOICE_ERROR_UNSUPPORTED_SAMPLE);
    EXPECT_EQ(fs.GetFile("0:/wavex/voices/Truncated.wxv"), nullptr);
    EXPECT_EQ(pool_.Count(), 2u);
    EXPECT_TRUE(SfzLoader::TrackLoaded(0));
    fs.AddFile("/kits/b.wav", PcmWave());
    EXPECT_EQ(Edit(VOICE_OP_SAVE, 0, "Recovered").error, VOICE_ERROR_NONE);
}
TEST_F(SfzLoaderTest, EmptyKitReloadAndLostReplyRecovery) {
    Edit(VOICE_OP_NEW, 0, "Empty");
    auto saved = Edit(VOICE_OP_SAVE, 0, "Empty");
    ASSERT_EQ(saved.error, VOICE_ERROR_NONE);
    auto read = Edit(VOICE_OP_GET_PAD_MAP, 0);
    EXPECT_EQ(read.completed_request_id, saved.completed_request_id);
    EXPECT_EQ(read.error, saved.error);
    ASSERT_TRUE(
        SfzLoader::Load("0:/wavex/voices/Empty.wxv", 1, pool_, memory_, io_.data(), io_.size()));
    read = Edit(VOICE_OP_GET_PAD_MAP, 1);
    EXPECT_EQ(read.loaded, 1);
    EXPECT_EQ(read.editable, 1);
    EXPECT_EQ(read.pads[15].sample_id, 0);
}

TEST_F(SfzLoaderTest, SaveChecksFreeSpaceBeforePublishingAndRetainsName) {
    ASSERT_EQ(Edit(VOICE_OP_NEW, 0, "Original").error, VOICE_ERROR_NONE);
    auto& fs = MockFatFS::Instance();
    fs.free_clusters = 0;
    auto reply = Edit(VOICE_OP_SAVE, 0, "Full");
    EXPECT_EQ(reply.error, VOICE_ERROR_NO_SPACE);
    EXPECT_STREQ(reply.name, "Original");
    EXPECT_EQ(fs.GetFile("0:/wavex/voices/Full.wxv"), nullptr);
    fs.free_result = FR_DISK_ERR;
    EXPECT_EQ(Edit(VOICE_OP_SAVE, 0, "Unknown").error, VOICE_ERROR_IO);
    EXPECT_EQ(fs.GetFile("0:/wavex/voices/Unknown.wxv"), nullptr);
}

TEST_F(SfzLoaderTest, KitReplacementGatesNewTriggersUntilStopAcknowledgement) {
    ASSERT_TRUE(Load(0));
    ASSERT_TRUE(Load(1));
    const auto old = SampleId("/kits/a.wav");
    ASSERT_TRUE(SfzLoader::Begin({900, 0, VOICE_OP_NEW, "New kit"}));
    EXPECT_TRUE(SfzLoader::TrackLoading(0));
    EXPECT_FALSE(SfzLoader::TrackLoading(1));
    EXPECT_EQ(SfzLoader::VoiceStopMask(), 1u);
    EXPECT_EQ(pool_.Find(old)->used_by, 3);
    SfzLoader::ConfirmVoicesStopped(pool_, memory_);
    EXPECT_FALSE(SfzLoader::TrackLoading(0));
    EXPECT_EQ(pool_.Find(old)->used_by, 2);
}
}  // namespace

TEST_F(SfzLoaderTest, PreparingOneTrackLeavesOtherPreparedTracksUntouched) {
    ASSERT_TRUE(Load(0));
    ASSERT_TRUE(Load(1));
    SfzLoader::SetLoadedSampleResolver({nullptr, [](const void*, uint16_t) {
                                            static const int16_t pcm[4]{};
                                            SampleRef ref;
                                            ref.data = pcm;
                                            ref.frames = 4;
                                            ref.sample_rate_hz = 48000;
                                            return ref;
                                        }});
    SequencerVoiceMap map;
    SfzLoader::PrepareSequencerVoices(map);
    ASSERT_EQ(map.tracks[0].count, 2);
    ASSERT_EQ(map.tracks[1].count, 2);
    const auto revision = map.tracks[1].revision;
    const auto resonance = map.tracks[1].zones[0].filter_resonance;
    VoiceSoundFilter filter;
    filter.resonance = 0.25f;
    ASSERT_TRUE(SfzLoader::SetVoiceSoundFilter(0, filter));
    filter.resonance = 0.5f;
    ASSERT_TRUE(SfzLoader::SetVoiceSoundFilter(1, filter));
    SfzLoader::PrepareSequencerVoices(map, 1);
    EXPECT_FLOAT_EQ(map.tracks[0].zones[0].filter_resonance, 0.25f);
    EXPECT_EQ(map.tracks[1].revision, revision);
    EXPECT_FLOAT_EQ(map.tracks[1].zones[0].filter_resonance, resonance);
    SfzLoader::PrepareSequencerVoices(map, 2);
    EXPECT_FLOAT_EQ(map.tracks[1].zones[0].filter_resonance, 0.5f);
}

TEST_F(SfzLoaderTest, PadSoundOverridesSurviveCopyAndReloadAndCanInheritAgain) {
    ASSERT_TRUE(Load(1));
    const auto a = SampleId("/kits/a.wav");
    Edit(VOICE_OP_NEW, 0, "Sounds");
    Edit(VOICE_OP_SET_PAD_SAMPLE, 0, "", 0, a);
    Edit(VOICE_OP_SET_PAD_SAMPLE, 0, "", 15, a);
    VoiceEnv env;
    env.attack_s = .0234f;
    env.decay_s = .4567f;
    env.sustain = .61f;
    ASSERT_TRUE(SfzLoader::SetVoiceEnv(0, env));
    VoicePadSoundOpMessage request = PadOp(900, 0, 15, PAD_SOUND_CUTOFF, a, 1234);
    ASSERT_TRUE(SfzLoader::OnPadSoundOp(request));
    EXPECT_FALSE(SfzLoader::OnPadSoundOp(request));  // replay never applies twice
    SfzLoader::PumpEditorReply();
    auto sound = WaveX::Comm::last_pad_sound;
    EXPECT_EQ(sound.own, 1);
    EXPECT_EQ(sound.cutoff_hz, 1234);
    EXPECT_EQ(sound.attack_ms, 23);
    EXPECT_EQ(sound.decay_ms, 457);
    EXPECT_EQ(sound.sustain, 610);
    request = PadOp(901, 0, 0, PAD_SOUND_GET, 0, 0);
    EXPECT_FALSE(SfzLoader::OnPadSoundOp(request));
    SfzLoader::PumpEditorReply();
    EXPECT_EQ(WaveX::Comm::last_pad_sound.own, 0);
    EXPECT_EQ(WaveX::Comm::last_pad_sound.cutoff_hz, 20000);
    EXPECT_EQ(WaveX::Comm::last_pad_sound.completed_request_id, 900u);
    ASSERT_EQ(Edit(VOICE_OP_SAVE, 0, "Sounds saved").error, VOICE_ERROR_NONE);
    ASSERT_TRUE(SfzLoader::Load(
        "0:/wavex/voices/Sounds saved.wxv", 2, pool_, memory_, io_.data(), io_.size()));
    request = PadOp(902, 2, 15, PAD_SOUND_GET, 0, 0);
    SfzLoader::OnPadSoundOp(request);
    SfzLoader::PumpEditorReply();
    sound = WaveX::Comm::last_pad_sound;
    EXPECT_EQ(sound.own, 1);
    EXPECT_EQ(sound.cutoff_hz, 1234);
    EXPECT_EQ(sound.decay_ms, 457);
    request = PadOp(903, 2, 15, PAD_SOUND_INHERIT, sound.sample_id, 0);
    EXPECT_TRUE(SfzLoader::OnPadSoundOp(request));
    SfzLoader::PumpEditorReply();
    EXPECT_EQ(WaveX::Comm::last_pad_sound.own, 0);
    EXPECT_EQ(WaveX::Comm::last_pad_sound.cutoff_hz, 20000);
}
TEST_F(SfzLoaderTest, PadAllocationEditsPersistThroughSaveAndAreNotSoundOverrides) {
    ASSERT_TRUE(Load(1));
    const auto a = SampleId("/kits/a.wav");
    Edit(VOICE_OP_NEW, 0, "Allocs");
    Edit(VOICE_OP_SET_PAD_SAMPLE, 0, "", 15, a);
    uint32_t id = 950;
    for (const auto& [op, value]: {std::pair<uint8_t, uint16_t>{PAD_SOUND_LIMIT, 3},
                                   {PAD_SOUND_STEAL, 2},
                                   {PAD_SOUND_PROTECT, 1}}) {
        VoicePadSoundOpMessage request = PadOp(id++, 0, 15, op, a, value);
        ASSERT_TRUE(SfzLoader::OnPadSoundOp(request));
    }
    SfzLoader::PumpEditorReply();
    auto sound = WaveX::Comm::last_pad_sound;
    EXPECT_EQ(sound.pad_limit, 3);
    EXPECT_EQ(sound.steal_group, 2);
    EXPECT_EQ(sound.protect, 1);
    EXPECT_EQ(sound.own, 0);  // allocation is not a sound override
    VoicePadSoundOpMessage bad = PadOp(id++, 0, 15, PAD_SOUND_LIMIT, a, 9);
    EXPECT_FALSE(SfzLoader::OnPadSoundOp(bad));
    ASSERT_EQ(Edit(VOICE_OP_SAVE, 0, "Allocs saved").error, VOICE_ERROR_NONE);
    ASSERT_TRUE(SfzLoader::Load(
        "0:/wavex/voices/Allocs saved.wxv", 2, pool_, memory_, io_.data(), io_.size()));
    SfzLoader::OnPadSoundOp(PadOp(id++, 2, 15, PAD_SOUND_GET, 0, 0));
    SfzLoader::PumpEditorReply();
    sound = WaveX::Comm::last_pad_sound;
    EXPECT_EQ(sound.pad_limit, 3);
    EXPECT_EQ(sound.steal_group, 2);
    EXPECT_EQ(sound.protect, 1);
    // Inherit restores sound overrides only.
    VoicePadSoundOpMessage cutoff = PadOp(id++, 2, 15, PAD_SOUND_CUTOFF, sound.sample_id, 900);
    ASSERT_TRUE(SfzLoader::OnPadSoundOp(cutoff));
    VoicePadSoundOpMessage inherit = PadOp(id++, 2, 15, PAD_SOUND_INHERIT, sound.sample_id, 0);
    ASSERT_TRUE(SfzLoader::OnPadSoundOp(inherit));
    SfzLoader::PumpEditorReply();
    EXPECT_EQ(WaveX::Comm::last_pad_sound.own, 0);
    EXPECT_EQ(WaveX::Comm::last_pad_sound.pad_limit, 3);
    EXPECT_EQ(WaveX::Comm::last_pad_sound.protect, 1);
}
TEST_F(SfzLoaderTest, PadSoundRejectsEmptyStaleBusyAndMalformedEdits) {
    ASSERT_TRUE(Load(1));
    const auto a = SampleId("/kits/a.wav"), b = SampleId("/kits/b.wav");
    Edit(VOICE_OP_NEW, 0, "Sounds");
    Edit(VOICE_OP_SET_PAD_SAMPLE, 0, "", 0, a);
    VoicePadSoundOpMessage request = PadOp(901, 0, 0, PAD_SOUND_ATTACK, b, 200);
    EXPECT_FALSE(SfzLoader::OnPadSoundOp(request));
    SfzLoader::PumpEditorReply();
    EXPECT_EQ(WaveX::Comm::last_pad_sound.error, VOICE_ERROR_BAD_FILE);
    request = PadOp(902, 0, 15, PAD_SOUND_ATTACK, a, 200);
    EXPECT_FALSE(SfzLoader::OnPadSoundOp(request));
    request = PadOp(903, 0, 0, PAD_SOUND_SUSTAIN, a, 1001);
    EXPECT_FALSE(SfzLoader::OnPadSoundOp(request));
    ASSERT_TRUE(SfzLoader::Begin(VoiceOpFor(800, 0, VOICE_OP_SAVE, "Busy save")));
    request = PadOp(904, 0, 0, PAD_SOUND_DECAY, a, 200);
    EXPECT_FALSE(SfzLoader::OnPadSoundOp(request));
    SfzLoader::PumpEditorReply();
    EXPECT_EQ(WaveX::Comm::last_pad_sound.error, VOICE_ERROR_BUSY);
    EXPECT_EQ(WaveX::Comm::last_pad_sound.own, 0);
    request = PadOp(905, 0, 0, PAD_SOUND_GET, 0, 0);
    SfzLoader::OnPadSoundOp(request);
    SfzLoader::PumpEditorReply();
    EXPECT_EQ(WaveX::Comm::last_pad_sound.completed_request_id, 904u);
    EXPECT_EQ(WaveX::Comm::last_pad_sound.error, VOICE_ERROR_BUSY);
}

TEST_F(SfzLoaderTest, PadSoundPreparationChangesOnlyFutureSnapshotOnSelectedTrack) {
    ASSERT_TRUE(Load(1));
    const auto a = SampleId("/kits/a.wav");
    Edit(VOICE_OP_NEW, 0, "Snapshot kit");
    Edit(VOICE_OP_SET_PAD_SAMPLE, 0, "", 15, a);
    SfzLoader::SetLoadedSampleResolver({nullptr, [](const void*, uint16_t) {
                                            static const int16_t pcm[64]{};
                                            SampleRef ref;
                                            ref.data = pcm;
                                            ref.frames = 64;
                                            ref.sample_rate_hz = 48000;
                                            return ref;
                                        }});
    SequencerVoiceMap map;
    SfzLoader::PrepareSequencerVoices(map);
    const auto other_revision = map.tracks[1].revision;
    VoiceTriggerParams old[4], updated[4];
    ASSERT_EQ(map.Resolve(0, VOICE_PAD_FIRST_NOTE + 15, 100, old), 1);
    ASSERT_TRUE(SfzLoader::OnPadSoundOp(PadOp(900, 0, 15, PAD_SOUND_CUTOFF, a, 777)));
    EXPECT_FLOAT_EQ(map.tracks[0].zones[0].filter_cutoff_hz, 20000);
    SfzLoader::PrepareSequencerVoices(map, 1);
    ASSERT_EQ(map.Resolve(0, VOICE_PAD_FIRST_NOTE + 15, 100, updated), 1);
    EXPECT_FLOAT_EQ(old[0].filter_cutoff_hz, 20000);
    EXPECT_FALSE(old[0].own_filter_env);
    EXPECT_FLOAT_EQ(updated[0].filter_cutoff_hz, 777);
    EXPECT_TRUE(updated[0].own_filter_env);
    EXPECT_EQ(map.tracks[1].revision, other_revision);
}

namespace {
TEST_F(SfzLoaderTest, TrackReadbackReportsAuthoritativeRoutingAndCurrentBinding) {
    SfzLoader::OnTrackStateRequest({51, 15});
    SfzLoader::PumpEditorReply();
    auto s = WaveX::Comm::last_track_state;
    EXPECT_EQ(s.request_id, 51u);
    EXPECT_EQ(s.valid, 1);
    EXPECT_EQ(s.loaded, 0);
    EXPECT_EQ(s.midi_in, 16);
    ASSERT_TRUE(Load(15));
    ASSERT_TRUE(SfzLoader::SetTrackMidiIn(15, TRACK_MIDI_IN_OFF));
    ASSERT_TRUE(SfzLoader::SetTrackPriority(15, 99));
    SfzLoader::OnTrackStateRequest({52, 15});
    SfzLoader::PumpEditorReply();
    s = WaveX::Comm::last_track_state;
    EXPECT_EQ(s.request_id, 52u);
    EXPECT_EQ(s.loaded, 1);
    EXPECT_EQ(s.midi_in, TRACK_MIDI_IN_OFF);
    EXPECT_EQ(s.priority, 99);
    EXPECT_STREQ(s.name, "kit.sfz");
    EXPECT_EQ(SfzLoader::TrackMidiIn(0), 1);
    SfzLoader::OnTrackStateRequest({53, 16});
    SfzLoader::PumpEditorReply();
    EXPECT_EQ(WaveX::Comm::last_track_state.valid, 0);
    EXPECT_EQ(WaveX::Comm::last_track_state.request_id, 53u);
}
}  // namespace

namespace {
VoiceKeyMapSyncMessage KeyRead(uint8_t track, uint32_t id = 998) {
    VoiceKeyMapOpMessage m;
    AddressTrackVoice(m, 0);
    m.request_id = id;
    AddressTrackVoice(m, track);
    SfzLoader::OnKeyMapOp(m);
    SfzLoader::PumpEditorReply();
    return WaveX::Comm::last_key_map;
}

TEST_F(SfzLoaderTest, AssignRangePublishesSampleAndRangeTogetherAndRejectsStaleRevision) {
    ASSERT_TRUE(Load(0));
    const auto before = KeyRead(0);
    VoiceKeyMapOpMessage m;
    AddressTrackVoice(m, 0);
    m.request_id = 91001;
    m.revision = before.revision;
    m.op = KEY_MAP_ASSIGN_RANGE;
    m.zone = 2;
    m.value = {before.zones[0].sample_id, 64, 127, 12, 100, 96};
    SfzLoader::OnKeyMapOp(m);
    EXPECT_EQ(KeyRead(0).zones[2].sample_id, 0);
    SfzLoader::ConfirmVoicesStopped(pool_, memory_);
    const auto after = KeyRead(0);
    EXPECT_EQ(std::memcmp(&after.zones[2], &m.value, sizeof(m.value)), 0);
    m.request_id++;
    m.zone = 3;
    SfzLoader::OnKeyMapOp(m);
    EXPECT_EQ(KeyRead(0).error, VOICE_ERROR_BAD_FILE);
    EXPECT_EQ(KeyRead(0).zones[3].sample_id, 0);
}
TEST_F(SfzLoaderTest, MapConversionPreservesSamplesAndSupportsPadAssignment) {
    ASSERT_TRUE(Load(0));
    ASSERT_TRUE(Load(1));
    auto before = KeyRead(0);
    const auto sample = before.zones[0].sample_id;
    VoiceOpMessage mode = VoiceOpFor(92001, 0, VOICE_OP_SET_MAP_MODE, "");
    mode.reserved = 1;
    mode.revision = before.revision;
    ASSERT_TRUE(SfzLoader::Begin(mode));
    EXPECT_EQ(SfzLoader::VoiceStopMask(), 1u);
    SfzLoader::ConfirmVoicesStopped(pool_, memory_);
    SfzLoader::PumpEditorReply();
    auto pads = WaveX::Comm::last_pad_map;
    ASSERT_EQ(pads.error, VOICE_ERROR_NONE);
    EXPECT_EQ(pads.mode, 1);
    EXPECT_EQ(pads.pads[0].sample_id, sample);
    EXPECT_EQ(KeyRead(1).mode, 0);
    const auto used = pool_.Find(sample)->used_by;
    VoiceOpMessage assign = VoiceOpFor(92002, 0, VOICE_OP_SET_PAD_SAMPLE, "");
    assign.revision = pads.revision;
    assign.pad_index = 15;
    assign.pad_sample_id = sample;
    ASSERT_TRUE(SfzLoader::Begin(assign));
    SfzLoader::ConfirmVoicesStopped(pool_, memory_);
    const auto second = KeyRead(0, 92003);
    EXPECT_EQ(second.zones[15].sample_id, sample);
    EXPECT_EQ(second.zones[15].key_lo, VOICE_PAD_FIRST_NOTE + 15);
    EXPECT_EQ(pool_.Find(sample)->used_by, used);
    mode.request_id = 92004;
    mode.revision = second.revision;
    mode.reserved = 0;
    ASSERT_TRUE(SfzLoader::Begin(mode));
    SfzLoader::ConfirmVoicesStopped(pool_, memory_);
    auto keys = KeyRead(0, 92005);
    EXPECT_EQ(keys.mode, 0);
    EXPECT_EQ(keys.zones[15].sample_id, sample);
    EXPECT_EQ(keys.zones[15].key_lo, VOICE_PAD_FIRST_NOTE + 15);
    mode.request_id = 92006;  // stale conversion never changes the sound
    mode.reserved = 1;
    EXPECT_FALSE(SfzLoader::Begin(mode));
    EXPECT_EQ(KeyRead(0).mode, 0);
}
TEST_F(SfzLoaderTest, MapConversionRejectsHiddenZonesBeforeChangingAnything) {
    ASSERT_TRUE(Load(0));
    auto state = KeyRead(0);
    VoiceKeyMapOpMessage m;
    AddressTrackVoice(m, 0);
    m.request_id = 93001;
    m.revision = state.revision;
    m.op = KEY_MAP_ASSIGN;
    m.zone = 31;
    m.value.sample_id = state.zones[0].sample_id;
    SfzLoader::OnKeyMapOp(m);
    SfzLoader::ConfirmVoicesStopped(pool_, memory_);
    state = KeyRead(0, 93002);
    VoiceOpMessage mode = VoiceOpFor(93003, 0, VOICE_OP_SET_MAP_MODE, "");
    mode.reserved = 1;
    mode.revision = state.revision;
    ASSERT_TRUE(SfzLoader::Begin(mode));
    SfzLoader::ConfirmVoicesStopped(pool_, memory_);
    const auto after = KeyRead(0, 93004);
    EXPECT_EQ(after.error, VOICE_ERROR_TOO_MANY_REGIONS);
    EXPECT_EQ(after.mode, 0);
    EXPECT_EQ(after.revision, state.revision);
    EXPECT_EQ(std::memcmp(after.zones, state.zones, sizeof(state.zones)), 0);
    EXPECT_EQ(KeyRead(0).zones[1].key_lo, 61);
}
TEST_F(SfzLoaderTest, PadRequestsRejectANonzeroReservedByteBeforeReadingOrWriting) {
    ASSERT_EQ(Edit(VOICE_OP_NEW, 0, "Pads").error, VOICE_ERROR_NONE);
    const auto before = KeyRead(0);
    for (const uint8_t reserved: {uint8_t{1}, uint8_t{2}, uint8_t{255}}) {
        VoiceOpMessage read = VoiceOpFor(++next_request_, 0, VOICE_OP_GET_PAD_MAP, "");
        read.reserved = reserved;
        SfzLoader::Begin(read);
        SfzLoader::PumpEditorReply();
        EXPECT_EQ(WaveX::Comm::last_pad_map.error, VOICE_ERROR_BAD_FILE);
        VoiceOpMessage write = VoiceOpFor(++next_request_, 0, VOICE_OP_SET_PAD_SAMPLE, "");
        write.reserved = reserved;
        write.revision = before.revision;
        EXPECT_FALSE(SfzLoader::Begin(write));
        EXPECT_FALSE(SfzLoader::VoiceStopPending());
        EXPECT_EQ(KeyRead(0).revision, before.revision);
    }
}
TEST_F(SfzLoaderTest, SavePreflightIncludesSparseHighZoneWithoutStoppingVoices) {
    ASSERT_TRUE(Load(0));
    AddResidentWave("/kits/large.wav", WAVEX_VOICE_MAX_RAM_SAMPLE_BYTES + 4, 2);
    const auto sample = SampleId("/kits/large.wav");
    VoiceKeyMapOpMessage assign;
    AddressTrackVoice(assign, 0);
    assign.request_id = 91000;
    assign.revision = KeyRead(0).revision;
    assign.zone = 31;
    assign.op = KEY_MAP_ASSIGN;
    assign.value.sample_id = sample;
    EXPECT_FALSE(SfzLoader::OnKeyMapOp(assign));
    SfzLoader::ConfirmVoicesStopped(pool_, memory_);
    ASSERT_EQ(KeyRead(0, 91001).zones[31].sample_id, sample);

    ASSERT_TRUE(SfzLoader::Begin(VoiceOpFor(91002, 0, VOICE_OP_SAVE, "Sparse zone")));
    unsigned passes = 0;
    while (SfzLoader::Busy() && passes < 100) {
        EXPECT_FALSE(SfzLoader::VoiceStopPending());
        EXPECT_FALSE(SfzLoader::TrackLoading(0));
        SfzLoader::Pump(pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size()));
        ++passes;
    }
    EXPECT_FALSE(SfzLoader::Busy());
    // Snapshot plus one pass for each of the three populated dependencies.
    EXPECT_GE(passes, 4u);
    SfzLoader::PumpEditorReply();
    EXPECT_EQ(WaveX::Comm::last_pad_map.error, VOICE_ERROR_UNSUPPORTED_SAMPLE);
    EXPECT_EQ(WaveX::Comm::last_pad_map.completed_request_id, 91002u);
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/voices/Sparse zone.wxv"), nullptr);
    ASSERT_NE(pool_.Find(sample), nullptr);
    EXPECT_EQ(pool_.Find(sample)->used_by, 1);
    EXPECT_EQ(pool_.Count(), 3u);
}

TEST_F(SfzLoaderTest, ModulatorEditsPreserveAllEnvelopesAndRoutesAcrossWxvRecall) {
    ASSERT_TRUE(Load(0));
    VoiceModOpMessage m;
    AddressTrackVoice(m, 0);
    m.request_id = 99001;
    AddressTrackVoice(m, 0);
    m.revision = ModOf(0).revision;
    m.op = VOICE_MOD_SET_ENV;
    m.index = 2;
    m.envelope = {.023f, .45f, .67f, .89f};
    ASSERT_TRUE(SfzLoader::OnModOp(m));
    const auto applied = ModOf(0);
    EXPECT_FLOAT_EQ(applied.envelopes[2].attack_s, .023f);
    EXPECT_FALSE(SfzLoader::OnModOp(m));
    EXPECT_EQ(ModOf(0).revision, applied.revision);
    m.request_id++;
    m.index = 1;
    EXPECT_FALSE(SfzLoader::OnModOp(m));  // old revision
    EXPECT_EQ(ModOf(0).error, VOICE_ERROR_BAD_FILE);
    m.request_id++;
    m.revision = applied.revision;
    m.op = VOICE_MOD_SET_SLOT;
    m.index = 7;
    m.slot = {SRC_ENV_AUX, DEST_PITCH, -25000, CURVE_LINEAR, 0};
    ASSERT_TRUE(SfzLoader::OnModOp(m));
    EXPECT_EQ(SfzLoader::GetModSlots(0)[7].source, SRC_ENV_AUX);
    EXPECT_FALSE(SfzLoader::VoiceStopPending());
    EXPECT_EQ(Edit(VOICE_OP_SAVE, 0, "Three envelopes").error, VOICE_ERROR_NONE);
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, 0));
    ASSERT_TRUE(SfzLoader::Load("0:/wavex/voices/Three envelopes.wxv",
                                0,
                                pool_,
                                memory_,
                                io_.data(),
                                static_cast<uint32_t>(io_.size())));
    const auto restored = ModOf(0);
    EXPECT_FLOAT_EQ(restored.envelopes[2].attack_s, .023f);
    EXPECT_FLOAT_EQ(restored.envelopes[2].release_s, .89f);
    EXPECT_EQ(restored.slots[7].source, SRC_ENV_AUX);
    EXPECT_EQ(restored.slots[7].depth, -25000);
    // A legacy amp edit must invalidate an outstanding touch snapshot.
    auto env = *SfzLoader::GetVoiceEnv(0);
    env.attack_s = .1f;
    ASSERT_TRUE(SfzLoader::SetVoiceEnv(0, env));
    m.request_id++;
    m.revision = restored.revision;
    EXPECT_FALSE(SfzLoader::OnModOp(m));
}
TEST_F(SfzLoaderTest, KeyboardRangesRejectStaleEditsAndKeepOtherZones) {
    ASSERT_TRUE(Load(0));
    auto state = KeyRead(0);
    ASSERT_EQ(state.loaded, 1);
    ASSERT_EQ(state.mode, 0);
    VoiceKeyMapOpMessage m;
    AddressTrackVoice(m, 0);
    m.request_id = 1001;
    m.revision = state.revision;
    AddressTrackVoice(m, 0);
    m.zone = 0;
    m.op = KEY_MAP_SET_RANGE;
    m.expected_sample = state.zones[0].sample_id;
    m.value = {m.expected_sample, 30, 65, 1, 63, 48};
    ASSERT_TRUE(SfzLoader::OnKeyMapOp(m));
    state = KeyRead(0);
    EXPECT_EQ(state.zones[0].root_note, 48);
    EXPECT_EQ(state.zones[0].vel_hi, 63);
    EXPECT_EQ(state.zones[1].key_lo, 61);
    EXPECT_FALSE(SfzLoader::VoiceStopPending());
    EXPECT_FALSE(SfzLoader::OnKeyMapOp(m));  // replay cannot increment revision
    EXPECT_EQ(KeyRead(0).revision, state.revision);
    m.request_id = 1002;  // stale generation, even though sample still matches
    EXPECT_FALSE(SfzLoader::OnKeyMapOp(m));
    EXPECT_EQ(KeyRead(0).error, VOICE_ERROR_BAD_FILE);
    ASSERT_TRUE(Load(0));
    EXPECT_FALSE(SfzLoader::OnKeyMapOp(m));
}
TEST_F(SfzLoaderTest, SparseKeyboardAssignmentStopsOnlyItsTrackAndRetainsSharedSamples) {
    ASSERT_TRUE(Load(1));
    const auto sample = SampleId("/kits/a.wav");
    ASSERT_EQ(Edit(VOICE_OP_NEW_KEYBOARD, 0, "Keys").error, VOICE_ERROR_NONE);
    auto state = KeyRead(0);
    ASSERT_EQ(state.mode, 0);
    ASSERT_EQ(state.loaded, 1);
    VoiceKeyMapOpMessage m;
    AddressTrackVoice(m, 0);
    m.request_id = 2001;
    m.revision = state.revision;
    AddressTrackVoice(m, 0);
    m.zone = 31;
    m.op = KEY_MAP_ASSIGN;
    m.value.sample_id = sample;
    SfzLoader::OnKeyMapOp(m);
    EXPECT_EQ(SfzLoader::VoiceStopMask(), 1u);
    EXPECT_EQ(KeyRead(0).zones[31].sample_id, 0);
    SfzLoader::ConfirmVoicesStopped(pool_, memory_);
    state = KeyRead(0);
    EXPECT_EQ(state.zones[31].sample_id, sample);
    EXPECT_EQ(pool_.Find(sample)->used_by, 3);
    m.request_id = 2002;
    m.revision = state.revision;
    m.expected_sample = sample;
    m.value.sample_id = 0;
    SfzLoader::OnKeyMapOp(m);
    SfzLoader::ConfirmVoicesStopped(pool_, memory_);
    EXPECT_EQ(KeyRead(0).zones[31].sample_id, 0);
    ASSERT_NE(pool_.Find(sample), nullptr);
    EXPECT_EQ(pool_.Find(sample)->used_by, 2);
}
TEST_F(SfzLoaderTest, KeyAssignmentKeepsOwnedSampleProtectedDuringVoiceBarrier) {
    ASSERT_TRUE(Load(0));
    auto state = KeyRead(0);
    VoiceKeyMapOpMessage m;
    AddressTrackVoice(m, 0);
    m.request_id = 3001;
    m.revision = state.revision;
    m.op = KEY_MAP_ASSIGN;
    m.expected_sample = state.zones[0].sample_id;
    m.value.sample_id = state.zones[1].sample_id;
    SfzLoader::OnKeyMapOp(m);
    EXPECT_FALSE(pool_.Remove(m.expected_sample));
    SfzLoader::ConfirmVoicesStopped(pool_, memory_);
    EXPECT_EQ(KeyRead(0).error, VOICE_ERROR_NONE);
    EXPECT_EQ(KeyRead(0).zones[0].sample_id, m.value.sample_id);
}
}  // namespace

namespace {
TEST_F(SfzLoaderTest, SparseKeyboardRangesSaveReloadAndPublishOnlyFutureResolution) {
    ASSERT_TRUE(Load(1));
    const auto sample = SampleId("/kits/a.wav");
    ASSERT_EQ(Edit(VOICE_OP_NEW_KEYBOARD, 0, "Split").error, VOICE_ERROR_NONE);
    auto state = KeyRead(0);
    VoiceKeyMapOpMessage m;
    AddressTrackVoice(m, 0);
    m.request_id = 4001;
    m.revision = state.revision;
    m.zone = 31;
    m.op = KEY_MAP_ASSIGN;
    m.value.sample_id = sample;
    SfzLoader::OnKeyMapOp(m);
    SfzLoader::ConfirmVoicesStopped(pool_, memory_);
    state = KeyRead(0);
    SfzLoader::SetLoadedSampleResolver({nullptr, [](const void*, uint16_t) {
                                            static const int16_t pcm[4]{};
                                            SampleRef ref;
                                            ref.data = pcm;
                                            ref.frames = 4;
                                            ref.sample_rate_hz = 48000;
                                            return ref;
                                        }});
    SequencerVoiceMap previous, updated;
    SfzLoader::PrepareSequencerVoices(previous);
    m.request_id = 4002;
    m.revision = state.revision;
    m.op = KEY_MAP_SET_RANGE;
    m.expected_sample = sample;
    m.value = {sample, 24, 72, 64, 127, 48};
    ASSERT_TRUE(SfzLoader::OnKeyMapOp(m));
    SfzLoader::PrepareSequencerVoices(updated);
    VoiceTriggerParams triggers[4];
    EXPECT_EQ(previous.Resolve(0, 60, 63, triggers), 1);
    EXPECT_EQ(updated.Resolve(0, 60, 63, triggers), 0);
    EXPECT_EQ(updated.Resolve(0, 24, 64, triggers), 1);
    EXPECT_EQ(updated.Resolve(0, 72, 127, triggers), 1);
    EXPECT_EQ(updated.Resolve(0, 73, 100, triggers), 0);
    EXPECT_EQ(Edit(VOICE_OP_SAVE, 0, "Key split saved").error, VOICE_ERROR_NONE);
    SfzLoader::BindSample(pool_, memory_, 0, 0);
    SfzLoader::BindSample(pool_, memory_, 1, 0);
    RemoveUnassignedVoices();
    ASSERT_EQ(pool_.Count(), 0u);
    ASSERT_TRUE(SfzLoader::Load(
        "0:/wavex/voices/Key split saved.wxv", 2, pool_, memory_, io_.data(), io_.size()));
    state = KeyRead(2);
    EXPECT_EQ(state.zones[0].sample_id, 0);
    EXPECT_NE(state.zones[31].sample_id, 0);
    EXPECT_EQ(state.zones[31].key_lo, 24);
    EXPECT_EQ(state.zones[31].key_hi, 72);
    EXPECT_EQ(state.zones[31].vel_lo, 64);
    EXPECT_EQ(state.zones[31].vel_hi, 127);
    EXPECT_EQ(state.zones[31].root_note, 48);
}
}  // namespace

namespace {
TEST_F(SfzLoaderTest, NamedAndSplitKeyboardMapsAreVoiceBindings) {
    ASSERT_TRUE(Load(1));
    const auto sample = SampleId("/kits/a.wav");
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, sample));
    EXPECT_EQ(SfzLoader::BoundSample(0), sample);
    auto state = KeyRead(0);
    VoiceKeyMapOpMessage m;
    AddressTrackVoice(m, 0);
    m.request_id = 5101;
    m.revision = state.revision;
    m.op = KEY_MAP_SET_RANGE;
    m.expected_sample = sample;
    m.value = {sample, 24, 72, 1, 127, 60};
    ASSERT_TRUE(SfzLoader::OnKeyMapOp(m));
    EXPECT_EQ(SfzLoader::BoundSample(0), 0);
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, sample));
    EXPECT_EQ(Edit(VOICE_OP_SET_NAME, 0, "Named keys").error, VOICE_ERROR_NONE);
    EXPECT_EQ(SfzLoader::BoundSample(0), 0);
}
}  // namespace

TEST_F(SfzLoaderTest, ClearingOneZoneRetainsSamplesStillOwnedByAnotherZone) {
    WaveX::Wxv::VoiceFile doc;
    std::strcpy(doc.name, "Shared map");
    doc.osc.zone_count = 3;
    std::strcpy(doc.osc.zones[0].path, "/kits/a.wav");
    doc.osc.zones[1].index = 1;
    std::strcpy(doc.osc.zones[1].path, "/kits/a.wav");
    doc.osc.zones[2].index = 31;
    std::strcpy(doc.osc.zones[2].path, "/kits/b.wav");
    std::vector<uint8_t> bytes;
    WaveX::Wxcf::IoContext io{&bytes,
                              nullptr,
                              [](void* context, const void* source, size_t count) {
                                  auto& destination = *static_cast<std::vector<uint8_t>*>(context);
                                  const auto* first = static_cast<const uint8_t*>(source);
                                  destination.insert(destination.end(), first, first + count);
                                  return true;
                              },
                              nullptr};
    ASSERT_EQ(WaveX::Wxv::Write(io, doc), WaveX::Wxv::Result::Ok);
    MockFatFS::Instance().AddFile("/kits/dual.wxv", bytes);
    ASSERT_TRUE(SfzLoader::Load(
        "/kits/dual.wxv", 0, pool_, memory_, io_.data(), static_cast<uint32_t>(io_.size())));
    ASSERT_EQ(pool_.Count(), 2u);
    const auto sample = SampleId("/kits/a.wav");
    auto state = KeyRead(0);
    VoiceKeyMapOpMessage clear;
    AddressTrackVoice(clear, 0);
    clear.request_id = 3001;
    clear.revision = state.revision;
    AddressTrackVoice(clear, 0);
    clear.zone = 0;
    clear.op = KEY_MAP_ASSIGN;
    clear.expected_sample = sample;
    clear.value.sample_id = 0;
    EXPECT_FALSE(SfzLoader::OnKeyMapOp(clear));  // queued; not yet applied
    ASSERT_EQ(SfzLoader::VoiceStopMask(), 1u);
    SfzLoader::ConfirmVoicesStopped(pool_, memory_);
    EXPECT_EQ(KeyRead(0).zones[0].sample_id, 0);
    ASSERT_NE(pool_.Find(sample), nullptr);
    EXPECT_EQ(pool_.Find(sample)->used_by, 1);
    EXPECT_EQ(SfzLoader::BoundSample(0), 0);
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, 0));
    EXPECT_EQ(pool_.Count(), 2u);
    RemoveUnassignedVoices();
    EXPECT_EQ(pool_.Count(), 0u);
}

TEST_F(SfzLoaderTest, OscillatorSettingsPreserveOwnershipAndRejectStaleEdits) {
    ASSERT_TRUE(Load(0));
    VoiceOscOpMessage request;
    AddressTrackVoice(request, 0);
    request.request_id = 4000;
    EXPECT_FALSE(SfzLoader::OnOscOp(request));
    SfzLoader::PumpEditorReply();
    auto reply = WaveX::Comm::last_osc;
    ASSERT_EQ(reply.valid, 1);
    ASSERT_EQ(reply.zones, 2);
    EXPECT_EQ(pool_.Count(), 2u);
    request.request_id++;
    request.revision = reply.revision;
    request.op = VOICE_OSC_SET;
    request.value = {0.75f, 12, -25, 0, 0};
    ASSERT_TRUE(SfzLoader::OnOscOp(request));
    SfzLoader::PumpEditorReply();
    reply = WaveX::Comm::last_osc;
    EXPECT_FLOAT_EQ(reply.value.level, 0.75f);
    EXPECT_EQ(reply.value.coarse, 12);
    EXPECT_EQ(reply.value.keytrack, 0);
    EXPECT_EQ(reply.zones, 2);
    EXPECT_FALSE(SfzLoader::VoiceStopPending());  // no source was invalidated
    ASSERT_NE(reply.revision, request.revision);
    EXPECT_FALSE(SfzLoader::OnOscOp(request));  // duplicate delivery is idempotent
    request.request_id++;
    request.value.level = 0.5f;
    EXPECT_FALSE(SfzLoader::OnOscOp(request));  // stale revision
    SfzLoader::PumpEditorReply();
    EXPECT_EQ(WaveX::Comm::last_osc.error, VOICE_ERROR_BAD_FILE);
    EXPECT_FLOAT_EQ(WaveX::Comm::last_osc.value.level, 0.75f);
    ASSERT_NE(pool_.Find(SampleId("/kits/a.wav")), nullptr);
    EXPECT_EQ(pool_.Find(SampleId("/kits/a.wav"))->used_by, 1);
    EXPECT_EQ(Edit(VOICE_OP_SAVE, 0, "Osc settings").error, VOICE_ERROR_NONE);
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, 0));
    RemoveUnassignedVoices();
    EXPECT_EQ(pool_.Count(), 0u);
    ASSERT_TRUE(SfzLoader::Load("0:/wavex/voices/Osc settings.wxv",
                                0,
                                pool_,
                                memory_,
                                io_.data(),
                                static_cast<uint32_t>(io_.size())));
    request.request_id++;
    request.op = VOICE_OSC_GET;
    AddressTrackVoice(request, 0);  // the recalled file is a new Voice
    SfzLoader::OnOscOp(request);
    SfzLoader::PumpEditorReply();
    EXPECT_EQ(WaveX::Comm::last_osc.zones, 2);
    EXPECT_FLOAT_EQ(WaveX::Comm::last_osc.value.level, 0.75f);
    EXPECT_EQ(WaveX::Comm::last_osc.value.fine, -25);
}

TEST_F(SfzLoaderTest, TwoLfoSettingsUseTrackRevisionsAndSurviveWxvRecall) {
    ASSERT_TRUE(Load(0));
    VoiceLfoOpMessage m;
    AddressTrackVoice(m, 0);
    m.request_id = 99501;
    AddressTrackVoice(m, 0);
    m.index = 1;
    m.op = VOICE_LFO_SET;
    m.revision = LfoOf(0).revision;
    m.value = {4, 0, 0, 1, 5.25f, .125f, .75f};
    ASSERT_TRUE(SfzLoader::OnLfoOp(m));
    auto state = LfoOf(0);
    EXPECT_FLOAT_EQ(state.values[1].rate_hz, 5.25f);
    EXPECT_FALSE(SfzLoader::OnLfoOp(m));
    EXPECT_EQ(LfoOf(0).revision, state.revision);
    ++m.request_id;
    EXPECT_FALSE(SfzLoader::OnLfoOp(m));
    EXPECT_EQ(LfoOf(0).error, VOICE_ERROR_BAD_FILE);
    ++m.request_id;
    m.revision = state.revision;
    m.index = 0;
    m.value = {1, 7, 1, 0, 3, .025f, .25f};
    ASSERT_TRUE(SfzLoader::OnLfoOp(m));
    EXPECT_EQ(Edit(VOICE_OP_SAVE, 0, "Two LFOs").error, VOICE_ERROR_NONE);
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, 0));
    ASSERT_TRUE(SfzLoader::Load("0:/wavex/voices/Two LFOs.wxv",
                                0,
                                pool_,
                                memory_,
                                io_.data(),
                                static_cast<uint32_t>(io_.size())));
    state = LfoOf(0);
    EXPECT_EQ(state.values[0].sync_div, 7);
    EXPECT_EQ(state.values[1].pitch_follow, 1);
    EXPECT_EQ(state.values[1].retrigger, 0);
    EXPECT_FLOAT_EQ(state.values[1].rate_hz, 5.25f);
    EXPECT_FLOAT_EQ(state.values[1].fade_s, .75f);
}

TEST_F(SfzLoaderTest, SoundEditsAuditionAndRevertAcrossControlsWithoutChangingZones) {
    ASSERT_TRUE(Load(0));
    const auto baseline = OscOf(0);
    const auto env_before = ModOf(0);
    VoiceOscOpMessage osc;
    AddressTrackVoice(osc, 0);
    osc.request_id = 920001;
    osc.revision = baseline.revision;
    osc.op = VOICE_OSC_SET;
    osc.value = baseline.value;
    osc.value.level = .25f;
    ASSERT_TRUE(SfzLoader::OnOscOp(osc));
    EXPECT_FLOAT_EQ(OscOf(0).value.level, .25f);
    EXPECT_TRUE(EditOf(0).dirty);
    VoiceModOpMessage env;
    AddressTrackVoice(env, 0);
    env.request_id = 920002;
    env.revision = EditOf(0).revision;
    env.op = VOICE_MOD_SET_ENV;
    env.index = 2;
    env.envelope.attack_s = 2.5f;
    ASSERT_TRUE(SfzLoader::OnModOp(env));
    VoiceEditOpMessage revert;
    AddressTrackVoice(revert, 0);
    revert.request_id = 920003;
    revert.revision = EditOf(0).revision;
    revert.op = VOICE_EDIT_REVERT;
    ASSERT_TRUE(SfzLoader::OnEditOp(revert));
    EXPECT_FALSE(EditOf(0).dirty);
    EXPECT_FLOAT_EQ(OscOf(0).value.level, baseline.value.level);
    EXPECT_FLOAT_EQ(ModOf(0).envelopes[2].attack_s, env_before.envelopes[2].attack_s);
    EXPECT_EQ(OscOf(0).zones, baseline.zones);
    const auto revision = EditOf(0).revision;
    EXPECT_FALSE(SfzLoader::OnEditOp(revert));
    EXPECT_EQ(EditOf(0).revision, revision);
}
TEST_F(SfzLoaderTest, ApplyBecomesRevertPointAndStaleActionsCannotConsumeNewEdits) {
    ASSERT_TRUE(Load(0));
    VoiceEditOpMessage op;
    AddressTrackVoice(op, 0);
    op.request_id = 921001;
    op.revision = EditOf(0).revision;
    op.op = VOICE_EDIT_AMP;
    op.sound.gain = .5f;
    op.sound.pan = .25f;
    ASSERT_TRUE(SfzLoader::OnEditOp(op));
    op.request_id++;
    op.revision = EditOf(0).revision;
    op.op = VOICE_EDIT_APPLY;
    EXPECT_FALSE(SfzLoader::OnEditOp(op));
    EXPECT_FALSE(EditOf(0).dirty);
    const auto applied = op;
    op.request_id++;
    op.revision = EditOf(0).revision;
    op.op = VOICE_EDIT_AMP;
    op.sound.gain = 0;
    ASSERT_TRUE(SfzLoader::OnEditOp(op));
    EXPECT_TRUE(EditOf(0).dirty);
    EXPECT_FALSE(SfzLoader::OnEditOp(applied));
    EXPECT_TRUE(EditOf(0).dirty);
    op.request_id++;
    op.revision = EditOf(0).revision;
    op.op = VOICE_EDIT_REVERT;
    ASSERT_TRUE(SfzLoader::OnEditOp(op));
    EXPECT_FLOAT_EQ(EditOf(0).sound.gain, .5f);
    EXPECT_FLOAT_EQ(EditOf(0).sound.pan, .25f);
}
TEST_F(SfzLoaderTest, FilterSettingsEditCarriesTheTopologyAndLegacyEditsKeepIt) {
    ASSERT_TRUE(Load(0));
    EXPECT_EQ(EditOf(0).filter_topology, VOICE_FILTER_TOPOLOGY_SVF);
    VoiceEditOpMessage op;
    AddressTrackVoice(op, 0);
    op.request_id = 923001;
    op.revision = EditOf(0).revision;
    op.op = VOICE_EDIT_FILTER_SETTINGS;
    op.filter_type = VOICE_FILTER_BP;
    op.filter_topology = VOICE_FILTER_TOPOLOGY_LADDER;
    op.filter_slope = VOICE_FILTER_SLOPE_24;
    op.filter_drive = .5f;
    op.sound = EditOf(0).sound;
    ASSERT_TRUE(SfzLoader::OnEditOp(op));
    auto state = EditOf(0);
    EXPECT_EQ(state.filter_type, VOICE_FILTER_BP);
    EXPECT_EQ(state.filter_topology, VOICE_FILTER_TOPOLOGY_LADDER);
    EXPECT_EQ(state.filter_slope, VOICE_FILTER_SLOPE_24);
    EXPECT_FLOAT_EQ(state.filter_drive, .5f);
    EXPECT_TRUE(state.dirty);
    EXPECT_EQ(SfzLoader::GetVoiceSoundFilter(0)->topology, VOICE_FILTER_TOPOLOGY_LADDER);
    EXPECT_FLOAT_EQ(SfzLoader::GetVoiceSoundFilter(0)->drive, .5f);
    // A legacy cutoff edit carries zero bytes and must not put the SVF back.
    op.request_id++;
    op.revision = state.revision;
    op.op = VOICE_EDIT_FILTER;
    op.filter_type = 0;
    op.filter_topology = 0;
    op.filter_slope = 0;
    op.filter_drive = 0;
    op.sound.cutoff_hz = 1234;
    ASSERT_TRUE(SfzLoader::OnEditOp(op));
    state = EditOf(0);
    EXPECT_EQ(state.filter_topology, VOICE_FILTER_TOPOLOGY_LADDER);
    EXPECT_EQ(state.filter_type, VOICE_FILTER_BP);
    EXPECT_EQ(state.filter_slope, VOICE_FILTER_SLOPE_24);
    EXPECT_FLOAT_EQ(state.filter_drive, .5f);
    EXPECT_FLOAT_EQ(state.sound.cutoff_hz, 1234);
    // Re-sending the same settings is not an edit.
    op.request_id++;
    op.revision = state.revision;
    op.op = VOICE_EDIT_FILTER_SETTINGS;
    op.filter_type = VOICE_FILTER_BP;
    op.filter_topology = VOICE_FILTER_TOPOLOGY_LADDER;
    op.filter_slope = VOICE_FILTER_SLOPE_24;
    op.filter_drive = .5f;
    EXPECT_FALSE(SfzLoader::OnEditOp(op));
    op.request_id++;
    op.revision = EditOf(0).revision;  // a no-op still advances it
    op.op = VOICE_EDIT_REVERT;
    op.filter_type = 0;  // only op 5 may carry these
    op.filter_topology = 0;
    op.filter_slope = 0;
    op.filter_drive = 0;
    ASSERT_TRUE(SfzLoader::OnEditOp(op));
    state = EditOf(0);
    EXPECT_EQ(state.filter_topology, VOICE_FILTER_TOPOLOGY_SVF);
    EXPECT_EQ(state.filter_type, VOICE_FILTER_LP);
    EXPECT_EQ(state.filter_slope, VOICE_FILTER_SLOPE_12);
    EXPECT_FLOAT_EQ(state.filter_drive, 0);
    EXPECT_FALSE(state.dirty);
}
TEST_F(SfzLoaderTest, SuccessfulSaveAppliesAudibleSettingsButFailedSaveKeepsUndo) {
    ASSERT_TRUE(Load(0));
    VoiceEditOpMessage op;
    AddressTrackVoice(op, 0);
    op.request_id = 922001;
    op.revision = EditOf(0).revision;
    op.op = VOICE_EDIT_FILTER;
    op.sound.cutoff_hz = 1234;
    ASSERT_TRUE(SfzLoader::OnEditOp(op));
    ASSERT_EQ(Edit(VOICE_OP_SAVE, 0, "Audible").error, VOICE_ERROR_NONE);
    EXPECT_FALSE(EditOf(0).dirty);
    op.request_id++;
    op.revision = EditOf(0).revision;
    op.sound.cutoff_hz = 4321;
    ASSERT_TRUE(SfzLoader::OnEditOp(op));
    EXPECT_EQ(Edit(VOICE_OP_SAVE, 0, "Audible").error, VOICE_ERROR_EXISTS);
    EXPECT_TRUE(EditOf(0).dirty);
    op.request_id++;
    op.revision = EditOf(0).revision;
    op.op = VOICE_EDIT_REVERT;
    ASSERT_TRUE(SfzLoader::OnEditOp(op));
    EXPECT_FLOAT_EQ(EditOf(0).sound.cutoff_hz, 1234);
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, SampleId("/kits/a.wav")));
    EXPECT_FALSE(EditOf(0).dirty);
}

namespace {
TEST_F(SfzLoaderTest, ProjectStagingFailurePreservesLiveTracksUndoAndPcm) {
    ASSERT_TRUE(Load(0));
    // Preserve an actual live edit and its Revert point.
    VoiceEditOpMessage edit{};
    AddressTrackVoice(edit, 0);
    edit.request_id = ++next_request_;
    AddressTrackVoice(edit, 0);
    edit.op = VOICE_EDIT_FILTER;
    edit.revision = EditOf(0).revision;
    edit.sound.cutoff_hz = 1234;
    ASSERT_TRUE(SfzLoader::OnEditOp(edit));
    ModSlot modulation;
    modulation.source = SRC_LFO1;
    modulation.dest = DEST_CUTOFF;
    modulation.depth = 1234;
    ASSERT_TRUE(SetModSlotOf(0, 0, modulation));
    ASSERT_EQ(SfzLoader::GetModSlots(0)[0].depth, 1234);
    const auto before = EditOf(0);
    const uint16_t old_a = SampleId("/kits/a.wav");
    const auto old_handle = pool_.Find(old_a)->payload.handle;
    wxsamp_stats_t initial{};
    memory_.stats(&initial);
    std::vector<SamplePool::Record> candidate_records(WAVEX_SAMPLE_POOL_CAPACITY);
    SamplePool candidate(candidate_records.data());
    SamplePoolStage pool_stage(pool_, candidate, memory_);
    VoicePool voices;
    PresetPool presets;
    Tracks tracks{&voices, &presets};
    ASSERT_TRUE(pool_stage.Begin());
    ASSERT_TRUE(SfzLoader::BeginProjectLoad(tracks));
    ASSERT_TRUE(SfzLoader::Busy());
    ASSERT_FALSE(SfzLoader::Begin(VoiceOpMessage(200, 0, VOICE_OP_SFZ_LOAD, "/kits/kit.sfz")));
    const char fresh[] = "<region> sample=new.wav key=60\n";
    MockFatFS::Instance().AddFile("/kits/new.sfz", {fresh, fresh + std::strlen(fresh)});
    MockFatFS::Instance().AddFile("/kits/new.wav", PcmWave());
    ASSERT_TRUE(SfzLoader::BeginProjectTrack(0, "/kits/new.sfz"));
    for (int i = 0; i < 1000 && SfzLoader::ProjectTrackBusy(); ++i)
        SfzLoader::PumpProjectLoad(candidate, memory_, io_.data(), io_.size());
    ASSERT_FALSE(SfzLoader::ProjectTrackBusy());
    ASSERT_EQ(SfzLoader::ProjectTrackError(), VOICE_ERROR_NONE);
    ASSERT_NE(candidate.FindByPath("/kits/new.wav"), nullptr);
    EXPECT_EQ(pool_.FindByPath("/kits/new.wav"), nullptr);
    EXPECT_STREQ(SfzLoader::TrackName(0), "kit.sfz");
    EXPECT_STREQ(tracks.VoiceSoundAt(0).name, "new.sfz");
    EXPECT_EQ(SfzLoader::GetModSlots(0)[0].depth, 1234);
    EXPECT_EQ(EditOf(0).revision, before.revision);
    EXPECT_EQ(EditOf(0).dirty, before.dirty);
    // Reusing a staged Track would let the ordinary loader free borrowed PCM.
    EXPECT_FALSE(SfzLoader::BeginProjectTrack(0, "/kits/kit.sfz"));
    ASSERT_TRUE(SfzLoader::BeginProjectTrack(1, "/kits/missing.sfz"));
    for (int i = 0; i < 1000 && SfzLoader::ProjectTrackBusy(); ++i)
        SfzLoader::PumpProjectLoad(candidate, memory_, io_.data(), io_.size());
    ASSERT_NE(SfzLoader::ProjectTrackError(), VOICE_ERROR_NONE);
    EXPECT_FALSE(SfzLoader::FinishProjectLoad(true));
    ASSERT_TRUE(SfzLoader::FinishProjectLoad(false));
    pool_stage.Rollback();
    EXPECT_EQ(pool_.Find(old_a)->used_by, 1);
    void* pcm = nullptr;
    EXPECT_TRUE(memory_.ptr(old_handle, &pcm));
    EXPECT_STREQ(SfzLoader::TrackName(0), "kit.sfz");
    EXPECT_EQ(EditOf(0).revision, before.revision);
    EXPECT_EQ(EditOf(0).dirty, before.dirty);
    wxsamp_stats_t after{};
    memory_.stats(&after);
    EXPECT_EQ(after.large_free_bytes, initial.large_free_bytes);
    EXPECT_EQ(after.small_free_bytes, initial.small_free_bytes);
}
TEST_F(SfzLoaderTest, ProjectCommitRetainsSharedAndPinnedPcmAndPublishesOnlyAtFinish) {
    ASSERT_TRUE(Load(0));
    const uint16_t a = SampleId("/kits/a.wav");
    const uint16_t b = SampleId("/kits/b.wav");
    AddResidentWave("/kits/pinned.wav", 8);
    const uint16_t pinned = SampleId("/kits/pinned.wav");
    pool_.SetPinned(pinned, true);
    std::vector<SamplePool::Record> candidate_records(WAVEX_SAMPLE_POOL_CAPACITY);
    SamplePool candidate(candidate_records.data());
    SamplePoolStage pool_stage(pool_, candidate, memory_);
    VoicePool voices;
    PresetPool presets;
    Tracks tracks{&voices, &presets};
    ASSERT_TRUE(pool_stage.Begin());
    ASSERT_TRUE(SfzLoader::BeginProjectLoad(tracks));
    const char shared[] = "<region> sample=a.wav key=60\n";
    MockFatFS::Instance().AddFile("/kits/shared.sfz", {shared, shared + std::strlen(shared)});
    ASSERT_TRUE(SfzLoader::BeginProjectTrack(15, "/kits/shared.sfz"));
    for (int i = 0; i < 1000 && SfzLoader::ProjectTrackBusy(); ++i)
        SfzLoader::PumpProjectLoad(candidate, memory_, io_.data(), io_.size());
    ASSERT_EQ(SfzLoader::ProjectTrackError(), VOICE_ERROR_NONE);
    EXPECT_FALSE(SfzLoader::TrackLoaded(15));
    EXPECT_EQ(pool_.Find(a)->used_by, 1);
    EXPECT_EQ(candidate.Find(a)->used_by, 0x8000);
    // Host model's stop fence: no callback runs in this fixture.
    ASSERT_TRUE(pool_stage.Commit());
    ASSERT_TRUE(SfzLoader::FinishProjectLoad(true));
    EXPECT_FALSE(SfzLoader::TrackLoaded(0));
    EXPECT_TRUE(SfzLoader::TrackLoaded(15));
    EXPECT_STREQ(SfzLoader::TrackName(15), "shared.sfz");
    EXPECT_EQ(pool_.Find(a)->used_by, 0x8000);
    EXPECT_EQ(pool_.Find(b), nullptr);  // unpinned old dependency retired
    ASSERT_NE(pool_.Find(pinned), nullptr);
    EXPECT_EQ(pool_.Find(pinned)->used_by, 0);
    EXPECT_TRUE(pool_.Find(pinned)->pinned);
    EXPECT_FALSE(SfzLoader::Busy());
}
}  // namespace

namespace {
TEST_F(SfzLoaderTest, ProjectCloseFailureAndCancellationDoNotReleaseBorrowedSamples) {
    ASSERT_TRUE(Load(0));
    const uint16_t old = SampleId("/kits/a.wav");
    std::vector<SamplePool::Record> candidate_records(WAVEX_SAMPLE_POOL_CAPACITY);
    SamplePool candidate(candidate_records.data());
    SamplePoolStage pool_stage(pool_, candidate, memory_);
    VoicePool voices;
    PresetPool presets;
    Tracks tracks{&voices, &presets};
    ASSERT_TRUE(pool_stage.Begin());
    ASSERT_TRUE(SfzLoader::BeginProjectLoad(tracks));
    ASSERT_TRUE(SfzLoader::BeginProjectTrack(1, "/kits/kit.sfz"));
    MockFatFS::Instance().read_close_result = FR_DISK_ERR;
    for (int i = 0; i < 1000 && SfzLoader::ProjectTrackBusy(); ++i)
        SfzLoader::PumpProjectLoad(candidate, memory_, io_.data(), io_.size());
    EXPECT_EQ(SfzLoader::ProjectTrackError(), VOICE_ERROR_IO);
    EXPECT_FALSE(SfzLoader::FinishProjectLoad(true));
    ASSERT_TRUE(SfzLoader::FinishProjectLoad(false));
    pool_stage.Rollback();
    MockFatFS::Instance().read_close_result = FR_OK;
    ASSERT_TRUE(pool_stage.Begin());
    ASSERT_TRUE(SfzLoader::BeginProjectLoad(tracks));
    const char sfz[] = "<region> sample=cancel.wav key=60\n";
    MockFatFS::Instance().AddFile("/kits/cancel.sfz", {sfz, sfz + std::strlen(sfz)});
    MockFatFS::Instance().AddFile("/kits/cancel.wav", PcmWave(65536));
    wxsamp_stats_t before{};
    memory_.stats(&before);
    ASSERT_TRUE(SfzLoader::BeginProjectTrack(2, "/kits/cancel.sfz"));
    for (int i = 0; i < 1000 && !candidate.FindByPath("/kits/cancel.wav"); ++i)
        SfzLoader::PumpProjectLoad(candidate, memory_, io_.data(), io_.size());
    ASSERT_NE(candidate.FindByPath("/kits/cancel.wav"), nullptr);
    ASSERT_TRUE(SfzLoader::ProjectTrackBusy());
    SfzLoader::CancelProjectTrack(candidate, memory_);
    wxsamp_stats_t after{};
    memory_.stats(&after);
    EXPECT_EQ(after.large_free_bytes, before.large_free_bytes);
    EXPECT_EQ(after.small_free_bytes, before.small_free_bytes);
    EXPECT_FALSE(SfzLoader::ProjectTrackBusy());
    ASSERT_TRUE(SfzLoader::FinishProjectLoad(false));
    pool_stage.Rollback();
    ASSERT_NE(pool_.Find(old), nullptr);
    EXPECT_EQ(pool_.Find(old)->used_by, 1);
    EXPECT_TRUE(SfzLoader::TrackLoaded(0));
    EXPECT_FALSE(SfzLoader::TrackLoaded(1));
    EXPECT_FALSE(SfzLoader::TrackLoaded(2));
}
}  // namespace

namespace {
uint8_t bank_stopped_track = 0xff;
bool bank_stop_ok = true;
unsigned bank_published = 0;
uint16_t bank_stopped_mask = 0;
unsigned bank_stop_pending = 0;  // passes the callback takes to answer
unsigned bank_stop_calls = 0;
StopState StopBankTest(uint16_t mask) {
    ++bank_stop_calls;
    bank_stopped_mask = mask;
    for (uint8_t track = 0; track < 16; ++track)
        if (mask & (1u << track)) {
            bank_stopped_track = track;
            break;
        }
    if (bank_stop_pending) {
        --bank_stop_pending;
        return StopState::Pending;
    }
    return bank_stop_ok ? StopState::Stopped : StopState::Refused;
}
void PublishBankTest() {
    ++bank_published;
}
bool project_stop_allowed = true;
unsigned project_published = 0;
unsigned project_stop_pending = 0;  // passes the callback takes to answer
StopState StopProjectTestVoices() {
    if (project_stop_pending) {
        --project_stop_pending;
        return StopState::Pending;
    }
    return project_stop_allowed ? StopState::Stopped : StopState::Refused;
}
void PublishProjectTest() {
    ++project_published;
}
void RunProject(WaveX::Storage::ProjectSession& session,
                WaveX::Sequencer::PatternExchange& exchange,
                WaveX::Sequencer::SequencerTransport& transport) {
    for (unsigned i = 0; i < 40000 && session.Busy(); ++i) {
        exchange.Process(transport);
        session.Pump();
    }
    EXPECT_FALSE(session.Busy());
}
ProjectOpMessage ProjectRequest(uint32_t id, uint8_t op, const char* name = "") {
    ProjectOpMessage request;
    request.request_id = id;
    request.op = op;
    WaveX::Protocol::detail::CopyWireString(request.name, sizeof(request.name), name);
    return request;
}
TEST_F(SfzLoaderTest, ProjectSessionSaveNewRecallPreservesEditsMixAndHiddenSteps) {
    project_stop_allowed = true;
    project_published = 0;
    ASSERT_TRUE(Load(0));
    const auto sample = SampleId("/kits/a.wav");
    pool_.Find(sample)->payload.meta.gain_db_x10 = -90;
    pool_.Find(sample)->payload.meta.channel_mode = SAMPLE_CH_MONO_SUM;
    auto filter = *SfzLoader::GetVoiceSoundFilter(0);
    filter.cutoff_hz = 1700;
    ASSERT_TRUE(SfzLoader::SetVoiceSoundFilter(0, filter));
    ASSERT_TRUE(SfzLoader::SetTrackMidiIn(0, 16));
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    transport.ApplyTransport(
        {SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_STEP_RECORD, 2, 14325, 0});
    transport.ApplyPatternOp({SEQ_OP_SET_PAD, 15, 63, 7, 120, 0});
    MixerControlHandoff mixer;
    mixer.Init();
    mixer.Update({MIX_OP_SET_GAIN, 0, 5300});
    mixer.Update({MIX_OP_SET_PAN, 15, 65535});
    mixer.Update({MIX_OP_SET_MUTE, 15, 1});
    mixer.Update({MIX_OP_SET_MASTER, 0, 5700});
    mixer.Update({MIX_OP_SET_SOLO_MASK, 0, 1});
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    static GlobalLfo lfo;
    lfo.Init();
    lfo.Restore({7.25f, 3, 4, 2, 0});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices,
                                            PublishProjectTest,
                                            [] { return lfo.State().value; },
                                            [](const GlobalLfoSettings& v) { lfo.Restore(v); }});
    const auto save = ProjectRequest(1000, PROJECT_SAVE_COPY, "Night");
    ASSERT_TRUE(session.Request(save));
    EXPECT_FALSE(session.Request(save));
    EXPECT_FALSE(session.Request(ProjectRequest(1001, PROJECT_GET)));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_EQ(session.Status().completed_request_id, 1000u);
    EXPECT_EQ(session.Status().progress, 100);
    EXPECT_TRUE(transport.IsPlaying());
    EXPECT_EQ(project_published, 0u);
    EXPECT_EQ(mixer.Pending().solo_mask, 1);
    EXPECT_STREQ(SfzLoader::TrackName(0), "kit.sfz");
    ASSERT_NE(MockFatFS::Instance().GetFile("0:/wavex/projects/Night.wxp"), nullptr);
    // Project 4.0: the sounds are the folder's Bank, not per-Voice snapshots.
    ASSERT_NE(MockFatFS::Instance().GetFile("0:/wavex/projects/Night/sounds.wxb"), nullptr);
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/projects/Night/voice01.wxv"), nullptr);
    EXPECT_STREQ(session.Current()->sounds, "sounds.wxb");
    EXPECT_EQ(session.Current()->patterns[0].pattern.tracks[15].steps[63].PadVelocity(7), 120);
    // New clears the sequence and keeps the sounds in memory.
    ASSERT_TRUE(session.Request(ProjectRequest(1002, PROJECT_NEW)));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_FALSE(SfzLoader::TrackLoaded(0));  // the Track binding is part of the sequence
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 1);
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 1);
    EXPECT_FALSE(transport.IsPlaying());
    EXPECT_NE(pool_.Count(), 0u);
    EXPECT_EQ(mixer.Pending().solo_mask, 0);
    EXPECT_FLOAT_EQ(lfo.State().value.rate_hz, 1);
    // A Project owns its captured edits even if an external sidecar is corrupt.
    MockFatFS::Instance().AddFile("/kits/a.wav.wxs", {1, 2, 3});
    ASSERT_TRUE(session.Request(ProjectRequest(1003, PROJECT_LOAD, "Night")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_TRUE(SfzLoader::TrackLoaded(0));
    EXPECT_FLOAT_EQ(SfzLoader::GetVoiceSoundFilter(0)->cutoff_hz, 1700);
    EXPECT_EQ(SfzLoader::TrackMidiIn(0), 16);
    ASSERT_NE(pool_.FindByPath("/kits/a.wav"), nullptr);
    EXPECT_EQ(pool_.FindByPath("/kits/a.wav")->payload.meta.gain_db_x10, -90);
    EXPECT_EQ(pool_.FindByPath("/kits/a.wav")->payload.meta.channel_mode, SAMPLE_CH_MONO_SUM);
    EXPECT_FLOAT_EQ(lfo.State().value.rate_hz, 7.25f);
    EXPECT_EQ(lfo.State().value.restart, 2);
    EXPECT_EQ(transport.SessionSettings().quantize, 2);
    EXPECT_DOUBLE_EQ(transport.TempoBpm(), 143.25);
    EXPECT_EQ(transport.InputMode(), SEQ_INPUT_STEP_RECORD);
    EXPECT_EQ(transport.pattern().tracks[15].steps[63].PadVelocity(7), 120);
    EXPECT_FALSE(transport.IsPlaying());
    EXPECT_EQ(mixer.Read({777, 0}).gain, 5300);
    EXPECT_EQ(mixer.Read({778, MIX_MASTER_TRACK}).gain, 5700);
    EXPECT_TRUE(mixer.Pending().tracks[15].mute);
    EXPECT_FLOAT_EQ(mixer.Pending().tracks[15].pan_offset, 1);
}
TEST_F(SfzLoaderTest, TrackIsKitReportsTheBoundVoiceMode) {
    ASSERT_TRUE(Load(0));
    EXPECT_FALSE(SfzLoader::TrackIsKit(3));  // nothing bound
    EXPECT_FALSE(SfzLoader::TrackIsKit(16));
    const auto kit = SfzLoader::CreateVoice(pool_, "Kit mode", VoiceMode::Drum);
    ASSERT_NE(kit, 0u);
    const auto* voices = SfzLoader::WorkingVoices();
    ASSERT_TRUE(SfzLoader::AssignVoice(pool_, 4, kit, voices->Find(kit)->revision));
    EXPECT_TRUE(SfzLoader::TrackIsKit(4));
    EXPECT_FALSE(SfzLoader::TrackIsKit(3));
}
TEST_F(SfzLoaderTest, ProjectSessionFailuresKeepTheLiveSessionAndCleanOwnedFiles) {
    project_stop_allowed = true;
    ASSERT_TRUE(Load(0));
    ASSERT_TRUE(Load(1));
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    auto& fs = MockFatFS::Instance();
    ASSERT_TRUE(session.Request(ProjectRequest(2000, PROJECT_SAVE_COPY, "Recall")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    const auto good_bank = *fs.GetFile("0:/wavex/projects/Recall/sounds.wxb");
    // An unsaved sound edit: every Load below must be confirmed, and must change nothing.
    auto filter = *SfzLoader::GetVoiceSoundFilter(0);
    filter.cutoff_hz = 777;
    SfzLoader::SetVoiceSoundFilter(0, filter);
    const auto id = SampleId("/kits/a.wav");
    wxsamp_stats_t before{}, after{};
    memory_.stats(&before);
    const auto unchanged = [&](const char* why) {
        SCOPED_TRACE(why);
        EXPECT_FLOAT_EQ(SfzLoader::GetVoiceSoundFilter(0)->cutoff_hz, 777);
        EXPECT_EQ(SampleId("/kits/a.wav"), id);
        EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 2);
        EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 2);
        EXPECT_STREQ(session.Status().name, "Recall");
        memory_.stats(&after);
        EXPECT_EQ(after.in_use_bytes, before.in_use_bytes);
        EXPECT_FALSE(SfzLoader::ProjectLoadActive());
        EXPECT_FALSE(bank.Busy());
    };
    ASSERT_EQ(session.Dirty(), PROJECT_DIRTY_SOUNDS);
    unsigned id_next = 2001;
    const auto load = [&](uint8_t flags = PROJECT_DISCARD_CHANGES) {
        auto request = ProjectRequest(id_next++, PROJECT_LOAD, "Recall");
        request.flags = flags;
        const bool accepted = session.Request(request);
        if (accepted)
            RunProject(session, exchange, transport);
        return session.Status().error;
    };
    // Unsaved work needs an explicit Discard.
    EXPECT_EQ(load(0), PROJECT_UNSAVED);
    unchanged("unsaved");
    // A missing sounds Bank.
    ASSERT_TRUE(fs.RemoveFile("0:/wavex/projects/Recall/sounds.wxb"));
    EXPECT_EQ(load(), PROJECT_SOUNDS_MISSING);
    unchanged("missing");
    // Garbage, and a Bank from before 4.0, are refused.
    fs.AddFile("0:/wavex/projects/Recall/sounds.wxb", {0, 1, 2, 3});
    EXPECT_EQ(load(), PROJECT_SOUNDS_REFUSED);
    unchanged("garbage");
    for (const uint16_t old: {0x0300, 0x0200}) {
        auto older = good_bank;
        WaveX::Wxcf::detail::WriteU16LE(older.data() + 6, old);
        fs.AddFile("0:/wavex/projects/Recall/sounds.wxb", older);
        EXPECT_EQ(load(), PROJECT_SOUNDS_REFUSED) << old;
        unchanged("older bank");
    }
    // A Voice whose WAV is gone fails the preflight before anything is released.
    fs.AddFile("0:/wavex/projects/Recall/sounds.wxb", good_bank);
    const auto wave = *fs.GetFile("/kits/b.wav");
    ASSERT_TRUE(fs.RemoveFile("/kits/b.wav"));
    EXPECT_EQ(load(), PROJECT_DEPENDENCY);
    unchanged("missing wav");
    fs.AddFile("/kits/b.wav", wave);
    // Audio that will not stop.
    project_stop_allowed = false;
    EXPECT_EQ(load(), PROJECT_AUDIO_BUSY);
    project_stop_allowed = true;
    unchanged("audio busy");
    // A card with no room, and a card that fails mid-write, leave no half-written Project.
    fs.free_clusters = 0;
    ASSERT_TRUE(session.Request(ProjectRequest(2100, PROJECT_SAVE_COPY, "Full")));
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Status().error, PROJECT_NO_SPACE);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/Full.wxp"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/Full/sounds.wxb"), nullptr);
    EXPECT_EQ(fs.GetDirectory("0:/wavex/projects/Full"), nullptr);
    fs.free_clusters = 1024 * 1024;
    fs.write_limit = 100;
    ASSERT_TRUE(session.Request(ProjectRequest(2101, PROJECT_SAVE_COPY, "Broken")));
    RunProject(session, exchange, transport);
    EXPECT_NE(session.Status().error, PROJECT_OK);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/Broken.wxp"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/Broken/sounds.wxb"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/Broken/.sounds-00000835.tmp"), nullptr);
    EXPECT_EQ(fs.GetDirectory("0:/wavex/projects/Broken"), nullptr);
    fs.write_limit = -1;
    // A new name never overwrites an existing Project.
    ASSERT_TRUE(session.Request(ProjectRequest(2102, PROJECT_SAVE_COPY, "Recall")));
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Status().error, PROJECT_EXISTS);
    EXPECT_EQ(*fs.GetFile("0:/wavex/projects/Recall/sounds.wxb"), good_bank);
    EXPECT_EQ(SampleId("/kits/a.wav"), id);
    // A Save As cut off before its Project file left a folder and a Bank: the name
    // is free, and the new Bank replaces the stale one.
    const std::vector<uint8_t> stale{1, 2, 3};
    fs.AddDirectory("0:/wavex/projects/Cut", {});
    fs.AddFile("0:/wavex/projects/Cut/sounds.wxb", stale);
    ASSERT_TRUE(session.Request(ProjectRequest(2103, PROJECT_SAVE_COPY, "Cut")));
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_NE(fs.GetFile("0:/wavex/projects/Cut.wxp"), nullptr);
    ASSERT_NE(fs.GetFile("0:/wavex/projects/Cut/sounds.wxb"), nullptr);
    EXPECT_NE(*fs.GetFile("0:/wavex/projects/Cut/sounds.wxb"), stale);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/Cut/.sounds-00000837.old"), nullptr);
    // A file under the name is not a leftover folder: it still answers EXISTS.
    fs.AddFile("0:/wavex/projects/Plain", stale);
    ASSERT_TRUE(session.Request(ProjectRequest(2104, PROJECT_SAVE_COPY, "Plain")));
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Status().error, PROJECT_EXISTS);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/Plain.wxp"), nullptr);
    EXPECT_EQ(*fs.GetFile("0:/wavex/projects/Plain"), stale);
}
// Save over the Project the session is: the previous files survive any failure.
TEST_F(SfzLoaderTest, ProjectSaveOverwritesAtomicallyAndAFailedSaveLeavesThePreviousProject) {
    project_stop_allowed = true;
    ASSERT_TRUE(Load(0));
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    auto& fs = MockFatFS::Instance();
    // Save over nothing: there is no current Project name yet.
    EXPECT_FALSE(session.Request(ProjectRequest(1, PROJECT_SAVE, "Set")));
    EXPECT_EQ(session.Status().error, PROJECT_BAD_NAME);
    ASSERT_TRUE(session.Request(ProjectRequest(2, PROJECT_SAVE_COPY, "Set")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_EQ(session.Dirty(), 0);
    const auto first_bank = *fs.GetFile("0:/wavex/projects/Set/sounds.wxb");
    const auto first_project = *fs.GetFile("0:/wavex/projects/Set.wxp");
    // Only the current Project's own name is accepted.
    EXPECT_FALSE(session.Request(ProjectRequest(3, PROJECT_SAVE, "Other")));
    EXPECT_EQ(session.Status().error, PROJECT_BAD_NAME);
    // An edit makes it dirty; a Save that cannot write leaves both files as they were.
    auto filter = *SfzLoader::GetVoiceSoundFilter(0);
    filter.cutoff_hz = 1234;
    ASSERT_TRUE(SfzLoader::SetVoiceSoundFilter(0, filter));
    session.RefreshDirty();
    EXPECT_EQ(session.Dirty(), PROJECT_DIRTY_SOUNDS);
    fs.write_limit = 200;
    ASSERT_TRUE(session.Request(ProjectRequest(4, PROJECT_SAVE, "Set")));
    RunProject(session, exchange, transport);
    EXPECT_NE(session.Status().error, PROJECT_OK);
    fs.write_limit = -1;
    EXPECT_EQ(*fs.GetFile("0:/wavex/projects/Set/sounds.wxb"), first_bank);
    EXPECT_EQ(*fs.GetFile("0:/wavex/projects/Set.wxp"), first_project);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/Set/.sounds-00000004.tmp"), nullptr);
    EXPECT_EQ(session.Dirty(), PROJECT_DIRTY_SOUNDS);  // still unsaved
    // The Project file is written in full before either Bank moves: one that cannot
    // be written fails with nothing renamed, and leaves no temporary behind.
    fs.renames.clear();
    fs.write_limit = static_cast<int>(first_bank.size()) + 40;
    ASSERT_TRUE(session.Request(ProjectRequest(40, PROJECT_SAVE, "Set")));
    RunProject(session, exchange, transport);
    EXPECT_NE(session.Status().error, PROJECT_OK);
    fs.write_limit = -1;
    EXPECT_TRUE(fs.renames.empty());
    EXPECT_EQ(*fs.GetFile("0:/wavex/projects/Set/sounds.wxb"), first_bank);
    EXPECT_EQ(*fs.GetFile("0:/wavex/projects/Set.wxp"), first_project);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/Set/.sounds-00000028.tmp"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/.Set-00000028.tmp"), nullptr);
    // A rename that fails after the Bank moved aside puts the previous Bank back.
    fs.rename_result = FR_DISK_ERR;
    ASSERT_TRUE(session.Request(ProjectRequest(5, PROJECT_SAVE, "Set")));
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Status().error, PROJECT_IO);
    fs.rename_result = FR_OK;
    EXPECT_EQ(*fs.GetFile("0:/wavex/projects/Set/sounds.wxb"), first_bank);
    EXPECT_EQ(*fs.GetFile("0:/wavex/projects/Set.wxp"), first_project);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/.Set-00000005.tmp"), nullptr);
    // The Save that succeeds replaces both files and leaves the Project clean. The
    // Bank swaps first, and the Project file's rename commits the pair: mount
    // recovery (save_recovery.hpp) rolls back any Save whose temporary survives.
    fs.renames.clear();
    ASSERT_TRUE(session.Request(ProjectRequest(6, PROJECT_SAVE, "Set")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    using Rename = std::pair<std::string, std::string>;
    EXPECT_EQ(
        fs.renames,
        (std::vector<Rename>{
            {"0:/wavex/projects/Set/sounds.wxb", "0:/wavex/projects/Set/.sounds-00000006.old"},
            {"0:/wavex/projects/Set/.sounds-00000006.tmp", "0:/wavex/projects/Set/sounds.wxb"},
            {"0:/wavex/projects/Set.wxp", "0:/wavex/projects/Set.wxp.old"},
            {"0:/wavex/projects/.Set-00000006.tmp", "0:/wavex/projects/Set.wxp"},
        }));
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/.Set-00000006.tmp"), nullptr);
    EXPECT_NE(*fs.GetFile("0:/wavex/projects/Set/sounds.wxb"), first_bank);
    EXPECT_EQ(session.Dirty(), 0);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/Set/.sounds-00000006.old"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/Set.wxp.old"), nullptr);
    // And it loads back with the edit.
    ASSERT_TRUE(session.Request(ProjectRequest(7, PROJECT_NEW)));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    ASSERT_TRUE(session.Request(ProjectRequest(8, PROJECT_LOAD, "Set")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_FLOAT_EQ(SfzLoader::GetVoiceSoundFilter(0)->cutoff_hz, 1234);
    // Fail both Project publication and rollback after swapping the Bank.
    fs.renames.clear();
    ASSERT_TRUE(session.Request(ProjectRequest(9, PROJECT_SAVE, "Set")));
    for (unsigned i = 0; i < 40000 && session.Busy() && fs.renames.size() < 2; ++i) {
        exchange.Process(transport);
        session.Pump();
    }
    ASSERT_EQ(fs.renames.size(), 2u);
    fs.rename_result = FR_DISK_ERR;
    RunProject(session, exchange, transport);
    fs.rename_result = FR_OK;
    EXPECT_EQ(session.Status().error, PROJECT_IO);
    EXPECT_NE(fs.GetFile("0:/wavex/projects/.Set-00000009.tmp"), nullptr);
    EXPECT_NE(fs.GetFile("0:/wavex/projects/Set/.sounds-00000009.old"), nullptr);
    EXPECT_FALSE(session.Request(ProjectRequest(10, PROJECT_SAVE, "Set")));
    EXPECT_EQ(session.Status().error, PROJECT_IO);
}
TEST_F(SfzLoaderTest, ProjectTracksMasterAndEditsAfterTheSavedSnapshot) {
    project_stop_allowed = true;
    ASSERT_TRUE(Load(0));
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(
        memory_,
        pool_,
        bank,
        exchange,
        mixer,
        io_.data(),
        io_.size(),
        {StopProjectTestVoices, PublishProjectTest, nullptr, nullptr, &transport});
    ASSERT_EQ(session.Dirty(), 0);
    mixer.Update({MIX_OP_SET_MASTER, 0, 4500});
    ASSERT_NE(mixer.Pending().master_gain, 1.f);
    EXPECT_EQ(session.Dirty(), PROJECT_DIRTY_SEQUENCE) << "changing only master";
    ASSERT_TRUE(session.Request(ProjectRequest(100, PROJECT_SAVE_COPY, "Gate")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_EQ(session.Dirty(), 0);
    EXPECT_EQ(session.Current()->master_gain, mixer.Pending().master_gain);
    transport.SetDrumTracks(0);
    transport.ApplyTransport(
        {SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_LIVE_RECORD, 0, 12000, 0});
    transport.RecordInput(0, 60, 1, 100, 1);
    ASSERT_TRUE(session.Request(ProjectRequest(101, PROJECT_SAVE, "Gate")));
    WaveX::Sequencer::TriggerEvent events[64];
    for (int i = 0; i < 40000 && session.Status().progress < 60 && session.Busy(); ++i) {
        exchange.Process(transport);
        session.Pump();
    }
    ASSERT_TRUE(session.Busy());
    ASSERT_EQ(session.Status().progress, 60);
    for (int i = 0; i < 250; i++)
        transport.Tick(events, 64);
    transport.RecordInput(0, 60, 1, 0, 0);
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    auto saved = session.Current()->patterns[0].pattern.tracks[0].steps[0].notes[0].gate_ticks;
    auto live = transport.pattern().tracks[0].steps[0].notes[0].gate_ticks;
    ASSERT_NE(saved, live);
    EXPECT_EQ(session.Dirty(), PROJECT_DIRTY_SEQUENCE) << "release after capture";
    EXPECT_FALSE(session.Request(ProjectRequest(102, PROJECT_NEW)));
    EXPECT_EQ(session.Status().error, PROJECT_UNSAVED);
    ASSERT_TRUE(session.Request(ProjectRequest(103, PROJECT_SAVE, "Gate")));
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_EQ(session.Dirty(), 0);
    EXPECT_EQ(session.Current()->patterns[0].pattern.tracks[0].steps[0].notes[0].gate_ticks, live);
}

// The Daisy owns the unsaved-changes state: sounds and sequence edits set their own
// bits, Save / Load clear both, and New clears only the sequence's.
TEST_F(SfzLoaderTest, DirtyStateTracksSoundsAndSequenceEditsAndClearsOnSaveLoadAndNew) {
    project_stop_allowed = true;
    ASSERT_TRUE(Load(0));
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(
        memory_,
        pool_,
        bank,
        exchange,
        mixer,
        io_.data(),
        io_.size(),
        {StopProjectTestVoices, PublishProjectTest, nullptr, nullptr, &transport});
    constexpr uint8_t kSounds = PROJECT_DIRTY_SOUNDS, kSequence = PROJECT_DIRTY_SEQUENCE;
    EXPECT_EQ(session.Dirty(), 0);  // the state at boot is the baseline
    const auto save = [&](uint32_t id, uint8_t op, const char* name) {
        ASSERT_TRUE(session.Request(ProjectRequest(id, op, name)));
        RunProject(session, exchange, transport);
        ASSERT_EQ(session.Status().error, PROJECT_OK);
    };
    // Sound edits: a Voice parameter, a Preset, a sample's markers.
    auto filter = *SfzLoader::GetVoiceSoundFilter(0);
    filter.cutoff_hz = 900;
    ASSERT_TRUE(SfzLoader::SetVoiceSoundFilter(0, filter));
    EXPECT_EQ(session.Dirty(), kSounds);
    save(1, PROJECT_SAVE_COPY, "Dirty");
    EXPECT_EQ(session.Dirty(), 0);
    EXPECT_EQ(session.Status().dirty, 0);
    const auto preset = SfzLoader::WorkingPresets()->At(0);
    ASSERT_EQ(SfzLoader::RenamePreset(preset.id, preset.revision, "Renamed"), PRESET_OK);
    EXPECT_EQ(session.Dirty(), kSounds);
    save(2, PROJECT_SAVE, "Dirty");
    EXPECT_EQ(session.Dirty(), 0);
    pool_.Find(SampleId("/kits/a.wav"))->payload.meta.gain_db_x10 = -50;
    EXPECT_EQ(session.Dirty(), kSounds);
    save(3, PROJECT_SAVE, "Dirty");
    EXPECT_EQ(session.Dirty(), 0);
    // Sequence edits: a Pattern step, the mixer, a Track record, tempo, a Scene.
    transport.ApplyPatternOp({SEQ_OP_SET_PAD, 3, 5, 1, 100, 0});
    EXPECT_EQ(session.Dirty(), kSequence);
    save(4, PROJECT_SAVE, "Dirty");
    mixer.Update({MIX_OP_SET_GAIN, 2, 4000});
    EXPECT_EQ(session.Dirty(), kSequence);
    save(5, PROJECT_SAVE, "Dirty");
    ASSERT_TRUE(SfzLoader::SetTrackMidiIn(3, 9));
    EXPECT_EQ(session.Dirty(), kSequence);
    save(6, PROJECT_SAVE, "Dirty");
    transport.ApplyTransport(
        {SEQ_TRANSPORT_CONFIGURE, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 9000, 0});
    EXPECT_EQ(session.Dirty(), kSequence);
    save(7, PROJECT_SAVE, "Dirty");
    ASSERT_TRUE(session.StoreScene(0, "Verse"));
    EXPECT_EQ(session.Dirty(), kSequence);
    save(8, PROJECT_SAVE, "Dirty");
    // Playing and reading change nothing.
    transport.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 9000, 0});
    EXPECT_EQ(session.Dirty(), 0);
    transport.ApplyTransport({SEQ_TRANSPORT_STOP, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 9000, 0});
    // Both kinds at once; New needs a Discard and keeps the sounds' dirt.
    ASSERT_TRUE(SfzLoader::SetTrackMidiIn(3, 10));
    filter.cutoff_hz = 1100;
    ASSERT_TRUE(SfzLoader::SetVoiceSoundFilter(0, filter));
    EXPECT_EQ(session.Dirty(), kSounds | kSequence);
    EXPECT_FALSE(session.Request(ProjectRequest(9, PROJECT_NEW)));
    EXPECT_EQ(session.Status().error, PROJECT_UNSAVED);
    EXPECT_STREQ(session.Status().name, "Dirty");
    auto discard = ProjectRequest(10, PROJECT_NEW);
    discard.flags = PROJECT_DISCARD_CHANGES;
    ASSERT_TRUE(session.Request(discard));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_STREQ(session.Status().name, "");  // never saved: the page asks for a name
    EXPECT_EQ(session.Dirty(), kSounds);
    EXPECT_FALSE(SfzLoader::TrackLoaded(0));            // the Track binding went with the sequence
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 1);  // the sounds stayed
    // A Load needs a Discard too; it replaces both and leaves the Project clean.
    EXPECT_FALSE(session.Request(ProjectRequest(11, PROJECT_LOAD, "Dirty")));
    EXPECT_EQ(session.Status().error, PROJECT_UNSAVED);
    auto reload = ProjectRequest(12, PROJECT_LOAD, "Dirty");
    reload.flags = PROJECT_DISCARD_CHANGES;
    ASSERT_TRUE(session.Request(reload));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_EQ(session.Dirty(), 0);
    EXPECT_EQ(session.Status().dirty, 0);
    EXPECT_STREQ(session.Status().name, "Dirty");
    EXPECT_EQ(SfzLoader::TrackMidiIn(3), 9);  // the saved value, not the discarded 10
    // A failed Load keeps the dirty state it found.
    ASSERT_TRUE(SfzLoader::SetTrackMidiIn(3, 12));
    ASSERT_TRUE(MockFatFS::Instance().RemoveFile("0:/wavex/projects/Dirty/sounds.wxb"));
    auto missing = ProjectRequest(13, PROJECT_LOAD, "Dirty");
    missing.flags = PROJECT_DISCARD_CHANGES;
    ASSERT_TRUE(session.Request(missing));
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Status().error, PROJECT_SOUNDS_MISSING);
    EXPECT_EQ(session.Dirty(), kSequence);
}
// Stage 8a (decision 23): Clear all sounds empties both Pools and unbinds every Track,
// leaves every sample loaded, and shows the sounds as unsaved afterwards.
TEST_F(SfzLoaderTest, ClearSoundsEmptiesBothPoolsUnbindsTracksAndKeepsSamples) {
    project_stop_allowed = true;
    ASSERT_TRUE(Load(0));
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(
        memory_,
        pool_,
        bank,
        exchange,
        mixer,
        io_.data(),
        io_.size(),
        {StopProjectTestVoices, PublishProjectTest, nullptr, nullptr, &transport});
    constexpr uint8_t kSounds = PROJECT_DIRTY_SOUNDS, kSequence = PROJECT_DIRTY_SEQUENCE;
    const auto clear = [&](uint32_t id, uint8_t flags, bool external_busy = false) {
        auto request = ProjectRequest(id, PROJECT_CLEAR_SOUNDS);
        request.flags = flags;
        EXPECT_FALSE(session.Request(request, external_busy));  // synchronous: never a job
        EXPECT_FALSE(session.Busy());
        EXPECT_EQ(session.Status().completed_request_id, id);
        EXPECT_EQ(session.Status().completed_op, PROJECT_CLEAR_SOUNDS);
        return session.Status().error;
    };
    const uint16_t sample = SampleId("/kits/a.wav");
    ASSERT_NE(sample, 0);
    ASSERT_GT(SfzLoader::WorkingVoices()->Count(), 0);
    ASSERT_GT(SfzLoader::WorkingPresets()->Count(), 0);
    ASSERT_TRUE(SfzLoader::TrackLoaded(0));
    ASSERT_NE(SfzLoader::TrackPresetSlot(0), WaveX::kNoPreset);
    const uint8_t voices = SfzLoader::WorkingVoices()->Count();
    const uint8_t presets = SfzLoader::WorkingPresets()->Count();
    ASSERT_EQ(session.Dirty(), 0);
    // Unsaved sounds: refused without the discard flag, and nothing changes.
    auto filter = *SfzLoader::GetVoiceSoundFilter(0);
    filter.cutoff_hz = 900;
    ASSERT_TRUE(SfzLoader::SetVoiceSoundFilter(0, filter));
    EXPECT_EQ(clear(1, 0), PROJECT_UNSAVED);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), voices);
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), presets);
    EXPECT_TRUE(SfzLoader::TrackLoaded(0));
    // Saved sounds: a busy storage owner and an unacknowledged audio stop both refuse.
    ASSERT_TRUE(session.Request(ProjectRequest(2, PROJECT_SAVE_COPY, "Clearing")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    ASSERT_EQ(session.Dirty(), 0);
    EXPECT_EQ(clear(3, 0, true), PROJECT_BUSY);
    project_stop_allowed = false;
    EXPECT_EQ(clear(4, 0), PROJECT_AUDIO_BUSY);
    project_stop_allowed = true;
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), voices);
    EXPECT_TRUE(SfzLoader::TrackLoaded(0));
    EXPECT_EQ(session.Dirty(), 0);
    // Clean sounds clear without the flag; Tracks stop through the boundary and the
    // emptied maps are republished.
    const unsigned published = project_published;
    EXPECT_EQ(clear(5, 0), PROJECT_OK);
    EXPECT_GT(project_published, published);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 0);
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 0);
    for (uint8_t track = 0; track < 16; ++track) {
        EXPECT_FALSE(SfzLoader::TrackLoaded(track));
        EXPECT_EQ(SfzLoader::TrackPresetSlot(track), WaveX::kNoPreset);
        EXPECT_EQ(SfzLoader::TrackPresetId(track), 0u);
    }
    // No sample was unloaded; none has an owner, so each can be unloaded explicitly.
    const auto* record = pool_.Find(sample);
    ASSERT_NE(record, nullptr);
    EXPECT_FALSE(record->voice_owners.Any());
    EXPECT_TRUE(pool_.Releasable(sample));
    // The sounds now differ from the last save, and the Track bindings from the sequence's.
    EXPECT_EQ(session.Status().dirty, kSounds | kSequence);
    EXPECT_EQ(session.Dirty(), kSounds | kSequence);
    // The result is retained: repeating the id does not rerun or change it.
    EXPECT_FALSE(session.Request(ProjectRequest(5, PROJECT_CLEAR_SOUNDS)));
    EXPECT_EQ(session.Status().error, PROJECT_OK);
    // Unsaved (the cleared set) is refused again without the flag, accepted with it.
    EXPECT_EQ(clear(6, 0), PROJECT_UNSAVED);
    EXPECT_EQ(clear(7, PROJECT_DISCARD_CHANGES), PROJECT_OK);
    // Load restores everything the save held.
    auto load = ProjectRequest(8, PROJECT_LOAD, "Clearing");
    load.flags = PROJECT_DISCARD_CHANGES;
    ASSERT_TRUE(session.Request(load));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), voices);
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), presets);
}
TEST_F(SfzLoaderTest, ProjectSessionRequiresAudioAcknowledgementAndRejectsCompetingJobs) {
    project_stop_allowed = false;
    ASSERT_TRUE(Load(0));
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    EXPECT_FALSE(session.Request(ProjectRequest(3000, PROJECT_NEW), true));
    EXPECT_EQ(session.Status().error, PROJECT_BUSY);
    ASSERT_TRUE(session.Request(ProjectRequest(3001, PROJECT_NEW)));
    EXPECT_FALSE(session.Request(ProjectRequest(3002, PROJECT_SAVE_COPY, "Concurrent")));
    EXPECT_EQ(session.Status().completed_request_id, 3002u);
    EXPECT_EQ(session.Status().active_request_id, 3001u);
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Status().error, PROJECT_AUDIO_BUSY);
    EXPECT_TRUE(SfzLoader::TrackLoaded(0));
    EXPECT_EQ(session.Current(), nullptr);
    EXPECT_FALSE(session.Request(ProjectRequest(3001, PROJECT_NEW)));
    project_stop_allowed = true;
}
}  // namespace

namespace {
TEST_F(SfzLoaderTest, ProjectSessionRetainsInactiveSlotsAndRefusesNoMemoryOrReplacedWave) {
    project_stop_allowed = true;
    ASSERT_TRUE(Load(0));
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    ASSERT_TRUE(session.Request(ProjectRequest(4000, PROJECT_SAVE_COPY, "Base")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    auto expanded = std::make_unique<WaveX::Sequencer::Project>(*session.Current());
    std::strcpy(expanded->name, "With songs");
    expanded->patterns[127].used = true;
    std::strcpy(expanded->patterns[127].name, "Ending");
    expanded->patterns[127].pattern.tracks[15].steps[63].SetPad(7, 101);
    expanded->songs[15].used = true;
    std::strcpy(expanded->songs[15].name, "Set");
    expanded->songs[15].length = 1;
    expanded->songs[15].entries[0] = {127, 8};
    WaveX::Storage::ProjectFileJob file;
    ASSERT_TRUE(file.SaveCopy(*expanded, 4001));
    for (unsigned i = 0; i < 40000 && file.Busy(); ++i)
        file.Pump();
    ASSERT_EQ(file.Status(), WaveX::Storage::ProjectFileJob::Result::Saved);
    // The hand-made Project shares Base's sounds: its folder gets a copy of that Bank.
    const auto base_bank = *MockFatFS::Instance().GetFile("0:/wavex/projects/Base/sounds.wxb");
    MockFatFS::Instance().AddFile("0:/wavex/projects/With songs/sounds.wxb", base_bank);
    ASSERT_TRUE(session.Request(ProjectRequest(4002, PROJECT_LOAD, "With songs")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    ASSERT_TRUE(session.Request(ProjectRequest(4003, PROJECT_SAVE_COPY, "Keep songs")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_TRUE(session.Current()->patterns[127].used);
    EXPECT_EQ(session.Current()->patterns[127].pattern.tracks[15].steps[63].PadVelocity(7), 101);
    EXPECT_EQ(session.Current()->songs[15].entries[0].pattern, 127);
    EXPECT_EQ(session.Current()->songs[15].entries[0].repeats, 8);
    wxsamp_stats_t stats;
    memory_.stats(&stats);
    wxsamp_t occupied{};
    ASSERT_TRUE(memory_.alloc(stats.largest_free_bytes, &occupied));
    ASSERT_TRUE(session.Request(ProjectRequest(4004, PROJECT_LOAD, "With songs")));
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Status().error, PROJECT_NO_MEMORY);
    EXPECT_STREQ(session.Status().name, "Keep songs");
    EXPECT_TRUE(SfzLoader::TrackLoaded(0));
    memory_.release(&occupied);
    // A WAV that vanished since the save fails the Load's preflight; nothing is released.
    ASSERT_TRUE(MockFatFS::Instance().RemoveFile("/kits/b.wav"));
    ASSERT_TRUE(session.Request(ProjectRequest(4005, PROJECT_LOAD, "With songs")));
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Status().error, PROJECT_DEPENDENCY);
    EXPECT_EQ(pool_.FindByPath("/kits/a.wav")->payload.meta.total_frames, 4u);
    EXPECT_TRUE(SfzLoader::TrackLoaded(0));
    EXPECT_STREQ(session.Status().name, "Keep songs");
}
}  // namespace

namespace {
SeqSlotOpMessage SlotRequest(uint32_t id, uint8_t op, uint8_t slot, const char* name = "") {
    SeqSlotOpMessage request;
    request.request_id = id;
    request.op = op;
    request.slot = slot;
    WaveX::Protocol::detail::CopyWireString(request.name, sizeof(request.name), name);
    return request;
}
}  // namespace
TEST_F(SfzLoaderTest, ProjectPatternSlotsPreserveEditsAndSurviveProjectRecall) {
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    WaveX::PatternStore::SetProjectPatternName("");
    MixerControlHandoff mixer;
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    transport.ApplyTransport(
        {SEQ_TRANSPORT_CONFIGURE, SEQ_CLOCK_MIDI, SEQ_INPUT_STEP_RECORD, 1, 14750, 0});
    transport.ApplyPatternOp({SEQ_OP_SET_PAD, 15, 63, 7, 101, 0});
    transport.ApplyPatternOp({SEQ_OP_SET_PARAM_LOCK_SLOT, 15, 63, PARAM_FILTER_CUTOFF, 333, 3});
    ASSERT_TRUE(session.RequestPattern(SlotRequest(5000, SEQ_SLOT_COPY, 127, "Variation")));
    EXPECT_FALSE(session.Request(ProjectRequest(5001, PROJECT_NEW)));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Patterns().Status().error, SEQ_SLOT_OK);
    EXPECT_EQ(session.Current()->patterns[127].pattern.tracks[15].steps[63].PadVelocity(7), 101);
    EXPECT_EQ(session.Current()->patterns[127].pattern.tracks[15].steps[63].param_locks[3].value,
              333);
    EXPECT_EQ(session.Current()->active_pattern, 0);
    ASSERT_TRUE(session.RequestPattern(SlotRequest(5002, SEQ_SLOT_CREATE, 1, "Empty")));
    RunProject(session, exchange, transport);
    ASSERT_TRUE(session.RequestPattern(SlotRequest(5003, SEQ_SLOT_SELECT, 1)));
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Current()->active_pattern, 1);
    EXPECT_EQ(transport.pattern().tracks[15].steps[63].pad_mask, 0);
    EXPECT_DOUBLE_EQ(transport.TempoBpm(), 147.5);
    EXPECT_TRUE(transport.UsingMidiSync());
    EXPECT_EQ(transport.InputMode(), SEQ_INPUT_STEP_RECORD);
    transport.ApplyPatternOp({SEQ_OP_SET_PAD, 15, 63, 7, 99, 0});
    ASSERT_TRUE(session.RequestPattern(SlotRequest(5004, SEQ_SLOT_RENAME, 1, "Bridge")));
    RunProject(session, exchange, transport);
    EXPECT_STREQ(WaveX::PatternStore::CurrentName(), "Bridge");
    ASSERT_TRUE(session.RequestPattern(SlotRequest(5005, SEQ_SLOT_SELECT, 127)));
    RunProject(session, exchange, transport);
    EXPECT_EQ(transport.pattern().tracks[15].steps[63].PadVelocity(7), 101);
    EXPECT_EQ(session.Current()->patterns[1].pattern.tracks[15].steps[63].PadVelocity(7), 99);
    VoiceArpOpMessage arp;
    arp.request_id = 5090;
    arp.track = 15;
    arp.op = VOICE_ARP_SET;
    arp.revision = SfzLoader::ReadArpState(15).revision;
    arp.value = {1, 5, 4, 11, 99, 1, 2, 120};
    ASSERT_TRUE(SfzLoader::OnArpOp(arp));  // performance also exists on an empty Track
    const auto arp_revision = SfzLoader::ReadArpState(15).revision;
    ASSERT_TRUE(session.Request(ProjectRequest(5006, PROJECT_SAVE_COPY, "Slots")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    ASSERT_TRUE(session.Request(ProjectRequest(5007, PROJECT_NEW)));
    RunProject(session, exchange, transport);
    EXPECT_FALSE(SfzLoader::ReadArpState(15).value.enabled);
    EXPECT_NE(SfzLoader::ReadArpState(15).revision, arp_revision);
    ASSERT_TRUE(session.Request(ProjectRequest(5008, PROJECT_LOAD, "Slots")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_TRUE(WaveX::Arp::Equal(SfzLoader::ReadArpState(15).value, arp.value));
    EXPECT_TRUE(WaveX::Arp::Equal(session.Current()->tracks[15].arp, arp.value));
    ++arp.request_id;
    EXPECT_FALSE(SfzLoader::OnArpOp(arp));  // pre-recall edit revision is fenced
    ASSERT_TRUE(session.RequestPattern(SlotRequest(5009, SEQ_SLOT_SELECT, 1)));
    RunProject(session, exchange, transport);
    EXPECT_EQ(transport.pattern().tracks[15].steps[63].PadVelocity(7), 99);
    EXPECT_STREQ(WaveX::PatternStore::CurrentName(), "Bridge");
    EXPECT_FALSE(transport.IsPlaying());
}
TEST_F(SfzLoaderTest, SceneStoreSurvivesProjectSaveLoadAndRejectsBusyMutation) {
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    MixOpMessage gain;
    gain.op = MIX_OP_SET_GAIN;
    gain.track = 0;
    gain.value = WaveX::Mix::GainDbToWire(-6.0f);
    mixer.Update(gain);
    MixOpMessage mute;
    mute.op = MIX_OP_SET_MUTE;
    mute.track = 15;
    mute.value = 1;
    mixer.Update(mute);
    SceneOpMessage scene;
    scene.request_id = 5390;
    scene.op = SCENE_STORE;
    scene.slot = 7;
    std::strcpy(scene.name, "Outro");
    ASSERT_TRUE(session.RequestScene(scene));
    EXPECT_EQ(session.SceneStatus().completed_request_id, 5390u);
    EXPECT_EQ(session.SceneStatus().used_mask, 0x80);
    EXPECT_STREQ(session.SceneStatus().names[7], "Outro");
    EXPECT_FALSE(session.RequestScene(scene));  // retained completion is idempotent
    ASSERT_NE(session.Current(), nullptr);
    EXPECT_STREQ(session.Current()->scenes[7].name, "Outro");
    EXPECT_FLOAT_EQ(session.Current()->scenes[7].tracks[0].gain, mixer.Pending().tracks[0].gain);
    EXPECT_TRUE(session.Current()->scenes[7].tracks[15].mute);
    scene.request_id = 5391;
    scene.slot = 8;
    EXPECT_FALSE(session.RequestScene(scene));
    scene.slot = 0;
    std::strcpy(scene.name, " bad");
    EXPECT_FALSE(session.RequestScene(scene));
    EXPECT_EQ(session.SceneStatus().error, SCENE_BAD_NAME);
    ASSERT_TRUE(session.Request(ProjectRequest(5400, PROJECT_SAVE_COPY, "Scenes")));
    scene.request_id = 5392;
    scene.slot = 7;
    std::strcpy(scene.name, "Changed while saving");
    EXPECT_FALSE(session.RequestScene(scene));
    EXPECT_EQ(session.SceneStatus().error, SCENE_BUSY);
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    ASSERT_TRUE(session.Request(ProjectRequest(5401, PROJECT_NEW)));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_FALSE(session.Current()->scenes[7].used);
    ASSERT_TRUE(session.Request(ProjectRequest(5402, PROJECT_LOAD, "Scenes")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_STREQ(session.Current()->scenes[7].name, "Outro");
    EXPECT_FLOAT_EQ(session.Current()->scenes[7].tracks[0].gain, mixer.Pending().tracks[0].gain);
    EXPECT_TRUE(session.Current()->scenes[7].tracks[15].mute);
    scene.request_id = 5393;
    scene.op = SCENE_RECALL;
    ASSERT_TRUE(session.RequestScene(scene));
    EXPECT_TRUE(session.SceneStatus().busy);
    EXPECT_TRUE(session.Busy());
    EXPECT_FALSE(session.BlocksEdits());  // notes and MIDI clock remain live
    EXPECT_EQ(session.SceneStatus().queued_scene, 7);
    EXPECT_FALSE(session.RequestScene(scene));  // duplicate admission never queues twice
    auto conflict = scene;
    conflict.request_id = 5500;
    conflict.op = SCENE_CLEAR;
    EXPECT_FALSE(session.RequestScene(conflict));
    EXPECT_EQ(session.SceneStatus().error, SCENE_BUSY);
    EXPECT_FALSE(session.Request(ProjectRequest(5501, PROJECT_NEW)));
    EXPECT_EQ(session.Status().error, PROJECT_BUSY);
    WaveX::Mix::TrackMixer audible;
    audible.Reset();
    mixer.ApplyTo(audible);
    mixer.ApplyRecall(audible, transport.scheduler());
    EXPECT_TRUE(session.SceneStatus().busy);  // callback does not own Project status
    session.Pump();
    EXPECT_FALSE(session.SceneStatus().busy);
    EXPECT_EQ(session.SceneStatus().completed_request_id, 5393u);
    EXPECT_EQ(session.SceneStatus().active_scene, 7);
    EXPECT_EQ(session.SceneStatus().error, SCENE_OK);
    EXPECT_TRUE(audible.Track(15).mute);
    mixer.Update({MIX_OP_SET_MASTER, 0, 5400});
    mixer.Update({MIX_OP_SET_SOLO_MASK, 0, 1});
    mixer.Update({MIX_OP_SET_MUTE, 15, 1});  // unchanged Track target
    session.Pump();
    EXPECT_EQ(session.SceneStatus().active_scene, 7);
    mixer.Update({MIX_OP_SET_GAIN, 0, 6000});
    scene.op = SCENE_GET;
    scene.request_id = 5502;
    session.RequestScene(scene);
    EXPECT_EQ(session.SceneStatus().active_scene, SCENE_NONE);
    // A queued recall cancelled by Stop retains both saved data and live mix.
    transport.ApplyTransport({SEQ_TRANSPORT_PLAY, 0, 0, 0, 12000, 0});
    scene.op = SCENE_RECALL;
    scene.request_id = 5503;
    ASSERT_TRUE(session.RequestScene(scene));
    mixer.ApplyRecall(audible, transport.scheduler());
    transport.StopForProject();
    mixer.ApplyRecall(audible, transport.scheduler());
    session.Pump();
    EXPECT_EQ(session.SceneStatus().completed_request_id, 5503u);
    EXPECT_EQ(session.SceneStatus().error, SCENE_CANCELLED);
    EXPECT_EQ(session.SceneStatus().queued_scene, SCENE_NONE);
    EXPECT_FLOAT_EQ(mixer.Pending().tracks[0].gain, 1.0f);
    scene.request_id = 5394;
    scene.op = SCENE_CLEAR;
    ASSERT_TRUE(session.RequestScene(scene));
    EXPECT_EQ(session.SceneStatus().used_mask, 0);
}
TEST_F(SfzLoaderTest, ProjectPatternSlotsRejectConflictsAndPlayingWithoutMutation) {
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    WaveX::PatternStore::SetProjectPatternName("");
    MixerControlHandoff mixer;
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    EXPECT_FALSE(session.RequestPattern(SlotRequest(5100, SEQ_SLOT_CREATE, 0, "Occupied")));
    EXPECT_EQ(session.Patterns().Status().error, SEQ_SLOT_EXISTS);
    EXPECT_FALSE(session.RequestPattern(SlotRequest(5101, SEQ_SLOT_SELECT, 127)));
    EXPECT_EQ(session.Patterns().Status().error, SEQ_SLOT_EMPTY);
    EXPECT_FALSE(session.RequestPattern(SlotRequest(5102, SEQ_SLOT_CREATE, 127, " bad")));
    EXPECT_EQ(session.Patterns().Status().error, SEQ_SLOT_BAD_NAME);
    EXPECT_FALSE(session.RequestPattern(SlotRequest(5103, SEQ_SLOT_CREATE, 127, "Fill"), true));
    EXPECT_EQ(session.Patterns().Status().error, SEQ_SLOT_BUSY);
    transport.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12000, 0});
    ASSERT_TRUE(session.RequestPattern(SlotRequest(5104, SEQ_SLOT_CREATE, 127, "Fill")));
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Patterns().Status().error, SEQ_SLOT_STOP_FIRST);
    EXPECT_TRUE(transport.IsPlaying());
    EXPECT_EQ(session.Current(), nullptr);
    transport.StopForProject();
    ASSERT_TRUE(session.RequestPattern(SlotRequest(5105, SEQ_SLOT_CREATE, 127, "Fill")));
    EXPECT_FALSE(session.RequestPattern(SlotRequest(5106, SEQ_SLOT_GET, 0)));
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Patterns().Status().completed_request_id, 5105u);
    EXPECT_EQ(session.Patterns().Status().slot, 0);  // GET changes view, not job destination
    EXPECT_FALSE(session.RequestPattern(SlotRequest(5105, SEQ_SLOT_CREATE, 126, "Replay")));
    EXPECT_FALSE(session.Current()->patterns[126].used);
    ASSERT_TRUE(session.RequestPattern(SlotRequest(5107, SEQ_SLOT_SELECT, 127)));
    for (int i = 0; i < 16; ++i)
        exchange.Process(transport);
    session.Pump();  // install published, callback has not acknowledged
    EXPECT_TRUE(session.Busy());
    EXPECT_EQ(session.Current()->active_pattern, 0);
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Current()->active_pattern, 127);
}

TEST_F(SfzLoaderTest, ProjectPatternMemoryRefusalReturnsExchangeAndKeepsWorkingData) {
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    transport.ApplyPatternOp({SEQ_OP_SET_PAD, 15, 63, 7, 119, 0});
    MixerControlHandoff mixer;
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    wxsamp_stats_t stats;
    memory_.stats(&stats);
    wxsamp_t occupied{};
    ASSERT_TRUE(memory_.alloc(stats.largest_free_bytes, &occupied));
    ASSERT_TRUE(session.RequestPattern(SlotRequest(5200, SEQ_SLOT_COPY, 127, "Copy")));
    for (uint8_t row = 0; row < WaveX::Sequencer::kMaxTracks; ++row) {
        session.Pump();
        EXPECT_TRUE(session.Busy());
        EXPECT_EQ(session.Current(), nullptr);
        EXPECT_EQ(session.Patterns().Status().error, SEQ_SLOT_OK);
        EXPECT_EQ(exchange.state(), WaveX::Sequencer::PatternExchange::State::Capture);
        exchange.Process(transport);
    }
    // Allocation failure may be reported only after the callback releases its
    // capture, never while that ownership is still in flight.
    session.Pump();
    EXPECT_EQ(session.Patterns().Status().error, SEQ_SLOT_NO_MEMORY);
    EXPECT_EQ(session.Current(), nullptr);
    EXPECT_EQ(exchange.state(), WaveX::Sequencer::PatternExchange::State::Idle);
    EXPECT_EQ(transport.pattern().tracks[15].steps[63].PadVelocity(7), 119);
    memory_.release(&occupied);
    ASSERT_TRUE(session.RequestPattern(SlotRequest(5201, SEQ_SLOT_COPY, 127, "Copy")));
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Patterns().Status().error, SEQ_SLOT_OK);
}

TEST_F(SfzLoaderTest, ProjectPatternQueueAllowsEditsAndReturnsOutgoingSnapshot) {
    using namespace WaveX::Sequencer;
    PatternExchange exchange;
    SequencerTransport transport;
    transport.Init(48000, 48);
    transport.ApplyPatternOp({SEQ_OP_PATTERN_LENGTH, 0, 0, 0, 1, 0});
    MixerControlHandoff mixer;
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    ASSERT_TRUE(session.RequestPattern(SlotRequest(5300, SEQ_SLOT_COPY, 1, "Next")));
    RunProject(session, exchange, transport);
    transport.ApplyTransport({SEQ_TRANSPORT_PLAY, SEQ_CLOCK_INTERNAL, SEQ_INPUT_PLAY, 0, 12000, 0});
    ASSERT_TRUE(session.RequestPattern(SlotRequest(5301, SEQ_SLOT_LAUNCH, 1)));
    EXPECT_TRUE(session.Busy());
    EXPECT_FALSE(session.BlocksEdits());
    EXPECT_EQ(session.Patterns().Status().queued_pattern, 1);
    // Standalone New must never overwrite a buffer borrowed for launch.
    SeqFileOpMessage file;
    file.request_id = 5399;
    file.op = SEQ_FILE_NEW;
    EXPECT_FALSE(WaveX::PatternStore::Request(file, exchange));
    transport.ApplyPatternOp({SEQ_OP_SET_PAD, 15, 63, 7, 110, 0});
    TriggerEvent events[32];
    for (int i = 0; i < 200 && session.Busy(); ++i) {
        transport.Tick(events, 32);
        exchange.Process(transport);
        session.Pump();
    }
    ASSERT_FALSE(session.Busy());
    EXPECT_EQ(session.Current()->active_pattern, 1);
    EXPECT_EQ(session.Current()->patterns[0].pattern.tracks[15].steps[63].PadVelocity(7), 110);
    EXPECT_EQ(transport.pattern().tracks[15].steps[63].pad_mask, 0);
    EXPECT_TRUE(transport.IsPlaying());
    EXPECT_EQ(session.Patterns().Status().queued_pattern, 0xff);
    ASSERT_TRUE(session.RequestPattern(SlotRequest(5302, SEQ_SLOT_LAUNCH, 0)));
    exchange.Process(transport);
    transport.StopForProject();
    transport.Tick(events, 32);
    exchange.Process(transport);
    session.Pump();
    EXPECT_FALSE(session.Busy());
    EXPECT_EQ(session.Patterns().Status().error, SEQ_SLOT_CANCELLED);
    EXPECT_EQ(session.Current()->active_pattern, 1);
}

TEST_F(SfzLoaderTest, SongArrangementEditsPlaybackAndProjectRecall) {
    using namespace WaveX::Sequencer;
    PatternExchange exchange;
    SequencerTransport transport;
    transport.Init(48000, 48);
    transport.ApplyPatternOp({SEQ_OP_PATTERN_LENGTH, 0, 0, 0, 1, 0});
    MixerControlHandoff mixer;
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    ASSERT_TRUE(session.RequestPattern(SlotRequest(6000, SEQ_SLOT_COPY, 127, "Fill")));
    RunProject(session, exchange, transport);
    SeqSongOpMessage request;
    request.request_id = 6001;
    request.song = 15;
    request.op = SEQ_SONG_CREATE;
    std::strcpy(request.name, "Night song");
    ASSERT_TRUE(session.RequestSong(request));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Songs().Status().error, SEQ_SONG_OK);
    EXPECT_EQ(session.Current()->songs[15].length, 1);
    request.request_id++;
    request.op = SEQ_SONG_INSERT;
    request.entry = 1;
    request.pattern = 127;
    request.repeats = 2;
    ASSERT_TRUE(session.RequestSong(request));
    RunProject(session, exchange, transport);
    request.request_id++;
    request.op = SEQ_SONG_MOVE;
    request.destination = 0;
    ASSERT_TRUE(session.RequestSong(request));
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Current()->songs[15].entries[0].pattern, 127);
    EXPECT_EQ(session.Current()->songs[15].entries[1].pattern, 0);
    request.request_id++;
    request.op = SEQ_SONG_SET_ENTRY;
    request.entry = 1;
    request.pattern = 0;
    request.repeats = 3;
    ASSERT_TRUE(session.RequestSong(request));
    RunProject(session, exchange, transport);
    request.request_id++;
    request.op = SEQ_SONG_TEMPO;
    request.tempo_bpm_x100 = 12300;
    ASSERT_TRUE(session.RequestSong(request));
    RunProject(session, exchange, transport);
    request.request_id++;
    request.op = SEQ_SONG_PLAY;
    request.entry = 0;
    ASSERT_TRUE(session.RequestSong(request));
    TriggerEvent events[32];
    for (int i = 0; i < 30; ++i) {
        transport.Tick(events, 32);
        exchange.Process(transport);
        session.Pump();
    }
    EXPECT_TRUE(session.Busy());
    EXPECT_FALSE(session.BlocksEdits());
    EXPECT_TRUE(transport.SongActive());
    EXPECT_EQ(session.Songs().Status().completed_request_id, request.request_id);
    SeqPatternRequestMessage read;
    read.request_id = 1;
    SeqSlotPageMessage page;
    transport.BuildSlotPage(read, page);
    EXPECT_EQ(page.read_only, 1);
    EXPECT_FALSE(session.RequestPattern(SlotRequest(6100, SEQ_SLOT_CREATE, 1, "Busy")));
    EXPECT_FALSE(session.Request(ProjectRequest(6101, PROJECT_NEW)));
    // Song plays to completion without any foreground pump, including section changes.
    for (int i = 0; i < 700; ++i) {
        transport.Tick(events, 32);
        exchange.Process(transport);
    }
    EXPECT_FALSE(transport.IsPlaying());
    EXPECT_TRUE(transport.SongExitPending());
    EXPECT_TRUE(transport.SongActive());
    EXPECT_TRUE(session.Busy());
    EXPECT_FALSE(session.Request(ProjectRequest(6105, PROJECT_NEW)));
    session.Pump();  // prepare final Pattern, without releasing the Project
    EXPECT_TRUE(session.Busy());
    exchange.Process(transport);
    EXPECT_FALSE(transport.SongActive());
    session.Pump();
    EXPECT_FALSE(session.Busy());
    EXPECT_EQ(session.Current()->active_pattern, 0);
    ASSERT_TRUE(session.Request(ProjectRequest(6102, PROJECT_SAVE_COPY, "Song session")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    ASSERT_TRUE(session.Request(ProjectRequest(6103, PROJECT_NEW)));
    RunProject(session, exchange, transport);
    ASSERT_TRUE(session.Request(ProjectRequest(6104, PROJECT_LOAD, "Song session")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_EQ(session.Current()->selected_song, 15);
    EXPECT_STREQ(session.Current()->songs[15].name, "Night song");
    EXPECT_EQ(session.Current()->songs[15].entries[0].pattern, 127);
    EXPECT_EQ(session.Current()->songs[15].entries[1].repeats, 3);
    EXPECT_EQ(session.Current()->songs[15].tempo_bpm_x100, 12300);
}

TEST_F(SfzLoaderTest, SongRejectsInvalidEditsAndStopWaitsForCallbackRelease) {
    using namespace WaveX::Sequencer;
    PatternExchange exchange;
    SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    SeqSongOpMessage request;
    request.request_id = 6200;
    request.op = SEQ_SONG_CREATE;
    std::strcpy(request.name, "Loop");
    ASSERT_TRUE(session.RequestSong(request));
    RunProject(session, exchange, transport);
    request.request_id++;
    request.op = SEQ_SONG_REMOVE;
    EXPECT_FALSE(session.RequestSong(request));
    EXPECT_EQ(session.Songs().Status().error, SEQ_SONG_BAD_ENTRY);
    request.request_id++;
    request.op = SEQ_SONG_INSERT;
    request.pattern = 1;
    EXPECT_FALSE(session.RequestSong(request));
    EXPECT_EQ(session.Current()->songs[0].length, 1);
    request.request_id++;
    request.op = SEQ_SONG_PLAY;
    request.loop = 1;
    ASSERT_TRUE(session.RequestSong(request));
    TriggerEvent events[32];
    for (int i = 0; i < 30; ++i) {
        transport.Tick(events, 32);
        exchange.Process(transport);
        session.Pump();
    }
    EXPECT_TRUE(transport.SongActive());
    request.request_id++;
    request.op = SEQ_SONG_RENAME;
    EXPECT_FALSE(session.RequestSong(request));
    EXPECT_EQ(session.Songs().Status().error, SEQ_SONG_BUSY);
    request.request_id++;
    request.op = SEQ_SONG_STOP;
    ASSERT_TRUE(session.RequestSong(request));
    session.Pump();
    EXPECT_TRUE(session.Busy());
    EXPECT_TRUE(transport.SongActive());
    exchange.Process(transport);
    session.Pump();
    EXPECT_FALSE(session.Busy());
    EXPECT_EQ(session.Songs().Status().completed_request_id, request.request_id);
    EXPECT_FALSE(transport.SongActive());
}

namespace {
using WaveX::kNoPreset;
using WaveX::kNoVoice;
using WaveX::Preset;
using WaveX::PresetAddRef;
using WaveX::PresetType;
using WaveX::VoiceRef;
namespace PresetCheck = WaveX::PresetCheck;
uint8_t RunBank(WaveX::Storage::BankSession& session) {
    for (unsigned i = 0; i < 70000 && session.Busy(); ++i)
        session.Pump();
    EXPECT_FALSE(session.Busy());
    return session.Status().error;
}
BankOpMessage BankRequest(WaveX::Storage::BankSession& session,
                          uint32_t id,
                          uint8_t op,
                          const char* name = "",
                          uint8_t slot = 0) {
    BankOpMessage request;
    request.request_id = id;
    request.revision = session.Status().revision;
    request.op = op;
    request.slot = slot;
    std::snprintf(request.name, sizeof(request.name), "%s", name);
    return request;
}
BankImportMessage ImportRequest(WaveX::Storage::BankSession& session,
                                uint32_t id,
                                uint8_t op,
                                std::initializer_list<uint8_t> slots,
                                uint8_t flags = 0) {
    BankImportMessage request;
    request.request_id = id;
    request.revision = session.Status().revision;
    request.op = op;
    request.flags = flags;
    for (const auto slot: slots)
        request.selection[slot / 32] |= 1u << (slot % 32);
    return request;
}
BankExportMessage ExportRequest(WaveX::Storage::BankSession& session,
                                uint32_t id,
                                const char* name,
                                std::initializer_list<uint8_t> slots = {}) {
    BankExportMessage request;
    request.request_id = id;
    request.revision = session.Status().revision;
    std::snprintf(request.name, sizeof(request.name), "%s", name);
    for (const auto slot: slots)
        request.selection[slot / 32] |= 1u << (slot % 32);
    return request;
}
// A Bank for the tests, written through the same job Save as Bank uses: Preset
// `slot` named `name` stacking the listed Voice-table entries, whose WXV
// documents each hold one zone naming the listed WAV.
struct BankPresetSpec {
    uint8_t slot;
    const char* name;
    std::vector<uint8_t> voices;
    PresetType type = PresetType::Melodic;
};
void WriteBank(const char* bank,
               const std::vector<BankPresetSpec>& presets,
               const std::vector<std::string>& voice_paths) {
    static uint32_t request = 7000;
    WaveX::Storage::BankFileJob file;
    ASSERT_TRUE(file.Compose(bank,
                             ++request,
                             static_cast<uint16_t>(presets.size()),
                             static_cast<uint16_t>(voice_paths.size())));
    for (unsigned i = 0; i < 70000 && file.Busy() && !file.ComposeReady(); ++i)
        file.Pump();
    ASSERT_TRUE(file.ComposeReady());
    for (const auto& spec: presets) {
        Preset preset;
        std::snprintf(preset.name, sizeof(preset.name), "%s", spec.name);
        preset.type = spec.type;
        for (const auto entry: spec.voices) {
            VoiceRef ref;
            ref.voice = entry;
            ASSERT_TRUE(PresetAddRef(preset, ref));
        }
        ASSERT_TRUE(file.AppendPreset(spec.slot, preset));
    }
    for (size_t i = 0; i < voice_paths.size(); ++i) {
        auto doc = std::make_unique<WaveX::Wxv::VoiceFile>();
        std::snprintf(doc->name, sizeof(doc->name), "Voice %u", static_cast<unsigned>(i));
        doc->osc.zone_count = 1;
        std::snprintf(
            doc->osc.zones[0].path, sizeof(doc->osc.zones[0].path), "%s", voice_paths[i].c_str());
        ASSERT_TRUE(file.AppendVoice(static_cast<uint8_t>(i), *doc));
    }
    ASSERT_TRUE(file.FinishCompose());
    for (unsigned i = 0; i < 70000 && file.Busy(); ++i)
        file.Pump();
    ASSERT_EQ(file.Status(), WaveX::Storage::BankFileJob::Result::Saved);
}
uint32_t PresetIdAt(uint8_t slot) {
    return SfzLoader::WorkingPresets()->At(slot).id;
}
}  // namespace
TEST_F(SfzLoaderTest, BankSaveAsBankStoresPresetsAndSharedVoicesOnceAndRoundTrips) {
    ASSERT_TRUE(Load(0));  // Voice 0 + bridge Preset 0
    ASSERT_TRUE(Load(1));  // Voice 1 + bridge Preset 1
    auto filter = *SfzLoader::GetVoiceSoundFilter(1);
    filter.cutoff_hz = 777.f;
    ASSERT_TRUE(SfzLoader::SetVoiceSoundFilter(1, filter));
    // A user Preset stacking both Voices, and a Voice no Preset references.
    uint32_t shared = 0;
    ASSERT_EQ(SfzLoader::NewPreset("Shared", 0, PresetType::Drum, kNoPreset, shared), PRESET_OK);
    uint16_t changed = 0;
    VoiceRef second;
    second.voice = 1;
    second.volume = 0.5f;
    ASSERT_EQ(
        SfzLoader::SetPresetRef(
            pool_, shared, SfzLoader::WorkingPresets()->Find(shared)->revision, 1, second, changed),
        PRESET_OK);
    ASSERT_EQ(SfzLoader::SetPresetType(pool_,
                                       shared,
                                       SfzLoader::WorkingPresets()->Find(shared)->revision,
                                       PresetType::Drum,
                                       changed),
              PRESET_OK);
    ASSERT_NE(SfzLoader::CreateVoice(pool_, "Orphan", VoiceMode::Keyboard), 0u);  // slot 2
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    // Save as Bank (Bank 4.0): the whole set, every Preset and every Voice, and the
    // new Bank opens. The Voice no Preset names is saved too.
    ASSERT_TRUE(bank.RequestExport(ExportRequest(bank, 1, "Gig set")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_EQ(bank.Status().completed_op, BANK_EXPORT);
    EXPECT_STREQ(bank.Status().name, "Gig set");
    EXPECT_EQ(bank.Status().presets, 3);
    EXPECT_EQ(bank.Status().voices, 3);   // the shared Voice once, the Orphan too
    EXPECT_EQ(bank.Status().omitted, 0);  // nothing was left out
    ASSERT_NE(MockFatFS::Instance().GetFile("0:/wavex/banks/Gig set.wxb"), nullptr);
    // Readback of a Preset slot: name, type and ref count.
    ASSERT_FALSE(bank.Request(BankRequest(bank, 2, BANK_GET, "", 2)));
    EXPECT_TRUE(bank.Status().occupied);
    EXPECT_STREQ(bank.Status().preset, "Shared");
    EXPECT_EQ(bank.Status().preset_type, PRESET_TYPE_DRUM);
    EXPECT_EQ(bank.Status().preset_refs, 2);
    ASSERT_FALSE(bank.Request(BankRequest(bank, 3, BANK_GET, "", 3)));
    EXPECT_FALSE(bank.Status().occupied);
    EXPECT_STREQ(bank.Status().preset, "");
    // Export selected: only the chosen slot and the Voices it names.
    ASSERT_TRUE(bank.RequestExport(ExportRequest(bank, 4, "Just one", {1})));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_EQ(bank.Status().presets, 1);
    EXPECT_EQ(bank.Status().voices, 1);
    EXPECT_EQ(bank.Status().omitted, 2);
    EXPECT_FALSE(bank.RequestExport(ExportRequest(bank, 5, "Missing", {7})));
    EXPECT_EQ(bank.Status().error, BANK_EMPTY_SLOT);
    ASSERT_TRUE(bank.RequestExport(ExportRequest(bank, 6, "Gig set")));
    EXPECT_EQ(RunBank(bank), BANK_EXISTS);  // names never overwrite
    EXPECT_FALSE(bank.RequestExport(ExportRequest(bank, 7, "bad/name")));
    EXPECT_EQ(bank.Status().error, BANK_BAD_NAME);
    // Round trip: Replace complete set restores the Presets at their numbers.
    const auto track1_preset = SfzLoader::TrackPresetId(1);
    ASSERT_TRUE(bank.Request(BankRequest(bank, 8, BANK_OPEN, "Gig set")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    ASSERT_TRUE(
        bank.RequestImport(ImportRequest(bank, 9, BANK_IMPORT_ALL, {}, BANK_CONFIRM_REPLACE)));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    const auto* voices = SfzLoader::WorkingVoices();
    EXPECT_EQ(voices->Count(), 3);  // the Orphan came back with the complete set
    EXPECT_NE(voices->At(2).id, 0u);
    EXPECT_STREQ(voices->At(2).sound.name, "Orphan");
    EXPECT_STREQ(voices->At(0).sound.name, "kit.sfz");
    EXPECT_FLOAT_EQ(voices->At(1).sound.filter.cutoff_hz, 777.f);
    const auto* presets = SfzLoader::WorkingPresets();
    EXPECT_EQ(presets->Count(), 3);
    EXPECT_STREQ(presets->At(2).preset.name, "Shared");
    ASSERT_EQ(presets->At(2).preset.count, 2);
    EXPECT_EQ(presets->At(2).preset.refs[0].voice, 0);
    EXPECT_EQ(presets->At(2).preset.refs[1].voice, 1);
    EXPECT_FLOAT_EQ(presets->At(2).preset.refs[1].volume, 0.5f);
    EXPECT_EQ(presets->At(2).preset.type, PresetType::Drum);
    // Track 1 keeps Preset slot 1 (its Preset kept its identity) and plays the new Voice.
    EXPECT_EQ(SfzLoader::TrackPresetId(1), track1_preset);
    EXPECT_EQ(SfzLoader::TrackPresetSlot(1), 1);
    EXPECT_EQ(SfzLoader::TrackVoiceId(1), voices->At(1).id);
}
TEST_F(SfzLoaderTest, BankSaveCopyKeepsPresetsAndVoicesAndOpensTheCopy) {
    MockFatFS::Instance().AddFile("/new.wav", PcmWave(2048));
    WriteBank("Orig",
              {{5, "Pad", {0}}, {9, "Lead", {0, 1}, PresetType::Drum}},
              {"/new.wav", "/kits/a.wav"});
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 1, BANK_OPEN, "Orig")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_EQ(bank.Status().presets, 2);
    EXPECT_EQ(bank.Status().voices, 2);
    ASSERT_TRUE(bank.Request(BankRequest(bank, 2, BANK_SAVE_COPY, "Dup")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_STREQ(bank.Status().name, "Dup");
    EXPECT_EQ(bank.Status().presets, 2);
    EXPECT_EQ(bank.Status().voices, 2);
    ASSERT_FALSE(bank.Request(BankRequest(bank, 3, BANK_GET, "", 9)));
    EXPECT_STREQ(bank.Status().preset, "Lead");
    EXPECT_EQ(bank.Status().preset_type, PRESET_TYPE_DRUM);
    EXPECT_EQ(bank.Status().preset_refs, 2);
    // A portable copy rewrites the WAV paths beside the new Bank.
    ASSERT_TRUE(bank.Request([&] {
        auto r = BankRequest(bank, 4, BANK_SAVE_COPY, "Road");
        r.flags = BANK_WITH_SAMPLES;
        return r;
    }()));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_STREQ(bank.Status().name, "Road");
    EXPECT_NE(MockFatFS::Instance().GetFile("0:/wavex/banks/Road/samples/000-00.wav"), nullptr);
    EXPECT_NE(MockFatFS::Instance().GetFile("0:/wavex/banks/Road/samples/001-00.wav"), nullptr);
}
// Decision 5: a Bank written before 3.0 holds Voice slots; it is refused.
TEST_F(SfzLoaderTest, BankOpenRefusesABankBelowThreeZero) {
    WriteBank("Old", {{0, "P", {0}}}, {"/kits/a.wav"});
    auto& fs = MockFatFS::Instance();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 1, BANK_NEW, "Current")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    const auto revision = bank.Status().revision;
    WaveX::Wxcf::detail::WriteU16LE(fs.MutableFile("0:/wavex/banks/Old.wxb")->data() + 6, 0x0200);
    ASSERT_TRUE(bank.Request(BankRequest(bank, 2, BANK_OPEN, "Old")));
    EXPECT_EQ(RunBank(bank), BANK_BAD_FILE);
    EXPECT_STREQ(bank.Status().name, "Current");
    EXPECT_EQ(bank.Status().revision, revision);
}
TEST_F(SfzLoaderTest, BankFailuresPreserveLiveTrackPoolAndCurrentFile) {
    ASSERT_TRUE(Load(0));
    WriteBank("Stored", {{0, "Kit", {0}}}, {"/kits/a.wav"});
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 11, BANK_OPEN, "Stored")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    auto filter = *SfzLoader::GetVoiceSoundFilter(0);
    filter.cutoff_hz = 432.f;
    ASSERT_TRUE(SfzLoader::SetVoiceSoundFilter(0, filter));
    const auto id = SampleId("/kits/a.wav");
    MockFatFS::Instance().RemoveFile("/kits/a.wav");
    ASSERT_TRUE(bank.RequestImport(ImportRequest(bank, 12, BANK_IMPORT_ADD, {0})));
    EXPECT_EQ(RunBank(bank), BANK_DEPENDENCY);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 1);
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 1);
    EXPECT_EQ(SampleId("/kits/a.wav"), id);
    EXPECT_FLOAT_EQ(SfzLoader::GetVoiceSoundFilter(0)->cutoff_hz, 432.f);
    EXPECT_STREQ(bank.Status().name, "Stored");
    MockFatFS::Instance().AddFile("/kits/a.wav", PcmWave());
    bank_stop_ok = false;
    ASSERT_TRUE(bank.RequestImport(
        ImportRequest(bank, 13, BANK_IMPORT_REPLACE, {0}, BANK_CONFIRM_REPLACE)));
    EXPECT_EQ(RunBank(bank), BANK_AUDIO_BUSY);
    bank_stop_ok = true;
    EXPECT_EQ(SampleId("/kits/a.wav"), id);
    EXPECT_FLOAT_EQ(SfzLoader::GetVoiceSoundFilter(0)->cutoff_hz, 432.f);
    EXPECT_STREQ(SfzLoader::WorkingPresets()->At(0).preset.name, "kit.sfz");
    ASSERT_TRUE(bank.Request(BankRequest(bank, 14, BANK_OPEN, "Missing")));
    EXPECT_EQ(RunBank(bank), BANK_NOT_FOUND);
    EXPECT_STREQ(bank.Status().name, "Stored");
    MockFatFS::Instance().free_clusters = 0;
    ASSERT_TRUE(bank.Request(BankRequest(bank, 15, BANK_SAVE_COPY, "NoSpace")));
    EXPECT_EQ(RunBank(bank), BANK_NO_SPACE);
    EXPECT_STREQ(bank.Status().name, "Stored");
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/banks/NoSpace.wxb"), nullptr);
}
TEST_F(SfzLoaderTest, BankRejectsStaleBusyUnconfirmedAndEmptyImport) {
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    auto request = BankRequest(bank, 20, BANK_NEW, "Empty");
    EXPECT_FALSE(bank.Request(request, true));
    EXPECT_EQ(bank.Status().error, BANK_BUSY);
    ++request.request_id;
    ASSERT_TRUE(bank.Request(request));
    EXPECT_EQ(RunBank(bank), BANK_OK);
    ++request.request_id;
    EXPECT_FALSE(bank.Request(request));
    EXPECT_EQ(bank.Status().error, BANK_STALE);
    EXPECT_FALSE(bank.RequestImport(ImportRequest(bank, 23, BANK_IMPORT_ADD, {0})));
    EXPECT_EQ(bank.Status().error, BANK_EMPTY_SLOT);
    WriteBank("Populated", {{0, "P", {0}}}, {"/kits/a.wav"});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 24, BANK_OPEN, "Populated")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_FALSE(bank.RequestImport(ImportRequest(bank, 25, BANK_IMPORT_REPLACE, {0})));
    EXPECT_EQ(bank.Status().error, BANK_CONFIRM_REQUIRED);
    auto stale = ImportRequest(bank, 26, BANK_IMPORT_ADD, {0});
    --stale.revision;
    EXPECT_FALSE(bank.RequestImport(stale));
    EXPECT_EQ(bank.Status().error, BANK_STALE);
    EXPECT_FALSE(bank.RequestImport(ImportRequest(bank, 27, BANK_IMPORT_ADD, {0}), true));
    EXPECT_EQ(bank.Status().error, BANK_BUSY);
    // The retired Store/Clear/slot ops are no requests at all.
    BankOpMessage retired = BankRequest(bank, 28, BANK_RETIRED_STORE_COPY, "Retired");
    EXPECT_FALSE(bank.Request(retired));
    EXPECT_FALSE(bank.Busy());
}

TEST_F(SfzLoaderTest, BankImportAddKeepsFreePresetNumbersMovesOthersAndCommitsAllAtOnce) {
    ASSERT_TRUE(Load(0));  // Voice slot 0, bridge Preset slot 0
    const auto kit = SfzLoader::TrackVoiceId(0);
    const auto kit_preset = SfzLoader::TrackPresetId(0);
    ASSERT_EQ(SfzLoader::WorkingVoices()->Slot(kit), 0);
    MockFatFS::Instance().AddFile("/new.wav", PcmWave(2048));
    // Presets 0 and 3 share the Bank's Voice 1; Preset 127 shares Voice 0 with 0.
    WriteBank("Import",
              {{0, "Pad", {0}}, {3, "Stack", {0, 1}, PresetType::Drum}, {127, "Lead", {1}}},
              {"/new.wav", "/kits/a.wav"});
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 1, BANK_OPEN, "Import")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    bank_stopped_track = 0xff;
    const auto request = ImportRequest(bank, 2, BANK_IMPORT_ADD, {0, 3, 127});
    ASSERT_TRUE(bank.RequestImport(request));
    // Bank Preset 0's own number is taken, so it moves to the first free slot.
    EXPECT_EQ(bank.ImportDestination(0), 1);
    EXPECT_EQ(bank.ImportDestination(3), 3);
    EXPECT_EQ(bank.ImportDestination(127), 127);
    EXPECT_EQ(bank.ImportDestination(5), kNoPreset);
    while (bank.Busy()) {
        EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 1);  // nothing visible until the commit
        EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 1);
        EXPECT_EQ(SampleId("/new.wav"), 0u);
        bank.Pump();
    }
    ASSERT_EQ(bank.Status().error, BANK_OK);
    EXPECT_EQ(bank.Status().completed_op, BANK_IMPORT_ADD);
    EXPECT_EQ(bank_stopped_track, 0xff);  // Add stops nothing
    // The status goes first; then one result lists each destination.
    EXPECT_FALSE(bank.ImportResultPending());
    bank.ReplySent();
    ASSERT_TRUE(bank.ImportResultPending());
    const auto& result = bank.ImportResult();
    EXPECT_TRUE(IsValidBankImportResult(result));
    EXPECT_EQ(result.request_id, 2u);
    EXPECT_EQ(result.moved, 1);
    EXPECT_EQ(result.voices, 2);
    EXPECT_EQ(result.destination[0], 1);
    EXPECT_EQ(result.destination[3], 3);
    EXPECT_EQ(result.destination[127], 127);
    EXPECT_EQ(result.destination[5], BANK_IMPORT_NONE);
    EXPECT_EQ(result.presets_needed, 3);
    EXPECT_EQ(result.voices_needed, 2);
    // Preflight: /new.wav is new; /kits/a.wav is resident.
    EXPECT_EQ(result.needed_bytes, 2048u);
    EXPECT_EQ(result.new_samples, 1);
    EXPECT_EQ(result.free_samples, SamplePool::kCapacity - 2);
    EXPECT_GE(result.available_bytes, result.needed_bytes);
    bank.ImportResultSent();
    EXPECT_FALSE(bank.ImportResultPending());
    // Both Voices were copied into the first free Voice slots (1 and 2), never reused.
    const auto* voices = SfzLoader::WorkingVoices();
    EXPECT_EQ(voices->Count(), 3);
    EXPECT_STREQ(voices->At(1).sound.name, "Voice 0");
    EXPECT_STREQ(voices->At(2).sound.name, "Voice 1");
    // The refs are remapped from Voice-table entries to those Pool slots.
    const auto* presets = SfzLoader::WorkingPresets();
    EXPECT_EQ(presets->Count(), 4);
    EXPECT_STREQ(presets->At(1).preset.name, "Pad");
    EXPECT_EQ(presets->At(1).preset.refs[0].voice, 1);
    EXPECT_STREQ(presets->At(3).preset.name, "Stack");
    ASSERT_EQ(presets->At(3).preset.count, 2);
    EXPECT_EQ(presets->At(3).preset.refs[0].voice, 1);
    EXPECT_EQ(presets->At(3).preset.refs[1].voice, 2);
    EXPECT_EQ(presets->At(3).preset.type, PresetType::Drum);
    EXPECT_EQ(presets->At(127).preset.refs[0].voice, 2);
    for (const uint8_t slot: {uint8_t{1}, uint8_t{3}, uint8_t{127}}) {
        EXPECT_TRUE(PresetCheck::Valid(presets->At(slot).preset));
        EXPECT_EQ(presets->At(slot).preset.flags, 0);  // an imported Preset is the user's
    }
    // The existing Preset, Voice and Track are untouched.
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), kit);
    EXPECT_EQ(SfzLoader::TrackPresetId(0), kit_preset);
    const auto fresh = pool_.FindByPath("/new.wav");
    ASSERT_TRUE(fresh);
    EXPECT_TRUE(fresh->voice_owners.Test(1));
    EXPECT_EQ(fresh->used_by, 0u);
    // A delivered request id is never replayed.
    EXPECT_FALSE(bank.RequestImport(request));
    EXPECT_EQ(voices->Count(), 3);
    // A second Add copies the Voices again (no resident Voice is reused) and moves
    // the Presets that no longer find their own numbers free.
    ASSERT_TRUE(bank.RequestImport(ImportRequest(bank, 3, BANK_IMPORT_ADD, {3})));
    EXPECT_EQ(bank.ImportDestination(3), 2);
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_EQ(voices->Count(), 5);
    EXPECT_EQ(SfzLoader::WorkingPresets()->At(2).preset.refs[0].voice, 3);
    EXPECT_EQ(SfzLoader::WorkingPresets()->At(2).preset.refs[1].voice, 4);
}
TEST_F(SfzLoaderTest, BankImportAddPlacesOnePresetAtAChosenEmptySlot) {
    ASSERT_TRUE(Load(0));  // Voice slot 0, Preset slot 0
    WriteBank("Import", {{3, "Chosen", {0}}}, {"/kits/a.wav"});
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 1, BANK_OPEN, "Import")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    auto request = ImportRequest(bank, 2, BANK_IMPORT_ADD, {3});
    request.destination = 40;
    ASSERT_TRUE(bank.RequestImport(request));
    EXPECT_EQ(bank.ImportDestination(3), 40);
    ASSERT_EQ(RunBank(bank), BANK_OK);
    bank.ReplySent();
    ASSERT_TRUE(bank.ImportResultPending());
    const auto& result = bank.ImportResult();
    EXPECT_TRUE(IsValidBankImportResult(result));
    EXPECT_EQ(result.destination[3], 40);
    EXPECT_EQ(result.moved, 1);
    bank.ImportResultSent();
    const auto* presets = SfzLoader::WorkingPresets();
    EXPECT_EQ(presets->Count(), 2);
    EXPECT_STREQ(presets->At(40).preset.name, "Chosen");
    EXPECT_EQ(presets->At(3).id, 0u);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 2);
    EXPECT_EQ(presets->At(40).preset.refs[0].voice, 1);
    // The chooser saw slot 40 empty; now it is stale, and nothing changes.
    request = ImportRequest(bank, 3, BANK_IMPORT_ADD, {3});
    request.destination = 40;
    EXPECT_FALSE(bank.RequestImport(request));
    EXPECT_EQ(bank.Status().error, BANK_STALE);
    EXPECT_EQ(presets->Count(), 2);
}
TEST_F(SfzLoaderTest, BankImportFailureLeavesThePoolsAndSamplesUntouched) {
    ASSERT_TRUE(Load(0));
    MockFatFS::Instance().AddFile("/new.wav", PcmWave(2048));
    WriteBank("Broken", {{4, "Good", {0}}, {9, "Broken", {1}}}, {"/new.wav", "/missing.wav"});
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 1, BANK_OPEN, "Broken")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    wxsamp_stats_t before{}, after{};
    memory_.stats(&before);
    ASSERT_TRUE(bank.RequestImport(ImportRequest(bank, 2, BANK_IMPORT_ADD, {4, 9})));
    EXPECT_EQ(RunBank(bank), BANK_DEPENDENCY);
    memory_.stats(&after);
    EXPECT_EQ(after.in_use_bytes, before.in_use_bytes);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 1);
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 1);
    EXPECT_EQ(SampleId("/new.wav"), 0u);
    bank.ReplySent();
    ASSERT_TRUE(bank.ImportResultPending());
    EXPECT_TRUE(IsValidBankImportResult(bank.ImportResult()));
    EXPECT_EQ(bank.ImportResult().destination[4], BANK_IMPORT_NONE);
    // Unoccupied selections are refused before any work.
    EXPECT_FALSE(bank.RequestImport(ImportRequest(bank, 3, BANK_IMPORT_ADD, {5})));
    EXPECT_EQ(bank.Status().error, BANK_EMPTY_SLOT);
}
TEST_F(SfzLoaderTest, BankImportPreflightRefusesAShortfallBeforeStagingAnyAudio) {
    ASSERT_TRUE(Load(0));
    constexpr uint32_t kBytes = 3u * 1024u * 1024u;
    std::vector<BankPresetSpec> presets;
    std::vector<std::string> paths;
    static const char* const names[] = {"P0", "P1", "P2", "P3", "P4", "P5"};
    for (uint8_t i = 0; i < 6; ++i) {
        paths.push_back("/big" + std::to_string(i) + ".wav");
        MockFatFS::Instance().AddFile(paths.back(), PcmWave(kBytes));
        presets.push_back({i, names[i], {i}});
    }
    WriteBank("Big", presets, paths);
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 1, BANK_OPEN, "Big")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    wxsamp_stats_t before{}, after{};
    memory_.stats(&before);
    const auto records = pool_.Count();
    ASSERT_TRUE(bank.RequestImport(ImportRequest(bank, 2, BANK_IMPORT_ADD, {0, 1, 2, 3, 4, 5})));
    EXPECT_EQ(RunBank(bank), BANK_NO_MEMORY);
    memory_.stats(&after);
    EXPECT_EQ(after.in_use_bytes, before.in_use_bytes);
    EXPECT_EQ(pool_.Count(), records);
    EXPECT_EQ(SampleId("/big0.wav"), 0u);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 1);
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 1);
    bank.ReplySent();
    ASSERT_TRUE(bank.ImportResultPending());
    const auto& result = bank.ImportResult();
    EXPECT_TRUE(IsValidBankImportResult(result));
    EXPECT_EQ(result.error, BANK_NO_MEMORY);
    EXPECT_EQ(result.needed_bytes, 6 * kBytes);
    EXPECT_EQ(result.new_samples, 6);
    EXPECT_EQ(result.voices_needed, 6);
    EXPECT_EQ(result.voices_free, VoicePool::kCapacity - 1);
    EXPECT_EQ(result.presets_needed, 6);
    EXPECT_LT(result.available_bytes, result.needed_bytes);
    EXPECT_GT(result.available_bytes, 0u);
    EXPECT_EQ(result.destination[0], BANK_IMPORT_NONE);
}
TEST_F(SfzLoaderTest, BankImportReplaceKeepsPresetIdentityAndTrackSlotNumbersAfterTheirStop) {
    ASSERT_TRUE(Load(0));  // Voice 0, Preset 0 on Track 0
    ASSERT_TRUE(Load(1));  // Voice 1, Preset 1 on Track 1 (independent)
    const auto old_id = SfzLoader::TrackPresetId(0);
    const auto old_revision = SfzLoader::WorkingPresets()->Find(old_id)->revision;
    const auto other = SfzLoader::TrackPresetId(1);
    // Track 2 plays the same Preset as Track 0.
    ASSERT_EQ(SfzLoader::AssignPreset(pool_, 2, old_id, old_revision), PRESET_OK);
    MockFatFS::Instance().AddFile("/new.wav", PcmWave(2048));
    WriteBank("Replace", {{0, "Fresh", {0}}}, {"/new.wav"});
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 1, BANK_OPEN, "Replace")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_FALSE(bank.RequestImport(ImportRequest(bank, 2, BANK_IMPORT_REPLACE, {0})));
    EXPECT_EQ(bank.Status().error, BANK_CONFIRM_REQUIRED);
    bank_stop_ok = false;
    wxsamp_stats_t before{}, after{};
    memory_.stats(&before);
    ASSERT_TRUE(
        bank.RequestImport(ImportRequest(bank, 3, BANK_IMPORT_REPLACE, {0}, BANK_CONFIRM_REPLACE)));
    EXPECT_EQ(RunBank(bank), BANK_AUDIO_BUSY);
    memory_.stats(&after);
    EXPECT_EQ(after.in_use_bytes, before.in_use_bytes);  // staged PCM released
    EXPECT_EQ(after.objects_alive, before.objects_alive);
    EXPECT_EQ(SfzLoader::TrackPresetId(0), old_id);
    EXPECT_STREQ(SfzLoader::WorkingPresets()->At(0).preset.name, "kit.sfz");
    EXPECT_EQ(SampleId("/new.wav"), 0u);
    bank_stop_ok = true;
    bank_stopped_mask = 0;
    ASSERT_TRUE(
        bank.RequestImport(ImportRequest(bank, 4, BANK_IMPORT_REPLACE, {0}, BANK_CONFIRM_REPLACE)));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_EQ(bank_stopped_mask, 0x0005);  // only the Tracks that play the replaced Preset
    const auto* presets = SfzLoader::WorkingPresets();
    EXPECT_EQ(presets->Count(), 2);
    // The Preset kept its identity (so Tracks keep their slot number) with a new revision.
    EXPECT_EQ(presets->At(0).id, old_id);
    EXPECT_NE(presets->At(0).revision, old_revision);
    EXPECT_STREQ(presets->At(0).preset.name, "Fresh");
    EXPECT_EQ(SfzLoader::TrackPresetId(0), old_id);
    EXPECT_EQ(SfzLoader::TrackPresetId(2), old_id);
    EXPECT_EQ(SfzLoader::TrackPresetId(1), other);
    EXPECT_EQ(SfzLoader::TrackPresetSlot(0), 0);
    // The new Voice took the first free slot; the Presets' old Voices stay in the Pool.
    const auto* voices = SfzLoader::WorkingVoices();
    EXPECT_EQ(presets->At(0).preset.refs[0].voice, 2);
    EXPECT_STREQ(voices->At(2).sound.name, "Voice 0");
    EXPECT_EQ(voices->Count(), 3);
    EXPECT_NE(voices->At(0).id, 0u);
    ASSERT_TRUE(pool_.FindByPath("/kits/a.wav"));
    EXPECT_TRUE(pool_.FindByPath("/kits/a.wav")->voice_owners.Test(0));
    EXPECT_TRUE(pool_.FindByPath("/new.wav")->voice_owners.Test(2));
    // Track 0 plays the imported Preset's new Voice.
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), voices->At(2).id);
}
TEST_F(SfzLoaderTest, BankImportAllReplacesBothPoolsAndTracksKeepTheirPresetNumbers) {
    ASSERT_TRUE(Load(0));  // Voice 0, Preset 0: kit on Track 0
    ASSERT_TRUE(Load(1));  // Voice 1, Preset 1: kit on Track 1
    ASSERT_NE(SfzLoader::CreateVoice(pool_, "Spare", VoiceMode::Drum), 0u);  // Voice 2
    const auto preset1 = SfzLoader::TrackPresetId(1);
    MockFatFS::Instance().AddFile("/new.wav", PcmWave(2048));
    WriteBank("Set", {{1, "One", {0}}, {5, "Five", {1}}}, {"/new.wav", "/kits/a.wav"});
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 1, BANK_OPEN, "Set")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    const auto a = SampleId("/kits/a.wav");
    bank_stopped_mask = 0;
    bank_published = 0;
    ASSERT_TRUE(
        bank.RequestImport(ImportRequest(bank, 2, BANK_IMPORT_ALL, {}, BANK_CONFIRM_REPLACE)));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_EQ(bank_stopped_mask, 0xFFFF);
    EXPECT_GT(bank_published, 0u);
    const auto* voices = SfzLoader::WorkingVoices();
    EXPECT_EQ(voices->Count(), 2);
    EXPECT_EQ(voices->At(2).id, 0u);
    EXPECT_STREQ(voices->At(0).sound.name, "Voice 0");
    EXPECT_STREQ(voices->At(1).sound.name, "Voice 1");
    const auto* presets = SfzLoader::WorkingPresets();
    EXPECT_EQ(presets->Count(), 2);
    EXPECT_EQ(presets->At(0).id, 0u);
    EXPECT_STREQ(presets->At(1).preset.name, "One");
    EXPECT_STREQ(presets->At(5).preset.name, "Five");
    EXPECT_EQ(presets->At(1).preset.refs[0].voice, 0);
    EXPECT_EQ(presets->At(5).preset.refs[0].voice, 1);
    // Track 1 keeps Preset slot 1 (the Preset kept its identity) and plays its new
    // sound; Track 0's slot 0 is empty in the Bank, so it plays nothing.
    EXPECT_EQ(SfzLoader::TrackPresetId(1), preset1);
    EXPECT_EQ(SfzLoader::TrackPresetSlot(1), 1);
    EXPECT_EQ(SfzLoader::TrackVoiceId(1), voices->At(0).id);
    EXPECT_EQ(SfzLoader::TrackPresetId(0), 0u);
    // a.wav is used by the incoming Voice 1, so it never left; b.wav was freed.
    EXPECT_EQ(SampleId("/kits/a.wav"), a);
    EXPECT_TRUE(pool_.Find(a)->voice_owners.Test(1));
    EXPECT_EQ(SampleId("/kits/b.wav"), 0u);
    bank.ReplySent();
    ASSERT_TRUE(bank.ImportResultPending());
    const auto& result = bank.ImportResult();
    EXPECT_TRUE(IsValidBankImportResult(result));
    EXPECT_EQ(result.op, BANK_IMPORT_ALL);
    EXPECT_EQ(result.destination[1], 1);
    EXPECT_EQ(result.destination[5], 5);
    EXPECT_EQ(result.destination[0], BANK_IMPORT_NONE);
    EXPECT_EQ(result.needed_bytes, 2048u);
    EXPECT_EQ(result.voices, 2);
}
TEST_F(SfzLoaderTest, BankImportAllListsLateFailuresAndKeepsTheOtherVoices) {
    ASSERT_TRUE(Load(0));
    MockFatFS::Instance().AddFile("/new.wav", PcmWave(2048));
    MockFatFS::Instance().AddFile("/late.wav", PcmWave(2048));
    WriteBank("Late", {{0, "Late A", {0}}, {9, "Late", {1}}}, {"/new.wav", "/late.wav"});
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 1, BANK_OPEN, "Late")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    const auto preset0 = SfzLoader::TrackPresetId(0);
    bank_stopped_mask = 0;
    ASSERT_TRUE(
        bank.RequestImport(ImportRequest(bank, 2, BANK_IMPORT_ALL, {}, BANK_CONFIRM_REPLACE)));
    // The file disappears after the preflight passed and the old set was released.
    while (bank.Busy()) {
        if (bank_stopped_mask == 0xFFFF)
            MockFatFS::Instance().RemoveFile("/late.wav");
        bank.Pump();
    }
    EXPECT_EQ(bank.Status().error, BANK_PARTIAL);
    const auto* voices = SfzLoader::WorkingVoices();
    EXPECT_EQ(voices->Count(), 1);
    EXPECT_STREQ(voices->At(0).sound.name, "Voice 0");
    EXPECT_EQ(voices->At(1).id, 0u);
    // The Preset whose only Voice failed is not placed; the other lands in place.
    const auto* presets = SfzLoader::WorkingPresets();
    EXPECT_EQ(presets->Count(), 1);
    EXPECT_EQ(presets->At(9).id, 0u);
    EXPECT_STREQ(presets->At(0).preset.name, "Late A");
    EXPECT_EQ(SfzLoader::TrackPresetId(0), preset0);
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), voices->At(0).id);
    EXPECT_EQ(SampleId("/late.wav"), 0u);
    bank.ReplySent();
    ASSERT_TRUE(bank.ImportResultPending());
    EXPECT_TRUE(IsValidBankImportResult(bank.ImportResult()));
    EXPECT_EQ(bank.ImportResult().destination[0], 0);
    EXPECT_EQ(bank.ImportResult().destination[9], BANK_IMPORT_NONE);
}
TEST_F(SfzLoaderTest, BankImportAllRefusesWithoutConfirmationEmptyBankOrStop) {
    ASSERT_TRUE(Load(0));
    const auto kit = SfzLoader::TrackVoiceId(0);
    MockFatFS::Instance().AddFile("/new.wav", PcmWave(2048));
    WriteBank("Whole", {{3, "Whole", {0}}}, {"/new.wav"});
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 1, BANK_NEW, "Empty")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_FALSE(
        bank.RequestImport(ImportRequest(bank, 2, BANK_IMPORT_ALL, {}, BANK_CONFIRM_REPLACE)));
    EXPECT_EQ(bank.Status().error, BANK_EMPTY_SLOT);
    ASSERT_TRUE(bank.Request(BankRequest(bank, 3, BANK_OPEN, "Whole")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_FALSE(bank.RequestImport(ImportRequest(bank, 4, BANK_IMPORT_ALL, {})));
    EXPECT_EQ(bank.Status().error, BANK_CONFIRM_REQUIRED);
    bank_stop_ok = false;
    ASSERT_TRUE(
        bank.RequestImport(ImportRequest(bank, 5, BANK_IMPORT_ALL, {}, BANK_CONFIRM_REPLACE)));
    EXPECT_EQ(RunBank(bank), BANK_AUDIO_BUSY);
    bank_stop_ok = true;
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), kit);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 1);
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 1);
    EXPECT_EQ(SampleId("/new.wav"), 0u);
    EXPECT_NE(SampleId("/kits/b.wav"), 0u);
}
TEST_F(SfzLoaderTest, BankImportRefusesWhenThePoolsHaveTooFewFreeSlotsWithASizeReport) {
    // Voice Pool: one free slot.
    for (uint8_t i = 0; i < VoicePool::kCapacity - 1; ++i) {
        char name[24];
        std::snprintf(name, sizeof(name), "Pool %u", i);
        ASSERT_NE(SfzLoader::CreateVoice(pool_, name, VoiceMode::Keyboard), 0u);
    }
    MockFatFS::Instance().AddFile("/new.wav", PcmWave(2048));
    WriteBank("Two", {{0, "One", {0}}, {1, "Two", {1}}}, {"/new.wav", "/new.wav"});
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 1, BANK_OPEN, "Two")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    ASSERT_TRUE(bank.RequestImport(ImportRequest(bank, 2, BANK_IMPORT_ADD, {0, 1})));
    EXPECT_EQ(RunBank(bank), BANK_POOL_FULL);
    bank.ReplySent();
    ASSERT_TRUE(bank.ImportResultPending());
    EXPECT_TRUE(IsValidBankImportResult(bank.ImportResult()));
    EXPECT_EQ(bank.ImportResult().voices_needed, 2);
    EXPECT_EQ(bank.ImportResult().voices_free, 1);
    bank.ImportResultSent();
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), VoicePool::kCapacity - 1);
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 0);
    // One free slot is enough for one Preset's Voice; it takes the last free number.
    ASSERT_TRUE(bank.RequestImport(ImportRequest(bank, 3, BANK_IMPORT_ADD, {1})));
    EXPECT_EQ(RunBank(bank), BANK_OK);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), VoicePool::kCapacity);
    EXPECT_EQ(SfzLoader::WorkingPresets()->At(1).preset.refs[0].voice, VoicePool::kCapacity - 1);
    // Preset Pool: fill every slot, then Add is refused up front with the report.
    for (uint8_t i = 0; i < PresetPool::kCapacity - 1; ++i) {
        uint32_t id = 0;
        ASSERT_EQ(SfzLoader::NewPreset("Filler", kNoVoice, PresetType::Melodic, kNoPreset, id),
                  PRESET_OK);
    }
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), PresetPool::kCapacity);
    EXPECT_FALSE(bank.RequestImport(ImportRequest(bank, 4, BANK_IMPORT_ADD, {0})));
    EXPECT_EQ(bank.Status().error, BANK_PRESET_FULL);
    EXPECT_FALSE(bank.Busy());
    bank.ReplySent();
    ASSERT_TRUE(bank.ImportResultPending());
    EXPECT_TRUE(IsValidBankImportResult(bank.ImportResult()));
    EXPECT_EQ(bank.ImportResult().error, BANK_PRESET_FULL);
    EXPECT_EQ(bank.ImportResult().presets_needed, 1);
    EXPECT_EQ(bank.ImportResult().presets_free, 0);
}
TEST_F(SfzLoaderTest, BankMetadataAuthorityIsIndependentOfPrivateStaging) {
    for (unsigned mode = 0; mode < 2; ++mode) {
        SCOPED_TRACE(mode);  // cold import, sidecar-loaded warm import
        const std::string path = "/metadata" + std::to_string(mode) + ".wav";
        const std::string name = "Metadata" + std::to_string(mode);
        MockFatFS::Instance().AddFile(path, PcmWave(2048, 2));
        WaveX::SampleFile::Document geometry;
        ASSERT_TRUE(WaveX::Storage::ProbeSampleFile(path.c_str(), geometry));
        geometry.sample.channel_mode = SAMPLE_CH_RIGHT;
        geometry.sample.gain_db_x10 = -90;
        geometry.sample.start_frame = 5;
        geometry.sample.loop_start = 10;
        geometry.sample.loop_end = 100;
        geometry.sample.loop_enabled = 1;
        WaveX::Storage::SampleFileJob sidecar;
        SampleFileOpMessage save;
        save.request_id = 900 + mode;
        save.sample_id = 1024;
        save.op = SAMPLE_FILE_SAVE;
        ASSERT_TRUE(sidecar.Begin(save, path.c_str(), geometry.sample));
        for (unsigned i = 0; i < 50 && sidecar.Busy(); ++i)
            sidecar.Pump();
        ASSERT_EQ(sidecar.Error(), SAMPLE_FILE_OK);
        WriteBank(name.c_str(), {{0, "Preload test", {0}}}, {path});
        if (mode == 1) {
            const std::string sfz = "<region> sample=" + path + " key=60\n";
            MockFatFS::Instance().AddFile("/warm.sfz", {sfz.begin(), sfz.end()});
            ASSERT_TRUE(SfzLoader::Load("/warm.sfz", 2, pool_, memory_, io_.data(), io_.size()));
        }
        WaveX::Storage::BankSession bank(
            memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
        ASSERT_TRUE(bank.Request(BankRequest(bank, 100 + mode * 10, BANK_OPEN, name.c_str())));
        ASSERT_EQ(RunBank(bank), BANK_OK);
        ASSERT_TRUE(bank.RequestImport(ImportRequest(bank, 102 + mode * 10, BANK_IMPORT_ADD, {0})));
        ASSERT_EQ(RunBank(bank), BANK_OK);
        auto* record = pool_.FindByPath(path.c_str());
        ASSERT_NE(record, nullptr);
        EXPECT_EQ(record->payload.meta.channel_mode, SAMPLE_CH_RIGHT);
        EXPECT_EQ(record->payload.meta.gain_db_x10, -90);
        EXPECT_EQ(record->payload.meta.start_frame, 5u);
        EXPECT_EQ(record->payload.meta.loop_start, 10u);
        EXPECT_EQ(record->payload.meta.loop_end, 100u);
        EXPECT_TRUE(record->payload.meta.loop_enabled);
        // A resident edit remains authoritative on a subsequent import.
        record->payload.meta.channel_mode = SAMPLE_CH_LEFT;
        record->payload.meta.gain_db_x10 = -30;
        ASSERT_TRUE(bank.RequestImport(ImportRequest(bank, 103 + mode * 10, BANK_IMPORT_ADD, {0})));
        ASSERT_EQ(RunBank(bank), BANK_OK);
        EXPECT_EQ(pool_.FindByPath(path.c_str())->payload.meta.channel_mode, SAMPLE_CH_LEFT);
        EXPECT_EQ(pool_.FindByPath(path.c_str())->payload.meta.gain_db_x10, -30);
    }
}

TEST_F(SfzLoaderTest, BankImportAllTraverses128PresetsAndFullZoneMaps) {
    auto doc = std::make_unique<WaveX::Wxv::VoiceFile>();
    std::strcpy(doc->name, "Full maps");
    doc->osc.zone_count = 32;
    for (uint8_t i = 0; i < 32; ++i) {
        doc->osc.zones[i].index = i;
        std::strcpy(doc->osc.zones[i].path, "/kits/a.wav");
    }
    std::vector<uint8_t> bytes;
    const auto write = [](void* context, const void* source, size_t size) {
        auto& out = *static_cast<std::vector<uint8_t>*>(context);
        const auto* data = static_cast<const uint8_t*>(source);
        out.insert(out.end(), data, data + size);
        return true;
    };
    WaveX::BankFile::Encoder encoder({&bytes, nullptr, write, nullptr});
    using Result = WaveX::BankFile::Result;
    ASSERT_EQ(encoder.Begin("Full"), Result::More);
    for (uint16_t slot = 0; slot < 128; ++slot) {
        Preset preset;
        std::snprintf(preset.name, sizeof(preset.name), "Preset %u", slot + 1u);
        VoiceRef ref;
        ref.voice = static_cast<uint8_t>(slot);
        ASSERT_TRUE(PresetAddRef(preset, ref));
        ASSERT_EQ(encoder.AppendPreset(static_cast<uint8_t>(slot), preset), Result::More);
    }
    for (uint16_t entry = 0; entry < 128; ++entry) {
        if (entry == 127)
            std::strcpy(doc->osc.zones[31].path, "/kits/b.wav");
        ASSERT_EQ(encoder.AppendVoice(static_cast<uint8_t>(entry), *doc), Result::More);
    }
    ASSERT_EQ(encoder.Finish(), Result::Done);
    MockFatFS::Instance().AddFile("0:/wavex/banks/Full.wxb", bytes);
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 1, BANK_OPEN, "Full")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_EQ(bank.Status().presets, 128);
    EXPECT_EQ(bank.Status().voices, 128);
    ASSERT_TRUE(
        bank.RequestImport(ImportRequest(bank, 2, BANK_IMPORT_ALL, {}, BANK_CONFIRM_REPLACE)));
    // Replace complete set reads all 128 Presets and all 128 Voices twice: the
    // preflight probe, then the load. Records are read at known offsets.
    for (unsigned i = 0; i < 12000000 && bank.Busy(); ++i)
        bank.Pump();
    ASSERT_FALSE(bank.Busy());
    ASSERT_EQ(bank.Status().error, BANK_OK);
    ASSERT_NE(SampleId("/kits/a.wav"), 0u);
    ASSERT_NE(SampleId("/kits/b.wav"), 0u);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), VoicePool::kCapacity);
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), PresetPool::kCapacity);
    EXPECT_STREQ(SfzLoader::WorkingPresets()->At(127).preset.name, "Preset 128");
    EXPECT_EQ(SfzLoader::WorkingPresets()->At(127).preset.refs[0].voice, 127);
    EXPECT_FALSE(SfzLoader::TrackLoaded(0));
}

// --- Bank 4.0 (Voice/Preset roadmap Stage 7c) -------------------------------------
namespace {
// Index of a Bank file the mock card holds, scanned with the real decoder.
bool ScanBankFile(const char* path, WaveX::BankFile::Index& index) {
    const auto* bytes = MockFatFS::Instance().GetFile(path);
    if (!bytes)
        return false;
    struct Memory {
        const std::vector<uint8_t>* bytes;
        size_t position = 0;
    } memory{bytes};
    WaveX::Wxcf::IoContext io{&memory,
                              [](void* ctx, void* out, size_t n) {
                                  auto& m = *static_cast<Memory*>(ctx);
                                  if (m.position + n > m.bytes->size())
                                      return false;
                                  std::memcpy(out, m.bytes->data() + m.position, n);
                                  m.position += n;
                                  return true;
                              },
                              nullptr,
                              [](void* ctx) {
                                  auto& m = *static_cast<Memory*>(ctx);
                                  return m.position == m.bytes->size();
                              }};
    WaveX::BankFile::IndexDecoder decoder(io, index);
    auto result = WaveX::BankFile::Result::More;
    for (unsigned i = 0; i < 200000 && result == WaveX::BankFile::Result::More; ++i)
        result = decoder.Advance();
    return result == WaveX::BankFile::Result::Done;
}
}  // namespace
TEST_F(SfzLoaderTest, ExportSelectedWritesThePresetsAndOnlyTheVoicesTheyNameAtTheirSlots) {
    ASSERT_TRUE(Load(0));  // Voice 0 + Preset 0
    ASSERT_TRUE(Load(1));  // Voice 1 + Preset 1
    ASSERT_NE(SfzLoader::CreateVoice(pool_, "Loose", VoiceMode::Keyboard), 0u);  // Voice 2
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    // Whole set: both Presets and all three Voices, the loose one included.
    ASSERT_TRUE(bank.RequestExport(ExportRequest(bank, 1, "Whole")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    WaveX::BankFile::Index whole;
    ASSERT_TRUE(ScanBankFile("0:/wavex/banks/Whole.wxb", whole));
    EXPECT_EQ(whole.PresetCount(), 2u);
    EXPECT_EQ(whole.VoiceCount(), 3u);
    for (const uint8_t slot: {uint8_t{0}, uint8_t{1}, uint8_t{2}})
        EXPECT_TRUE(whole.VoiceUsed(slot)) << int(slot);
    // Export selected: Preset 1 and its Voice (Voice slot 1), at those very numbers.
    ASSERT_TRUE(bank.RequestExport(ExportRequest(bank, 2, "Subset", {1})));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    WaveX::BankFile::Index subset;
    ASSERT_TRUE(ScanBankFile("0:/wavex/banks/Subset.wxb", subset));
    EXPECT_EQ(subset.PresetCount(), 1u);
    EXPECT_FALSE(subset.presets[0].used());
    EXPECT_TRUE(subset.presets[1].used());
    EXPECT_EQ(subset.VoiceCount(), 1u);
    EXPECT_FALSE(subset.VoiceUsed(0));
    EXPECT_TRUE(subset.VoiceUsed(1));
    EXPECT_FALSE(subset.VoiceUsed(2));
    EXPECT_EQ(bank.Status().omitted, 2);  // Voices 0 and 2 were left out
    // Nothing to write is refused; so is a selected empty Preset slot.
    ASSERT_TRUE(SfzLoader::RemoveVoice(pool_, memory_, SfzLoader::WorkingVoices()->At(2).id, 1));
    EXPECT_FALSE(bank.RequestExport(ExportRequest(bank, 3, "Empty", {40})));
    EXPECT_EQ(bank.Status().error, BANK_EMPTY_SLOT);
}
TEST_F(SfzLoaderTest, ABankWithOnlyVoicesSavesAndLoads) {
    ASSERT_NE(SfzLoader::CreateVoice(pool_, "Alone", VoiceMode::Keyboard), 0u);
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.RequestExport(ExportRequest(bank, 1, "Voices only")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_EQ(bank.Status().presets, 0);
    EXPECT_EQ(bank.Status().voices, 1);
    // An empty Pool has nothing to save.
    ASSERT_TRUE(SfzLoader::RemoveVoice(pool_, memory_, SfzLoader::WorkingVoices()->At(0).id, 1));
    EXPECT_FALSE(bank.RequestExport(ExportRequest(bank, 2, "Nothing")));
    EXPECT_EQ(bank.Status().error, BANK_EMPTY_SLOT);
    // Replace complete set from the Voices-only Bank puts the Voice back.
    ASSERT_TRUE(
        bank.RequestImport(ImportRequest(bank, 3, BANK_IMPORT_ALL, {}, BANK_CONFIRM_REPLACE)));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 1);
    EXPECT_STREQ(SfzLoader::WorkingVoices()->At(0).sound.name, "Alone");
}
TEST_F(SfzLoaderTest, ImportAddAndReplaceLeaveUnreferencedVoicesBehindAndSayHowMany) {
    ASSERT_TRUE(Load(0));  // Voice 0 + Preset 0
    MockFatFS::Instance().AddFile("/new.wav", PcmWave(2048));
    // Bank Voice 0 is named by Preset 5; Voices 1 and 2 are named by nothing.
    WriteBank("Loose", {{5, "Named", {0}}}, {"/new.wav", "/kits/a.wav", "/kits/b.wav"});
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 1, BANK_OPEN, "Loose")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_EQ(bank.Status().voices, 3);
    // Add selected: only Voice 0 comes; the result reports the two left behind.
    ASSERT_TRUE(bank.RequestImport(ImportRequest(bank, 2, BANK_IMPORT_ADD, {5})));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    bank.ReplySent();
    ASSERT_TRUE(bank.ImportResultPending());
    EXPECT_TRUE(IsValidBankImportResult(bank.ImportResult()));
    EXPECT_EQ(bank.ImportResult().voices, 1);
    EXPECT_EQ(bank.ImportResult().voices_skipped, 2);
    bank.ImportResultSent();
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 2);
    // Replace selected reports the same way.
    ASSERT_TRUE(
        bank.RequestImport(ImportRequest(bank, 3, BANK_IMPORT_REPLACE, {5}, BANK_CONFIRM_REPLACE)));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    bank.ReplySent();
    ASSERT_TRUE(bank.ImportResultPending());
    EXPECT_EQ(bank.ImportResult().voices_skipped, 2);
    bank.ImportResultSent();
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 3);
    // BANK_IMPORT_ALL_VOICES brings them along: one Add of Preset 5 with every Voice.
    ASSERT_TRUE(
        bank.RequestImport(ImportRequest(bank, 4, BANK_IMPORT_ADD, {5}, BANK_IMPORT_ALL_VOICES)));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    bank.ReplySent();
    ASSERT_TRUE(bank.ImportResultPending());
    EXPECT_EQ(bank.ImportResult().voices, 3);
    EXPECT_EQ(bank.ImportResult().voices_skipped, 0);
    bank.ImportResultSent();
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 6);
    // ... and with no Preset selected at all it imports just the Bank's Voices.
    const auto presets_before = SfzLoader::WorkingPresets()->Count();
    ASSERT_TRUE(
        bank.RequestImport(ImportRequest(bank, 5, BANK_IMPORT_ADD, {}, BANK_IMPORT_ALL_VOICES)));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), presets_before);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 9);
    // A Voices-only Add never reuses a resident Voice, so it keeps filling free slots
    // and, when there are too few, refuses with the Voice-slot size report.
    for (unsigned i = 0; i < 39; ++i) {
        ASSERT_TRUE(bank.RequestImport(
            ImportRequest(bank, 10 + i, BANK_IMPORT_ADD, {}, BANK_IMPORT_ALL_VOICES)));
        ASSERT_EQ(RunBank(bank), BANK_OK);
    }
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 126);
    ASSERT_TRUE(
        bank.RequestImport(ImportRequest(bank, 100, BANK_IMPORT_ADD, {}, BANK_IMPORT_ALL_VOICES)));
    EXPECT_EQ(RunBank(bank), BANK_POOL_FULL);
    bank.ReplySent();
    ASSERT_TRUE(bank.ImportResultPending());
    EXPECT_EQ(bank.ImportResult().voices_needed, 3);
    EXPECT_EQ(bank.ImportResult().voices_free, 2);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 126);
}
TEST_F(SfzLoaderTest, ReplaceCompleteSetBringsEveryVoiceAlongNamedOrNot) {
    ASSERT_TRUE(Load(0));  // a Voice and Preset the Bank will replace
    MockFatFS::Instance().AddFile("/new.wav", PcmWave(2048));
    WriteBank("Everything", {{0, "Only", {0}}}, {"/new.wav", "/kits/a.wav", "/kits/b.wav"});
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 1, BANK_OPEN, "Everything")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    ASSERT_TRUE(
        bank.RequestImport(ImportRequest(bank, 2, BANK_IMPORT_ALL, {}, BANK_CONFIRM_REPLACE)));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    bank.ReplySent();
    ASSERT_TRUE(bank.ImportResultPending());
    EXPECT_EQ(bank.ImportResult().voices, 3);
    EXPECT_EQ(bank.ImportResult().voices_skipped, 0);
    bank.ImportResultSent();
    const auto* voices = SfzLoader::WorkingVoices();
    ASSERT_EQ(voices->Count(), 3);
    for (const uint8_t slot: {uint8_t{0}, uint8_t{1}, uint8_t{2}})
        EXPECT_NE(voices->At(slot).id, 0u) << int(slot);  // slot n holds Bank Voice n
    EXPECT_STREQ(voices->At(1).sound.name, "Voice 1");
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 1);
    EXPECT_STREQ(SfzLoader::WorkingPresets()->At(0).preset.name, "Only");
}
TEST_F(SfzLoaderTest, ABankBelowFourZeroIsRefusedAndTheOpenBankStays) {
    WriteBank("Three", {{0, "P", {0}}}, {"/kits/a.wav"});
    auto& fs = MockFatFS::Instance();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 1, BANK_NEW, "Current")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    for (const uint16_t old: {0x0300, 0x0301, 0x0200}) {
        auto* bytes = fs.MutableFile("0:/wavex/banks/Three.wxb");
        WaveX::Wxcf::detail::WriteU16LE(bytes->data() + 6, old);
        ASSERT_TRUE(bank.Request(BankRequest(bank, 2 + old, BANK_OPEN, "Three")));
        EXPECT_EQ(RunBank(bank), BANK_BAD_FILE) << old;
        EXPECT_STREQ(bank.Status().name, "Current");
    }
}

TEST_F(SfzLoaderTest, MidiProgramSelectsAResidentPoolSlotForMatchingEnabledTracks) {
    ASSERT_TRUE(Load(0));  // Pool slot 0
    ASSERT_TRUE(Load(1));  // Pool slot 1
    ASSERT_TRUE(Load(2));  // Pool slot 2
    const auto lead = SfzLoader::CreateVoice(pool_, "Lead", VoiceMode::Keyboard);
    ASSERT_EQ(SfzLoader::WorkingVoices()->Slot(lead), 3);
    // Program Change selects Preset slots: the Loads made one-ref Presets at 0-2.
    uint32_t lead_preset = 0;
    ASSERT_EQ(SfzLoader::NewPreset("Lead", 3, WaveX::PresetType::Melodic, 3, lead_preset),
              PRESET_OK);
    for (uint8_t track = 0; track < 16; ++track)
        ASSERT_TRUE(SfzLoader::SetTrackMidiIn(track, TRACK_MIDI_IN_OFF));
    ASSERT_TRUE(SfzLoader::SetTrackMidiIn(0, 3));
    ASSERT_TRUE(SfzLoader::SetTrackMidiIn(1, TRACK_MIDI_IN_OMNI));
    ASSERT_TRUE(SfzLoader::SetTrackMidiIn(2, 3));
    ASSERT_TRUE(SfzLoader::SetTrackProgramChange(2, false));
    const auto kept = SfzLoader::TrackVoiceId(2);
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    wxsamp_stats_t before{}, after{};
    memory_.stats(&before);
    bank_stopped_mask = bank_published = 0;
    // No Bank is open and no card is read: program 3 is Preset slot 3.
    ASSERT_TRUE(bank.ProgramChange(MidiProgramMessage(3, 2)));
    EXPECT_FALSE(bank.Busy());
    EXPECT_EQ(bank.Status().completed_op, BANK_PROGRAM_RECALL);
    EXPECT_EQ(bank.Status().error, BANK_OK);
    EXPECT_TRUE(bank.ReplyPending());
    EXPECT_EQ(bank_stopped_mask, 3u);
    EXPECT_EQ(bank_published, 1u);
    EXPECT_EQ(SfzLoader::TrackPresetId(0), lead_preset);
    EXPECT_EQ(SfzLoader::TrackPresetId(1), lead_preset);
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), lead);
    EXPECT_EQ(SfzLoader::TrackVoiceId(1), lead);
    EXPECT_EQ(SfzLoader::TrackVoiceId(2), kept);
    EXPECT_EQ(SfzLoader::TrackMidiIn(0), 3);
    memory_.stats(&after);
    EXPECT_EQ(after.in_use_bytes, before.in_use_bytes);
    // The replaced Presets and sounds stay in their pools; nothing is freed or reloaded.
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 4);
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 4);
    auto filter = *SfzLoader::GetVoiceSoundFilter(0);
    filter.cutoff_hz = 333.f;
    ASSERT_TRUE(SfzLoader::SetVoiceSoundFilter(0, filter));
    EXPECT_FLOAT_EQ(SfzLoader::GetVoiceSoundFilter(1)->cutoff_hz, 333.f);  // one shared sound
    // Repeating the program is a new event but nothing needs stopping.
    const auto first = bank.Status().completed_request_id;
    bank_stopped_mask = bank_published = 0;
    ASSERT_TRUE(bank.ProgramChange(MidiProgramMessage(3, 2)));
    EXPECT_NE(bank.Status().completed_request_id, first);
    EXPECT_EQ(bank_stopped_mask, 0u);
    EXPECT_EQ(bank_published, 0u);
    // Back to Preset slot 0, which still plays Voice slot 0.
    ASSERT_TRUE(bank.ProgramChange(MidiProgramMessage(0, 2)));
    EXPECT_EQ(SfzLoader::TrackPresetId(0), SfzLoader::WorkingPresets()->At(0).id);
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), SfzLoader::WorkingVoices()->At(0).id);
}
TEST_F(SfzLoaderTest, MidiProgramEmptySlotOrRefusedStopKeepsEveryTrack) {
    ASSERT_TRUE(Load(0));
    ASSERT_TRUE(Load(1));
    ASSERT_TRUE(SfzLoader::SetTrackMidiIn(0, TRACK_MIDI_IN_OMNI));
    ASSERT_TRUE(SfzLoader::SetTrackMidiIn(1, TRACK_MIDI_IN_OMNI));
    for (uint8_t track = 2; track < 16; ++track)
        ASSERT_TRUE(SfzLoader::SetTrackProgramChange(track, false));
    const auto first = SfzLoader::TrackVoiceId(0);
    const auto second = SfzLoader::TrackVoiceId(1);
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    bank_stopped_mask = 0;
    EXPECT_FALSE(bank.ProgramChange(MidiProgramMessage(40, 15)));
    EXPECT_EQ(bank.Status().error, BANK_EMPTY_SLOT);
    EXPECT_EQ(bank_stopped_mask, 0u);
    bank_stop_ok = false;
    EXPECT_FALSE(bank.ProgramChange(MidiProgramMessage(1, 15)));
    bank_stop_ok = true;
    EXPECT_EQ(bank.Status().error, BANK_AUDIO_BUSY);
    EXPECT_EQ(bank_stopped_mask, 1u);  // only Track 0 was changing sound
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), first);
    EXPECT_EQ(SfzLoader::TrackVoiceId(1), second);
}
TEST_F(SfzLoaderTest, MidiProgramIgnoresBusyUnmatchedAndInvalidEventsWithoutQueue) {
    ASSERT_TRUE(Load(0));
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    const auto completed = bank.Status().completed_request_id;
    EXPECT_FALSE(bank.ProgramChange(MidiProgramMessage(0, 0), true));
    for (uint8_t track = 0; track < 16; ++track)
        ASSERT_TRUE(SfzLoader::SetTrackMidiIn(track, 16));
    EXPECT_FALSE(bank.ProgramChange(MidiProgramMessage(0, 0)));
    EXPECT_FALSE(bank.ProgramChange(MidiProgramMessage(0, 16)));
    EXPECT_FALSE(bank.ProgramChange(MidiProgramMessage(128, 15)));
    EXPECT_EQ(bank.Status().completed_request_id, completed);
    EXPECT_FALSE(bank.Busy());
}
TEST_F(SfzLoaderTest, MidiProgramCanSwitchAll16OmniTracks) {
    const auto pad = SfzLoader::CreateVoice(pool_, "Pad", VoiceMode::Keyboard);
    ASSERT_NE(pad, 0u);
    uint32_t pad_preset = 0;
    ASSERT_EQ(SfzLoader::NewPreset("Pad", 0, WaveX::PresetType::Melodic, 0, pad_preset), PRESET_OK);
    for (uint8_t track = 0; track < 16; ++track) {
        EXPECT_TRUE(SfzLoader::TrackProgramChange(track));
        ASSERT_TRUE(SfzLoader::SetTrackMidiIn(track, TRACK_MIDI_IN_OMNI));
    }
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    bank_stopped_mask = 0;
    ASSERT_TRUE(bank.ProgramChange(MidiProgramMessage(0, 15)));
    EXPECT_EQ(bank_stopped_mask, 0xffffu);
    for (uint8_t track = 0; track < 16; ++track) {
        EXPECT_EQ(SfzLoader::TrackPresetId(track), pad_preset);
        EXPECT_EQ(SfzLoader::TrackVoiceId(track), pad);
    }
}

namespace {
// A Pool command naming the sound now at `slot`, as the Pool view would.
PoolOpMessage PoolRequest(uint32_t id, uint8_t op, uint8_t slot) {
    PoolOpMessage m;
    m.request_id = id;
    m.op = op;
    m.slot = slot;
    if (const auto* live = SfzLoader::WorkingVoices(); live && op != POOL_NEW) {
        m.id = live->At(slot).id;
        m.revision = live->At(slot).revision;
    }
    return m;
}
WaveX::Storage::PoolSession MakePool(SampleMemMgr& memory, SamplePool& pool) {
    bank_stop_ok = true;
    bank_stopped_mask = 0;
    bank_published = 0;
    return WaveX::Storage::PoolSession(memory, pool, {StopBankTest, PublishBankTest});
}
}  // namespace
TEST_F(SfzLoaderTest, PoolPageReportsSlotsTracksAndAGenerationThatTracksChanges) {
    ASSERT_TRUE(Load(0));
    ASSERT_TRUE(Load(1));
    ASSERT_TRUE(SfzLoader::SetTrackMidiIn(3, 1));
    auto session = MakePool(memory_, pool_);
    // A Voice reaches a Track through a Preset: the Pool view lists the Tracks
    // whose Preset references the sound.
    const auto& second = SfzLoader::WorkingVoices()->At(1);
    ASSERT_TRUE(SfzLoader::AssignVoice(pool_, 3, second.id, second.revision));
    PoolPageMessage page;
    WaveX::Storage::PoolSession::Page(7, 0, page);
    EXPECT_TRUE(IsValidPoolPage(page));
    EXPECT_EQ(page.request_id, 7u);
    EXPECT_EQ(page.count, 2);
    EXPECT_EQ(page.generation, SfzLoader::PoolGeneration());
    const auto* live = SfzLoader::WorkingVoices();
    EXPECT_EQ(page.entries[0].id, live->At(0).id);
    EXPECT_EQ(page.entries[0].revision, live->At(0).revision);
    EXPECT_EQ(page.entries[0].tracks, 0x0001);
    EXPECT_EQ(page.entries[1].tracks, 0x000A);  // Tracks 1 and 3
    EXPECT_GT(page.entries[0].zones, 0);
    EXPECT_STREQ(page.entries[0].name, live->At(0).sound.name);
    EXPECT_EQ(page.entries[0].mode,
              live->At(0).sound.mode == VoiceMode::Drum ? POOL_MODE_KIT : POOL_MODE_KEYS);
    EXPECT_EQ(page.entries[2].id, 0u);
    WaveX::Storage::PoolSession::Page(8, 7, page);
    EXPECT_TRUE(IsValidPoolPage(page));
    EXPECT_EQ(page.entries[15].id, 0u);
    // Renaming a sound changes the generation; reading does not.
    const auto before = SfzLoader::PoolGeneration();
    EXPECT_EQ(SfzLoader::PoolGeneration(), before);
    auto rename = PoolRequest(2, POOL_RENAME, 0);
    std::strcpy(rename.name, "Renamed");
    ASSERT_TRUE(session.Request(rename));
    EXPECT_NE(SfzLoader::PoolGeneration(), before);
    EXPECT_EQ(session.Status().generation, SfzLoader::PoolGeneration());
    EXPECT_STREQ(live->At(0).sound.name, "Renamed");
}
TEST_F(SfzLoaderTest, PoolAssignAndUnassignAreRetiredInFavourOfPresets) {
    ASSERT_TRUE(Load(0));
    ASSERT_TRUE(Load(1));
    auto assign = PoolRequest(1, POOL_ASSIGN, 1);
    assign.track = 0;
    EXPECT_FALSE(IsValidPoolOp(assign));
    auto unassign = PoolRequest(2, POOL_UNASSIGN, 1);
    unassign.track = 0;
    EXPECT_FALSE(IsValidPoolOp(unassign));
    auto session = MakePool(memory_, pool_);
    EXPECT_FALSE(session.Request(assign));
}
TEST_F(SfzLoaderTest, PoolDuplicateFillsAFreeSlotOrReplacesAndRetargetsTracks) {
    ASSERT_TRUE(Load(0));
    ASSERT_TRUE(Load(1));
    auto session = MakePool(memory_, pool_);
    const auto* live = SfzLoader::WorkingVoices();
    const auto first = live->At(0).id;
    const auto samples = pool_.Count();
    auto copy = PoolRequest(1, POOL_DUPLICATE, 0);
    copy.dest = POOL_FIRST_FREE;
    std::strcpy(copy.name, "Copy");
    ASSERT_TRUE(session.Request(copy));
    EXPECT_EQ(session.Status().slot, 2);
    EXPECT_EQ(live->At(2).id, session.Status().id);
    EXPECT_STREQ(live->At(2).sound.name, "Copy");
    EXPECT_EQ(session.Status().tracks, 0u);
    EXPECT_EQ(bank_stopped_mask, 0u);
    EXPECT_EQ(pool_.Count(), samples);  // the copy shares its samples
    // Copy here over slot 2 (played by Track 1 and Track 5) asks first, then
    // the copy takes the slot and both Tracks play it.
    ASSERT_TRUE(SfzLoader::SetTrackMidiIn(5, 1));
    ASSERT_TRUE(SfzLoader::AssignVoice(pool_, 5, live->At(1).id, live->At(1).revision));
    auto over = PoolRequest(3, POOL_DUPLICATE, 0);
    over.dest = 1;
    over.dest_id = live->At(1).id;
    std::strcpy(over.name, "Over");
    EXPECT_FALSE(session.Request(over));
    EXPECT_EQ(session.Status().error, POOL_CONFIRM_REQUIRED);
    over.request_id = 4;
    over.flags = POOL_CONFIRM;
    bank_stopped_mask = 0;
    ASSERT_TRUE(session.Request(over));
    EXPECT_EQ(bank_stopped_mask, 0x0022);
    EXPECT_EQ(session.Status().tracks, 0x0022);
    EXPECT_EQ(session.Status().slot, 1);
    EXPECT_STREQ(live->At(1).sound.name, "Over");
    EXPECT_EQ(SfzLoader::TrackVoiceId(1), live->At(1).id);
    EXPECT_EQ(SfzLoader::TrackVoiceId(5), live->At(1).id);
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), first);
    EXPECT_EQ(live->Count(), 3);
    // A repeated request is answered from the retained status, not rerun.
    session.ReplySent();
    EXPECT_FALSE(session.Request(over));
    EXPECT_TRUE(session.ReplyPending());
    EXPECT_EQ(session.Status().error, POOL_OK);
    EXPECT_EQ(live->Count(), 3);
}
TEST_F(SfzLoaderTest, PoolMoveSwapsSlotsWhileTracksKeepTheirSounds) {
    ASSERT_TRUE(Load(0));
    ASSERT_TRUE(Load(1));
    auto session = MakePool(memory_, pool_);
    const auto* live = SfzLoader::WorkingVoices();
    const auto first = live->At(0).id;
    const auto second = live->At(1).id;
    const auto sample = SampleId("/kits/a.wav");
    auto move = PoolRequest(1, POOL_MOVE, 0);
    move.dest = 9;
    ASSERT_TRUE(session.Request(move));
    EXPECT_EQ(live->Slot(first), 9);
    EXPECT_EQ(live->At(0).id, 0u);
    EXPECT_EQ(session.Status().slot, 9);
    EXPECT_EQ(bank_stopped_mask, 0u);  // nobody changes sound
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), first);
    EXPECT_TRUE(pool_.Find(sample)->voice_owners.Test(9));
    EXPECT_FALSE(pool_.Find(sample)->voice_owners.Test(0));
    auto swap = PoolRequest(2, POOL_MOVE, 9);
    swap.dest = 1;
    EXPECT_FALSE(session.Request(swap));  // the view must name slot 1's sound
    EXPECT_EQ(session.Status().error, POOL_STALE);
    swap.request_id = 3;
    swap.dest_id = second;
    ASSERT_TRUE(session.Request(swap));
    EXPECT_EQ(live->Slot(first), 1);
    EXPECT_EQ(live->Slot(second), 9);
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), first);
    EXPECT_EQ(SfzLoader::TrackVoiceId(1), second);
    // Presets name Voice slots, so a Move rewrites their refs: each Preset still
    // plays the sound it played, now at its new number.
    const auto* presets = SfzLoader::WorkingPresets();
    EXPECT_EQ(presets->At(0).preset.refs[0].voice, 1);
    EXPECT_EQ(presets->At(1).preset.refs[0].voice, 9);
    // Program Change addresses Preset slots, which a Voice move leaves alone.
    for (uint8_t track = 1; track < 16; ++track)
        ASSERT_TRUE(SfzLoader::SetTrackProgramChange(track, false));
    ASSERT_TRUE(SfzLoader::SetTrackMidiIn(0, TRACK_MIDI_IN_OMNI));
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.ProgramChange(MidiProgramMessage(1, 0)));
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), second);
}
TEST_F(SfzLoaderTest, PoolRemoveConfirmsUnassignsItsTracksAndFreesUnsharedSamples) {
    ASSERT_TRUE(Load(0));
    auto session = MakePool(memory_, pool_);
    ASSERT_NE(SampleId("/kits/a.wav"), 0u);
    auto remove = PoolRequest(1, POOL_REMOVE, 0);
    EXPECT_FALSE(session.Request(remove));
    EXPECT_EQ(session.Status().error, POOL_CONFIRM_REQUIRED);
    remove.request_id = 2;
    remove.flags = POOL_CONFIRM;
    ASSERT_TRUE(session.Request(remove));
    EXPECT_EQ(bank_stopped_mask, 0x0001);
    EXPECT_EQ(session.Status().tracks, 0x0001);
    EXPECT_EQ(session.Status().slot, 0xFF);
    // The Preset lost its ref (the UI asked first) but the Track keeps the Preset.
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), 0u);
    ASSERT_NE(SfzLoader::TrackPresetId(0), 0u);
    EXPECT_EQ(SfzLoader::WorkingPresets()->At(0).preset.count, 0);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 0);
    EXPECT_EQ(SampleId("/kits/a.wav"), 0u);
    EXPECT_EQ(SampleId("/kits/b.wav"), 0u);
    remove.request_id = 3;
    EXPECT_FALSE(session.Request(remove));
    EXPECT_EQ(session.Status().error, POOL_EMPTY_SLOT);
}
TEST_F(SfzLoaderTest, PoolNewAndBusyFullAndStaleRefusalsChangeNothing) {
    auto session = MakePool(memory_, pool_);
    auto created = PoolRequest(1, POOL_NEW, 0);
    created.dest = 127;
    created.mode = POOL_MODE_KIT;
    std::strcpy(created.name, "Drums");
    EXPECT_FALSE(session.Request(created, true));
    EXPECT_EQ(session.Status().error, POOL_BUSY);
    EXPECT_EQ(bank_published, 0u);
    created.request_id = 2;
    ASSERT_TRUE(session.Request(created));
    const auto* live = SfzLoader::WorkingVoices();
    EXPECT_EQ(session.Status().slot, 127);
    EXPECT_EQ(live->At(127).sound.mode, VoiceMode::Drum);
    created.request_id = 3;  // slot 127 is no longer empty
    EXPECT_FALSE(session.Request(created));
    EXPECT_EQ(session.Status().error, POOL_STALE);
    for (uint8_t i = 1; i < VoicePool::kCapacity; ++i)
        ASSERT_NE(SfzLoader::CreateVoice(pool_, "Fill", VoiceMode::Keyboard), 0u);
    created.request_id = 4;
    created.dest = POOL_FIRST_FREE;
    EXPECT_FALSE(session.Request(created));
    EXPECT_EQ(session.Status().error, POOL_FULL);
    auto copy = PoolRequest(5, POOL_DUPLICATE, 127);
    copy.dest = POOL_FIRST_FREE;
    std::strcpy(copy.name, "Copy");
    EXPECT_FALSE(session.Request(copy));
    EXPECT_EQ(session.Status().error, POOL_FULL);
    auto stale = PoolRequest(6, POOL_RENAME, 127);
    ++stale.revision;  // a later edit the view has not seen
    std::strcpy(stale.name, "Late");
    EXPECT_FALSE(session.Request(stale));
    EXPECT_EQ(session.Status().error, POOL_STALE);
    EXPECT_STREQ(live->At(127).sound.name, "Drums");
}

TEST_F(SfzLoaderTest, AllocationInheritanceSoundUndoAndStaleEditProtection) {
    ASSERT_TRUE(Load(0));
    AllocationOpMessage op;
    op.request_id = 940001;
    AddressTrackVoice(op, 0);
    op.revision = EditOf(0).revision;
    op.op = ALLOC_SET;
    op.policy = {Allocation::PlayMode::Mono, 3, Allocation::StealFrom::OwnOnly};
    ASSERT_TRUE(SfzLoader::OnAllocationOp(op));
    EXPECT_TRUE(EditOf(0).dirty);
    SequencerVoiceMap prepared;
    SfzLoader::PrepareSequencerVoices(prepared);
    EXPECT_EQ(prepared.tracks[0].policy, op.policy);
    EXPECT_FALSE(SfzLoader::OnAllocationOp(op));
    op.request_id++;
    op.policy.limit = 4;
    EXPECT_FALSE(SfzLoader::OnAllocationOp(op));  // stale revision
    op.request_id++;
    op.scope = ALLOC_TRACK;  // the Track override: a Track address and its own revision
    op.track = 0;
    op.voice = 0;
    op.voice_id = 0;
    op.revision = AllocOf(0, ALLOC_TRACK).revision;
    op.inherit = 0;
    op.policy = {Allocation::PlayMode::Poly, 2, Allocation::StealFrom::OwnFirst};
    ASSERT_TRUE(SfzLoader::OnAllocationOp(op));
    SfzLoader::PrepareSequencerVoices(prepared);
    EXPECT_EQ(prepared.tracks[0].policy, op.policy);
    op.request_id++;
    op.revision = AllocOf(0, ALLOC_TRACK).revision;
    op.op = ALLOC_REVERT;
    ASSERT_TRUE(SfzLoader::OnAllocationOp(op));
    EXPECT_TRUE(SfzLoader::TrackAllocation(0).inherit);
    EXPECT_TRUE(EditOf(0).dirty);  // Track undo did not consume sound undo.
    op.request_id++;
    AddressTrackVoice(op, 0);  // back to the Sound scope: the Voice address and its revision
    op.revision = EditOf(0).revision;
    op.scope = ALLOC_SOUND;
    op.inherit = 0;
    ASSERT_TRUE(SfzLoader::OnAllocationOp(op));
    EXPECT_EQ(AllocOf(0, ALLOC_SOUND).sound, Allocation::Policy{});
    EXPECT_FALSE(EditOf(0).dirty);
}

TEST_F(SfzLoaderTest, StandaloneSidecarRestoresImportedSampleDefaults) {
    WaveX::SampleFile::Document geometry;
    ASSERT_TRUE(WaveX::Storage::ProbeSampleFile("/kits/a.wav", geometry));
    geometry.sample.start_frame = 1;
    geometry.sample.loop_start = 1;
    geometry.sample.gain_db_x10 = -60;
    WaveX::Storage::SampleFileJob job;
    SampleFileOpMessage request;
    request.request_id = 1;
    request.sample_id = 1024;
    request.op = SAMPLE_FILE_SAVE;
    ASSERT_TRUE(job.Begin(request, "/kits/a.wav", geometry.sample));
    for (unsigned i = 0; i < 20 && job.Busy(); ++i)
        job.Pump();
    ASSERT_FALSE(job.Busy());
    ASSERT_EQ(job.Error(), SAMPLE_FILE_OK);
    ASSERT_TRUE(Load(0));
    const auto* record = pool_.FindByPath("/kits/a.wav");
    ASSERT_NE(record, nullptr);
    EXPECT_EQ(record->payload.meta.start_frame, 1u);
    EXPECT_EQ(record->payload.meta.gain_db_x10, -60);
}

TEST_F(SfzLoaderTest, ArpPerformanceSurvivesSoundEditsUndoAndVoiceRecall) {
    ASSERT_TRUE(Load(0));
    VoiceArpOpMessage m;
    m.request_id = 99601;
    m.op = VOICE_ARP_SET;
    m.revision = SfzLoader::ReadArpState(0).revision;
    m.value = {1, 3, 2, 6, 90, 1, 1, 99};
    ASSERT_TRUE(SfzLoader::OnArpOp(m));
    auto state = SfzLoader::ReadArpState(0);
    EXPECT_TRUE(WaveX::Arp::Equal(state.value, m.value));
    EXPECT_FALSE(SfzLoader::OnArpOp(m));
    ++m.request_id;
    EXPECT_FALSE(SfzLoader::OnArpOp(m));
    EXPECT_EQ(SfzLoader::ReadArpState(0).error, VOICE_ERROR_BAD_FILE);
    const auto arp_revision = SfzLoader::ReadArpState(0).revision;
    const auto sound_before = EditOf(0);
    VoiceEditOpMessage sound;
    AddressTrackVoice(sound, 0);
    sound.request_id = 99610;
    sound.revision = sound_before.revision;
    sound.op = VOICE_EDIT_FILTER;
    sound.sound.cutoff_hz = 12345;
    ASSERT_TRUE(SfzLoader::OnEditOp(sound));
    EXPECT_EQ(SfzLoader::ReadArpState(0).revision, arp_revision);
    sound.request_id++;
    sound.revision = EditOf(0).revision;
    sound.op = VOICE_EDIT_REVERT;
    ASSERT_TRUE(SfzLoader::OnEditOp(sound));
    EXPECT_TRUE(WaveX::Arp::Equal(SfzLoader::ReadArpState(0).value, m.value));
    EXPECT_EQ(SfzLoader::ReadArpState(0).revision, arp_revision);
    EXPECT_EQ(Edit(VOICE_OP_SAVE, 0, "Test Arp").error, VOICE_ERROR_NONE);
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, 0));
    ASSERT_TRUE(SfzLoader::Load("0:/wavex/voices/Test Arp.wxv",
                                0,
                                pool_,
                                memory_,
                                io_.data(),
                                static_cast<uint32_t>(io_.size())));
    EXPECT_TRUE(WaveX::Arp::Equal(SfzLoader::ReadArpState(0).value, m.value));
    ASSERT_TRUE(SfzLoader::Load("0:/wavex/voices/Test Arp.wxv",
                                1,
                                pool_,
                                memory_,
                                io_.data(),
                                static_cast<uint32_t>(io_.size())));
    EXPECT_FALSE(SfzLoader::ReadArpState(1).value.enabled);
    EXPECT_EQ(SfzLoader::ReadArpState(0).revision, arp_revision);
}

TEST_F(SfzLoaderTest, TagMetadataUsesRevisionAndNeverStopsVoices) {
    auto before = Edit(VOICE_OP_NEW_KEYBOARD, 3, "Tagged keys");
    ASSERT_EQ(before.error, VOICE_ERROR_NONE);
    VoiceOpMessage request = VoiceOpFor(91000, 3, VOICE_OP_SET_TAGS, "");
    request.tags = 0x92;
    request.revision = before.revision;
    ASSERT_NE(request.revision, 0);
    ASSERT_TRUE(SfzLoader::Begin(request));
    EXPECT_FALSE(SfzLoader::VoiceStopPending());
    EXPECT_FALSE(SfzLoader::Busy());
    auto after = Edit(VOICE_OP_GET_PAD_MAP, 3);
    EXPECT_EQ(after.tags, 0x92);
    EXPECT_NE(after.revision, before.revision);
    request.request_id++;
    request.tags = 1;
    EXPECT_FALSE(SfzLoader::Begin(request));
    auto rejected = Edit(VOICE_OP_GET_PAD_MAP, 3);
    EXPECT_EQ(rejected.tags, 0x92);
    EXPECT_EQ(rejected.error, VOICE_ERROR_BAD_FILE);
}

TEST_F(SfzLoaderTest, TagMetadataPersistsThroughVoiceSaveAndRecall) {
    ASSERT_TRUE(Load(0));
    const auto before = Edit(VOICE_OP_GET_PAD_MAP, 0);
    VoiceOpMessage request = VoiceOpFor(91010, 0, VOICE_OP_SET_TAGS, "");
    request.revision = before.revision;
    request.tags = 0xA5;
    ASSERT_TRUE(SfzLoader::Begin(request));
    EXPECT_EQ(Edit(VOICE_OP_SAVE, 0, "Test Tags").error, VOICE_ERROR_NONE);
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, 0));
    ASSERT_TRUE(SfzLoader::Load("0:/wavex/voices/Test Tags.wxv",
                                0,
                                pool_,
                                memory_,
                                io_.data(),
                                static_cast<uint32_t>(io_.size())));
    EXPECT_EQ(Edit(VOICE_OP_GET_PAD_MAP, 0).tags, 0xA5);
}

TEST_F(SfzLoaderTest, ProjectSaveMaterializesUnsavedResidentDependencyBeforeSampleEdits) {
    project_stop_allowed = true;
    ASSERT_TRUE(Load(0));
    const auto id = SampleId("/kits/a.wav");
    auto* source = pool_.Find(id);
    ASSERT_NE(source, nullptr);
    source->payload.path[0] = 0;
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    ASSERT_TRUE(session.Request(ProjectRequest(11001, PROJECT_SAVE_COPY, "Resident edit")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    ASSERT_NE(source->payload.path[0], 0);
    ASSERT_NE(MockFatFS::Instance().GetFile(source->payload.path), nullptr);
    bool captured = false;
    for (uint16_t i = 0; i < session.Current()->sample_count; ++i) {
        const auto& sample = session.Current()->samples[i];
        if (!std::strcmp(sample.path, source->payload.path))
            captured = true;
    }
    EXPECT_TRUE(captured);
}

TEST_F(SfzLoaderTest, PlaybackModeRevertsAndPersistsWithoutChangingSampleOwnership) {
    ASSERT_TRUE(Load(0));
    const auto count = pool_.Count();
    VoiceOscOpMessage op;
    AddressTrackVoice(op, 0);
    op.request_id = 940001;
    op.revision = OscOf(0).revision;
    op.op = VOICE_OSC_SET_PLAYBACK;
    op.playback = 2;
    ASSERT_TRUE(SfzLoader::OnOscOp(op));
    EXPECT_EQ(OscOf(0).playback, 2);
    EXPECT_EQ(pool_.Count(), count);
    EXPECT_FALSE(SfzLoader::OnOscOp(op));
    VoiceEditOpMessage undo;
    AddressTrackVoice(undo, 0);
    undo.request_id = 940002;
    undo.revision = EditOf(0).revision;
    undo.op = VOICE_EDIT_REVERT;
    ASSERT_TRUE(SfzLoader::OnEditOp(undo));
    EXPECT_EQ(OscOf(0).playback, 0);
    op.request_id = 940003;
    op.revision = OscOf(0).revision;
    ASSERT_TRUE(SfzLoader::OnOscOp(op));
    EXPECT_EQ(Edit(VOICE_OP_SAVE, 0, "Held sound").error, VOICE_ERROR_NONE);
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, 0));
    ASSERT_TRUE(SfzLoader::Load(
        "0:/wavex/voices/Held sound.wxv", 0, pool_, memory_, io_.data(), io_.size()));
    EXPECT_EQ(OscOf(0).playback, 2);
}

TEST_F(SfzLoaderTest, ArpRefusesBusyMutationWithoutChangingSoundOrPerformance) {
    VoiceArpOpMessage arp;
    arp.request_id = 99801;
    arp.op = VOICE_ARP_SET;
    arp.value.enabled = 1;
    arp.revision = SfzLoader::ReadArpState(0).revision;
    const auto revision = arp.revision;
    EXPECT_FALSE(SfzLoader::OnArpOp(arp, true));
    EXPECT_FALSE(SfzLoader::ReadArpState(0).value.enabled);
    EXPECT_EQ(SfzLoader::ReadArpState(0).revision, revision);
    EXPECT_FALSE(EditOf(0).dirty);
    EXPECT_EQ(SfzLoader::ReadArpState(0).completed_request_id, arp.request_id);
    EXPECT_EQ(SfzLoader::ReadArpState(0).error, VOICE_ERROR_BUSY);
    EXPECT_FALSE(SfzLoader::OnArpOp(arp));  // a lost busy reply cannot replay the SET
    ++arp.request_id;
    EXPECT_TRUE(SfzLoader::OnArpOp(arp));
    EXPECT_TRUE(SfzLoader::ReadArpState(0).value.enabled);
}

namespace {
TEST_F(SfzLoaderTest, LinkedSoundsShareRevisionsUndoAndFuturePreparedMaps) {
    ASSERT_TRUE(Load(0));
    const auto* voices = SfzLoader::WorkingVoices();
    const auto id = SfzLoader::TrackVoiceId(0);
    const auto revision = voices->Find(id)->revision;
    ASSERT_TRUE(SfzLoader::AssignVoice(pool_, 15, id, revision));
    EXPECT_EQ(SfzLoader::LinkedTracks(0), 0x8001);
    EXPECT_EQ(pool_.Find(SampleId("/kits/a.wav"))->used_by, 0x8001);
    const auto before = EditOf(15);
    VoiceEditOpMessage edit;
    AddressTrackVoice(edit, 0);
    edit.request_id = 800001;
    AddressTrackVoice(edit, 0);
    edit.revision = EditOf(0).revision;
    edit.op = VOICE_EDIT_FILTER;
    edit.sound.cutoff_hz = 2345;
    ASSERT_TRUE(SfzLoader::OnEditOp(edit));
    EXPECT_FLOAT_EQ(SfzLoader::GetVoiceSoundFilter(15)->cutoff_hz, 2345);
    EXPECT_NE(EditOf(15).revision, before.revision);
    EXPECT_TRUE(EditOf(15).dirty);
    EXPECT_FALSE(SfzLoader::AssignVoice(pool_, 1, id, revision));
    AddressTrackVoice(edit, 15);
    edit.request_id++;
    edit.op = VOICE_EDIT_REVERT;
    edit.revision = EditOf(15).revision;
    ASSERT_TRUE(SfzLoader::OnEditOp(edit));
    EXPECT_FLOAT_EQ(SfzLoader::GetVoiceSoundFilter(0)->cutoff_hz, before.sound.cutoff_hz);
    ModSlot modulation;
    modulation.source = SRC_LFO1;
    modulation.dest = DEST_CUTOFF;
    modulation.depth = 4321;
    ASSERT_TRUE(SetModSlotOf(15, 0, modulation));
    EXPECT_EQ(SfzLoader::GetModSlots(0)[0].depth, 4321);
    EXPECT_EQ(SfzLoader::GetModSlots(15)[0].depth, 4321);
    EXPECT_TRUE(SfzLoader::TrackLoaded(0));
    EXPECT_FALSE(SfzLoader::RemoveVoice(pool_, memory_, id, voices->Find(id)->revision));
}

TEST_F(SfzLoaderTest, DuplicateIsIndependentSharesSamplesAndRetainsDirtyUnassignedSound) {
    ASSERT_TRUE(Load(0));
    const auto* voices = SfzLoader::WorkingVoices();
    const auto source = SfzLoader::TrackVoiceId(0);
    auto filter = *SfzLoader::GetVoiceSoundFilter(0);
    filter.cutoff_hz = 1111;
    ASSERT_TRUE(SfzLoader::SetVoiceSoundFilter(0, filter));
    const auto copy =
        SfzLoader::DuplicateVoice(pool_, source, voices->Find(source)->revision, "Independent");
    ASSERT_NE(copy, 0u);
    EXPECT_NE(copy, source);
    EXPECT_EQ(pool_.Count(), 2u);
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, 0));
    EXPECT_TRUE(voices->Find(source));
    ASSERT_TRUE(SfzLoader::AssignVoice(pool_, 2, copy, voices->Find(copy)->revision));
    filter.cutoff_hz = 999;
    ASSERT_TRUE(SfzLoader::SetVoiceSoundFilter(2, filter));
    EXPECT_FLOAT_EQ(voices->Find(source)->sound.filter.cutoff_hz, 1111);
    ASSERT_TRUE(SfzLoader::AssignVoice(pool_, 0, source, voices->Find(source)->revision));
    EXPECT_TRUE(EditOf(0).dirty);
    ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 0, 0));
    ASSERT_TRUE(SfzLoader::RemoveVoice(pool_, memory_, source, voices->Find(source)->revision));
    EXPECT_EQ(pool_.Count(), 2u);  // the independent copy retains both dependencies
    EXPECT_FALSE(SfzLoader::AssignVoice(pool_, 0, source, 1));
}

TEST_F(SfzLoaderTest, ProjectRestoresUnassignedAndEmptySoundsAndSharedIdentity) {
    project_stop_allowed = true;
    ASSERT_TRUE(Load(0));
    const auto* voices = SfzLoader::WorkingVoices();
    const auto old_shared = SfzLoader::TrackVoiceId(0);
    ASSERT_TRUE(SfzLoader::AssignVoice(pool_, 15, old_shared, voices->Find(old_shared)->revision));
    const auto old_unassigned = SfzLoader::DuplicateVoice(
        pool_, old_shared, voices->Find(old_shared)->revision, "Detached");
    ASSERT_NE(old_unassigned, 0u);
    const auto empty = SfzLoader::CreateVoice(pool_, "Empty kit", VoiceMode::Drum);
    ASSERT_NE(empty, 0u);
    auto filter = *SfzLoader::GetVoiceSoundFilter(0);
    filter.cutoff_hz = 2000;
    ASSERT_TRUE(SfzLoader::SetVoiceSoundFilter(0, filter));
    pool_.Find(SampleId("/kits/a.wav"))->payload.meta.gain_db_x10 = -70;
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    ASSERT_TRUE(session.Request(ProjectRequest(810001, PROJECT_SAVE_COPY, "Pool")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    {
        // Tracks name Preset slots of the folder Bank; both play the same Preset's Voice.
        const auto& saved = *session.Current();
        ASSERT_NE(saved.tracks[0].preset, WaveX::kNoPreset);
        ASSERT_NE(saved.tracks[15].preset, WaveX::kNoPreset);
    }
    // The folder Bank holds all three Voices, the detached ones included.
    ASSERT_NE(MockFatFS::Instance().GetFile("0:/wavex/projects/Pool/sounds.wxb"), nullptr);
    ASSERT_TRUE(session.Request(ProjectRequest(810002, PROJECT_NEW)));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    ASSERT_EQ(SfzLoader::WorkingVoices()->Count(), 3);  // New keeps the sounds
    EXPECT_EQ(SfzLoader::TrackPresetId(0), 0u);         // but unbinds the Tracks
    ASSERT_TRUE(session.Request(ProjectRequest(810003, PROJECT_LOAD, "Pool")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    voices = SfzLoader::WorkingVoices();
    ASSERT_EQ(voices->Count(), 3);
    const auto shared = SfzLoader::TrackVoiceId(0);
    EXPECT_EQ(SfzLoader::TrackVoiceId(15), shared);
    EXPECT_NE(shared, old_shared);
    EXPECT_FALSE(voices->Find(old_shared));
    EXPECT_FALSE(voices->Find(old_unassigned));
    EXPECT_FLOAT_EQ(SfzLoader::GetVoiceSoundFilter(15)->cutoff_hz, 2000);
    unsigned unassigned = 0;
    for (uint8_t slot = 0; slot < VoicePool::kCapacity; ++slot) {
        const auto& record = voices->At(slot);
        if (!record.id || record.id == shared)
            continue;
        ++unassigned;
        EXPECT_EQ(record.sound.mode,
                  std::strcmp(record.sound.name, "Empty kit") == 0 ? VoiceMode::Drum
                                                                   : VoiceMode::Keyboard);
        if (std::strcmp(record.sound.name, "Detached") == 0)
            EXPECT_NE(record.sound.filter.cutoff_hz, 2000);
        for (uint8_t t = 0; t < kNumTracks; ++t)
            EXPECT_NE(SfzLoader::TrackVoiceId(t), record.id);
    }
    EXPECT_EQ(unassigned, 2u);
    EXPECT_EQ(pool_.FindByPath("/kits/a.wav")->payload.meta.gain_db_x10, -70);
    EXPECT_EQ(pool_.FindByPath("/kits/a.wav")->used_by, 0x8001);
}

TEST_F(SfzLoaderTest, FullUnassignedPoolSavesBeyondSixteenTracksAndRejectsStaleReuse) {
    project_stop_allowed = true;
    uint32_t first = 0;
    for (uint8_t i = 0; i < VoicePool::kCapacity; ++i) {
        char name[24];
        std::snprintf(name, sizeof(name), "Pool %u", i);
        const auto id = SfzLoader::CreateVoice(pool_, name, VoiceMode::Keyboard);
        ASSERT_NE(id, 0u);
        if (!i)
            first = id;
    }
    EXPECT_EQ(SfzLoader::CreateVoice(pool_, "Overflow", VoiceMode::Keyboard), 0u);
    EXPECT_FALSE(Load(0));
    EXPECT_FALSE(SfzLoader::TrackLoaded(0));
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), VoicePool::kCapacity);
    ASSERT_TRUE(SfzLoader::RemoveVoice(pool_, memory_, first, 1));
    const auto replacement = SfzLoader::CreateVoice(pool_, "Replacement", VoiceMode::Drum);
    ASSERT_NE(replacement, 0u);
    EXPECT_NE(replacement, first);
    EXPECT_FALSE(SfzLoader::AssignVoice(pool_, 0, first, 1));
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    ASSERT_TRUE(session.Request(ProjectRequest(820001, PROJECT_SAVE_COPY, "Full pool")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    ASSERT_TRUE(session.Request(ProjectRequest(820002, PROJECT_NEW)));
    RunProject(session, exchange, transport);
    ASSERT_TRUE(session.Request(ProjectRequest(820003, PROJECT_LOAD, "Full pool")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), VoicePool::kCapacity);
    for (uint8_t track = 0; track < kNumTracks; ++track)
        EXPECT_FALSE(SfzLoader::TrackLoaded(track));
}

TEST_F(SfzLoaderTest, ProjectRestoresEachSoundAtItsOwnPoolSlotNumber) {
    project_stop_allowed = true;
    uint32_t ids[6]{};
    for (uint8_t i = 0; i < 6; ++i) {
        char name[24];
        std::snprintf(name, sizeof(name), "Slot %u", i + 1);
        ids[i] = SfzLoader::CreateVoice(pool_, name, VoiceMode::Keyboard);
        ASSERT_NE(ids[i], 0u);
    }
    for (uint8_t i = 1; i < 5; ++i)
        ASSERT_TRUE(SfzLoader::RemoveVoice(pool_, memory_, ids[i], 1));
    const auto* voices = SfzLoader::WorkingVoices();
    ASSERT_EQ(voices->Slot(ids[5]), 5);
    ASSERT_TRUE(SfzLoader::AssignVoice(pool_, 7, ids[5], voices->Find(ids[5])->revision));
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    ASSERT_TRUE(session.Request(ProjectRequest(830001, PROJECT_SAVE_COPY, "Sparse")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    ASSERT_NE(session.Current()->tracks[7].preset, WaveX::kNoPreset);
    // Replace the sounds with something else, then Load: slot numbers come back.
    ASSERT_TRUE(SfzLoader::RemoveVoice(pool_, memory_, ids[0], 1));
    ASSERT_NE(SfzLoader::CreateVoice(pool_, "Stranger", VoiceMode::Drum), 0u);
    auto load = ProjectRequest(830003, PROJECT_LOAD, "Sparse");
    load.flags = PROJECT_DISCARD_CHANGES;
    ASSERT_TRUE(session.Request(load));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    voices = SfzLoader::WorkingVoices();
    ASSERT_EQ(voices->Count(), 2);
    EXPECT_STREQ(voices->At(0).sound.name, "Slot 1");
    for (uint8_t slot = 1; slot < 5; ++slot)
        EXPECT_EQ(voices->At(slot).id, 0u);
    EXPECT_STREQ(voices->At(5).sound.name, "Slot 6");
    EXPECT_EQ(voices->Slot(SfzLoader::TrackVoiceId(7)), 5);
    // A later ordinary import still takes the first free slot.
    const auto later = SfzLoader::CreateVoice(pool_, "Later", VoiceMode::Drum);
    ASSERT_NE(later, 0u);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Slot(later), 1);
}

}  // namespace

// --- Preset Pool (Voice/Preset roadmap Stage 6a) -----------------------------
#include "storage/preset_session.hpp"
namespace {
using WaveX::kNoPreset;
using WaveX::PresetType;

// A Preset command naming the Preset now at `slot`, as a Preset view would.
PresetOpMessage PresetRequest(uint32_t id, uint8_t op, uint8_t slot) {
    PresetOpMessage m;
    m.request_id = id;
    m.op = op;
    m.slot = slot;
    if (const auto* live = SfzLoader::WorkingPresets(); live && op != PRESET_NEW) {
        m.id = live->At(slot).id;
        m.revision = live->At(slot).revision;
    }
    return m;
}
// The interim Assign: a new one-ref Preset from Voice slot `voice` bound to `track`.
PresetOpMessage BridgeAssign(uint32_t id, uint8_t voice, uint8_t track, bool confirm = false) {
    PresetOpMessage m;
    m.request_id = id;
    m.op = PRESET_NEW;
    m.dest = PRESET_FIRST_FREE;
    m.voice = voice;
    m.track = track;
    m.track_id = SfzLoader::TrackPresetId(track);
    m.flags = confirm ? PRESET_CONFIRM : 0;
    return m;
}
WaveX::Storage::PresetSession MakePresets(SampleMemMgr& memory, SamplePool& pool) {
    bank_stop_ok = true;
    bank_stopped_mask = 0;
    bank_published = 0;
    return WaveX::Storage::PresetSession(memory, pool, {StopBankTest, PublishBankTest});
}
VoicePool& MutableVoices() {
    return const_cast<VoicePool&>(*SfzLoader::WorkingVoices());
}
// Gives Voice `slot` `zones` in-use zones across the keyboard.
void FillZones(uint8_t slot, uint8_t zones, uint16_t sample_id = 1) {
    auto& sound = MutableVoices().At(slot).sound;
    for (uint8_t i = 0; i < zones; ++i) {
        sound.osc.zones[i].in_use = true;
        sound.osc.zones[i].sample_id = sample_id;
    }
}
}  // namespace

TEST_F(SfzLoaderTest, BridgeAssignMakesAOneRefPresetNamedAfterTheVoiceAndBindsTheTrack) {
    const auto strings = SfzLoader::CreateVoice(pool_, "Strings", VoiceMode::Keyboard);
    const auto kit = SfzLoader::CreateVoice(pool_, "Kit", VoiceMode::Drum);
    ASSERT_NE(strings, 0u);
    ASSERT_NE(kit, 0u);
    auto session = MakePresets(memory_, pool_);
    ASSERT_TRUE(session.Request(BridgeAssign(1, 0, 5)));
    const auto* presets = SfzLoader::WorkingPresets();
    EXPECT_EQ(session.Status().slot, 0);
    EXPECT_EQ(session.Status().tracks, 1u << 5);
    const auto& made = presets->At(0);
    EXPECT_STREQ(made.preset.name, "Strings");
    EXPECT_EQ(made.preset.type, PresetType::Melodic);
    ASSERT_EQ(made.preset.count, 1);
    EXPECT_EQ(made.preset.refs[0].voice, 0);
    EXPECT_EQ(made.preset.refs[0].key_lo, 0);
    EXPECT_EQ(made.preset.refs[0].key_hi, 127);
    EXPECT_EQ(made.preset.refs[0].vel_lo, 1);
    EXPECT_EQ(made.preset.refs[0].vel_hi, 127);
    EXPECT_FLOAT_EQ(made.preset.refs[0].volume, 1.0f);
    EXPECT_FLOAT_EQ(made.preset.master_volume, 1.0f);
    EXPECT_TRUE(made.preset.flags & WaveX::kPresetFlagBridge);
    EXPECT_EQ(SfzLoader::TrackPresetId(5), made.id);
    EXPECT_EQ(SfzLoader::TrackPresetSlot(5), 0);
    EXPECT_EQ(SfzLoader::TrackVoiceId(5), strings);  // the Voice editors' "Track's Voice"
    EXPECT_STREQ(SfzLoader::TrackName(5), "Strings");
    EXPECT_FALSE(SfzLoader::TrackIsKit(5));
    EXPECT_EQ(bank_stopped_mask, 0u);  // the Track was empty: nothing to stop

    // A second Voice onto the same Track asks first, then replaces the bridge
    // Preset instead of leaving it behind.
    auto kit_assign = BridgeAssign(2, 1, 5);
    EXPECT_FALSE(session.Request(kit_assign));
    EXPECT_EQ(session.Status().error, PRESET_CONFIRM_REQUIRED);
    kit_assign.request_id = 3;
    kit_assign.flags = PRESET_CONFIRM;
    kit_assign.track_id = made.id + 99;  // the view is stale
    EXPECT_FALSE(session.Request(kit_assign));
    EXPECT_EQ(session.Status().error, PRESET_STALE);
    kit_assign.request_id = 4;
    kit_assign.track_id = made.id;
    ASSERT_TRUE(session.Request(kit_assign));
    EXPECT_EQ(bank_stopped_mask, 1u << 5);
    EXPECT_EQ(presets->Count(), 1);
    EXPECT_STREQ(SfzLoader::TrackName(5), "Kit");
    EXPECT_EQ(SfzLoader::TrackVoiceId(5), kit);
    EXPECT_TRUE(SfzLoader::TrackIsKit(5));
    EXPECT_EQ(SfzLoader::PresetTypeOf(5), static_cast<uint8_t>(PRESET_TYPE_DRUM));
    EXPECT_EQ(session.Status().generation, SfzLoader::PresetGeneration());
}

TEST_F(SfzLoaderTest, RebindingTracksThroughTheBridgeNeverExhaustsThePresetPool) {
    const auto a = SfzLoader::CreateVoice(pool_, "A", VoiceMode::Keyboard);
    const auto b = SfzLoader::CreateVoice(pool_, "B", VoiceMode::Keyboard);
    const auto* voices = SfzLoader::WorkingVoices();
    for (unsigned i = 0; i < 3 * WaveX::kPresetPoolCapacity; ++i) {
        const auto id = i % 2 ? a : b;
        ASSERT_TRUE(SfzLoader::AssignVoice(pool_, i % 16, id, voices->Find(id)->revision)) << i;
    }
    EXPECT_LE(SfzLoader::WorkingPresets()->Count(), 16);
    // Quick Voices from Sample Manager take the same path.
    AddResidentWave("/kits/q.wav", 64);
    const auto sample = SampleId("/kits/q.wav");
    // (Each Quick Voice also takes a Voice Pool slot, which the pool keeps, so this
    // loop stays inside the 128 Voice slots.)
    for (unsigned i = 0; i < 100; ++i)
        ASSERT_TRUE(SfzLoader::BindSample(pool_, memory_, 3, i % 2 ? sample : 0)) << i;
    EXPECT_LE(SfzLoader::WorkingPresets()->Count(), 16);
}

TEST_F(SfzLoaderTest, ABridgeAssignIsRefusedCleanlyWhenEveryPresetSlotIsTaken) {
    ASSERT_NE(SfzLoader::CreateVoice(pool_, "Solo", VoiceMode::Keyboard), 0u);
    auto session = MakePresets(memory_, pool_);
    for (uint8_t i = 0; i < WaveX::kPresetPoolCapacity; ++i) {
        PresetOpMessage m;
        m.request_id = 100u + i;
        m.op = PRESET_NEW;
        m.dest = PRESET_FIRST_FREE;
        m.voice = PRESET_NONE;
        m.track = PRESET_NONE;
        std::snprintf(m.name, sizeof(m.name), "P%u", i);
        ASSERT_TRUE(session.Request(m)) << int(i);
    }
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), WaveX::kPresetPoolCapacity);
    EXPECT_FALSE(session.Request(BridgeAssign(500, 0, 2)));
    EXPECT_EQ(session.Status().error, PRESET_FULL);
    EXPECT_EQ(SfzLoader::TrackPresetId(2), 0u);
    EXPECT_FALSE(
        SfzLoader::AssignVoice(pool_, 2, MutableVoices().At(0).id, MutableVoices().At(0).revision));
    EXPECT_EQ(SfzLoader::TrackPresetId(2), 0u);
}

TEST_F(SfzLoaderTest, UnassignDropsTheBridgePresetButKeepsAPresetTheUserMade) {
    ASSERT_NE(SfzLoader::CreateVoice(pool_, "Pad", VoiceMode::Keyboard), 0u);
    auto session = MakePresets(memory_, pool_);
    ASSERT_TRUE(session.Request(BridgeAssign(1, 0, 1)));
    auto unassign = PresetRequest(2, PRESET_UNASSIGN, 0);
    unassign.track = 1;
    ASSERT_TRUE(session.Request(unassign));
    EXPECT_EQ(SfzLoader::TrackPresetId(1), 0u);
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 0);  // the bridge's Preset is gone
    // New from a Voice without a Track is the user's Preset: it survives.
    PresetOpMessage mine;
    mine.request_id = 3;
    mine.op = PRESET_NEW;
    mine.dest = PRESET_FIRST_FREE;
    mine.voice = 0;
    mine.track = PRESET_NONE;
    ASSERT_TRUE(session.Request(mine));
    EXPECT_STREQ(SfzLoader::WorkingPresets()->At(0).preset.name, "Pad");  // named after the Voice
    EXPECT_EQ(SfzLoader::WorkingPresets()->At(0).preset.flags, 0);
    auto assign = PresetRequest(4, PRESET_ASSIGN, 0);
    assign.track = 1;
    ASSERT_TRUE(session.Request(assign));
    EXPECT_EQ(SfzLoader::TrackVoiceId(1), MutableVoices().At(0).id);
    unassign = PresetRequest(5, PRESET_UNASSIGN, 0);
    unassign.track = 1;
    ASSERT_TRUE(session.Request(unassign));
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 1);
    // A bridge assign over a user's Preset does not delete it either.
    assign.request_id = 6;
    ASSERT_TRUE(session.Request(assign));
    ASSERT_TRUE(session.Request(BridgeAssign(7, 0, 1, true)));
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 2);
}

TEST_F(SfzLoaderTest, RemovingAPresetUnbindsEveryTrackThatPlaysItAndKeepsTheVoice) {
    const auto voice = SfzLoader::CreateVoice(pool_, "Keys", VoiceMode::Keyboard);
    auto session = MakePresets(memory_, pool_);
    PresetOpMessage made;
    made.request_id = 1;
    made.op = PRESET_NEW;
    made.dest = PRESET_FIRST_FREE;
    made.voice = 0;
    made.track = 2;
    ASSERT_TRUE(session.Request(made));
    const auto preset = SfzLoader::TrackPresetId(2);
    ASSERT_NE(preset, 0u);
    for (uint8_t track: {uint8_t{9}, uint8_t{15}}) {
        auto assign = PresetRequest(10u + track, PRESET_ASSIGN, 0);
        assign.track = track;
        ASSERT_TRUE(session.Request(assign));
    }
    // The bridge made Preset 0 for Track 2; a second NEW-bound Track keeps both alive.
    auto remove = PresetRequest(2, PRESET_REMOVE, 0);
    EXPECT_FALSE(session.Request(remove));
    EXPECT_EQ(session.Status().error, PRESET_CONFIRM_REQUIRED);
    remove.request_id = 3;
    remove.flags = PRESET_CONFIRM;
    bank_stop_ok = false;
    EXPECT_FALSE(session.Request(remove));
    EXPECT_EQ(session.Status().error, PRESET_AUDIO_BUSY);
    EXPECT_EQ(SfzLoader::TrackPresetId(9), preset);  // nothing changed
    bank_stop_ok = true;
    remove.request_id = 4;
    ASSERT_TRUE(session.Request(remove));
    EXPECT_EQ(bank_stopped_mask, (1u << 2) | (1u << 9) | (1u << 15));
    EXPECT_EQ(session.Status().tracks, (1u << 2) | (1u << 9) | (1u << 15));
    EXPECT_EQ(session.Status().slot, 0xFF);
    for (uint8_t track: {uint8_t{2}, uint8_t{9}, uint8_t{15}}) {
        EXPECT_EQ(SfzLoader::TrackPresetId(track), 0u);
        EXPECT_EQ(SfzLoader::TrackVoiceId(track), 0u);
        EXPECT_FALSE(SfzLoader::TrackLoaded(track));
    }
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 0);
    ASSERT_NE(SfzLoader::WorkingVoices()->Find(voice), nullptr);  // the Voice is untouched
    remove.request_id = 5;
    EXPECT_FALSE(session.Request(remove));
    EXPECT_EQ(session.Status().error, PRESET_EMPTY_SLOT);
}

// Stage 7a: the Voice editors address a Voice Pool slot, its boot-scoped id and the Voice's
// expected revision. They never name a Track or a Preset ref, so any Voice is editable.
class VoiceAddressTest : public SfzLoaderTest {
   protected:
    // Preset "Stack" played by Track 4: ref 0 names the Voice at slot 1 ("High"), ref 1 the
    // Voice at slot 0 ("Low"), so a mix-up between a ref index and a Voice slot cannot pass.
    // "Spare" (slot 2) belongs to no Preset.
    void SetUpStack() {
        ASSERT_NE(SfzLoader::CreateVoice(pool_, "Low", VoiceMode::Keyboard), 0u);
        ASSERT_NE(SfzLoader::CreateVoice(pool_, "High", VoiceMode::Keyboard), 0u);
        ASSERT_NE(SfzLoader::CreateVoice(pool_, "Spare", VoiceMode::Keyboard), 0u);
        auto presets = MakePresets(memory_, pool_);
        PresetOpMessage stack;
        stack.request_id = 1;
        stack.op = PRESET_NEW;
        stack.dest = PRESET_FIRST_FREE;
        stack.voice = PRESET_NONE;
        stack.track = 4;
        std::strcpy(stack.name, "Stack");
        ASSERT_TRUE(presets.Request(stack));
        const auto* live = SfzLoader::WorkingPresets();
        uint16_t moved = 0;
        for (uint8_t i = 0; i < 2; ++i) {
            WaveX::VoiceRef ref;
            ref.voice = static_cast<uint8_t>(1 - i);
            ASSERT_EQ(
                SfzLoader::SetPresetRef(pool_, live->At(0).id, live->At(0).revision, i, ref, moved),
                PRESET_OK);
        }
    }
    // Runs a Voice op to completion the way the engine does and returns its pad-map reply.
    VoiceZoneSyncMessage Drive(const VoiceOpMessage& request) {
        SfzLoader::Begin(request);
        for (int i = 0; i < 1000 && SfzLoader::Busy(); ++i) {
            if (SfzLoader::VoiceStopPending())
                SfzLoader::ConfirmVoicesStopped(pool_, memory_);
            else
                SfzLoader::Pump(pool_, memory_, io_.data(), io_.size());
        }
        SfzLoader::PumpEditorReply();
        return WaveX::Comm::last_pad_map;
    }
    VoiceOpMessage OpAt(const VoiceKey& key, uint8_t op, const char* name = "") {
        VoiceOpMessage request(++next_request_, key.slot, op, name);
        request.voice_id = key.id;
        request.revision = key.revision;
        return request;
    }
    // Every Voice editor message, addressed at `key` with `revision`, applied if the
    // address is current. Returns how many of them were applied.
    unsigned ApplyEveryEditor(const VoiceKey& key, uint32_t revision) {
        unsigned applied = 0;
        VoiceEditOpMessage edit;
        edit.request_id = ++next_request_;
        edit.voice = key.slot;
        edit.voice_id = key.id;
        edit.revision = revision;
        edit.op = VOICE_EDIT_FILTER;
        edit.sound.cutoff_hz = 4321;
        applied += SfzLoader::OnEditOp(edit);
        VoiceOscOpMessage osc;
        osc.request_id = ++next_request_;
        osc.voice = key.slot;
        osc.voice_id = key.id;
        osc.revision = revision;
        osc.op = VOICE_OSC_SET;
        osc.value.level = 0.125f;
        applied += SfzLoader::OnOscOp(osc);
        VoiceLfoOpMessage lfo;
        lfo.request_id = ++next_request_;
        lfo.voice = key.slot;
        lfo.voice_id = key.id;
        lfo.revision = revision;
        lfo.op = VOICE_LFO_SET;
        lfo.value.rate_hz = 7.0f;
        applied += SfzLoader::OnLfoOp(lfo);
        VoiceModOpMessage mod;
        mod.request_id = ++next_request_;
        mod.voice = key.slot;
        mod.voice_id = key.id;
        mod.revision = revision;
        mod.op = VOICE_MOD_SET_ENV;
        mod.envelope.attack_s = 0.75f;
        applied += SfzLoader::OnModOp(mod);
        AllocationOpMessage alloc;
        alloc.request_id = ++next_request_;
        alloc.voice = key.slot;
        alloc.voice_id = key.id;
        alloc.revision = revision;
        alloc.scope = ALLOC_SOUND;
        alloc.op = ALLOC_SET;
        alloc.policy = {
            WaveX::Allocation::PlayMode::Mono, 3, WaveX::Allocation::StealFrom::OwnFirst};
        applied += SfzLoader::OnAllocationOp(alloc);
        VoiceKeyMapOpMessage keys;
        keys.request_id = ++next_request_;
        keys.voice = key.slot;
        keys.voice_id = key.id;
        keys.revision = revision;
        keys.op = KEY_MAP_ASSIGN_RANGE;
        keys.value.sample_id = 1;
        applied += SfzLoader::OnKeyMapOp(keys);
        applied += SfzLoader::OnPadSoundOp(VoicePadSoundOpMessage(
            ++next_request_, key.slot, key.id, revision, 0, PAD_SOUND_CUTOFF, 1, 777));
        ModSlot slot;
        slot.source = SRC_LFO1;
        slot.dest = DEST_CUTOFF;
        slot.depth = 999;
        applied += SfzLoader::SetModSlot(key.slot, key.id, revision, 0, slot);
        return applied;
    }
};

TEST_F(VoiceAddressTest, EditorsAddressTheVoiceBySlotAndIdWhicheverTrackPlaysIt) {
    SetUpStack();
    const auto& voices = *SfzLoader::WorkingVoices();
    const auto cutoff = [&](uint8_t slot) { return voices.At(slot).sound.filter.cutoff_hz; };
    const float low_before = cutoff(0), high_before = cutoff(1);
    const auto low = KeyAt(0), high = KeyAt(1);

    // The Track's own Voice is the first ref's; the Voice-addressed API is Track-free.
    EXPECT_EQ(SfzLoader::TrackVoiceSlot(4), 1);
    EXPECT_EQ(SfzLoader::TrackVoiceId(4), high.id);
    uint8_t refs[WaveX::kMaxPresetRefs]{};
    ASSERT_EQ(SfzLoader::TrackRefVoices(4, refs), 2);
    EXPECT_EQ(refs[0], 1);
    EXPECT_EQ(refs[1], 0);

    // Edit "Low", which is only the Track's second layer.
    VoiceEditOpMessage edit;
    edit.request_id = 8100;
    Address(edit, low);
    edit.op = VOICE_EDIT_FILTER;
    edit.sound.cutoff_hz = 1234;
    const auto before = SfzLoader::ReadEditState(low.slot, low.id);
    ASSERT_TRUE(before.valid);
    EXPECT_EQ(before.voice, low.slot);
    EXPECT_EQ(before.voice_id, low.id);
    EXPECT_EQ(before.revision, low.revision);  // the Voice Pool record's revision
    ASSERT_TRUE(SfzLoader::OnEditOp(edit));
    EXPECT_FLOAT_EQ(cutoff(0), 1234.0f);
    EXPECT_FLOAT_EQ(cutoff(1), high_before);
    const auto after = SfzLoader::ReadEditState(low.slot, low.id);
    EXPECT_FLOAT_EQ(after.sound.cutoff_hz, 1234.0f);
    EXPECT_TRUE(after.dirty);
    EXPECT_EQ(after.completed_request_id, 8100u);
    EXPECT_EQ(after.revision, voices.At(0).revision);
    EXPECT_GT(after.revision, before.revision);
    EXPECT_FALSE(SfzLoader::ReadEditState(high.slot, high.id).dirty);  // "High" has no undo point
    EXPECT_FLOAT_EQ(SfzLoader::VoiceFilterAt(0)->cutoff_hz, 1234.0f);
    EXPECT_FLOAT_EQ(SfzLoader::VoiceFilterAt(1)->cutoff_hz, high_before);

    // Revert undoes that Voice's own sound.
    edit.request_id++;
    Address(edit, KeyAt(0));
    edit.op = VOICE_EDIT_REVERT;
    edit.sound = {};
    ASSERT_TRUE(SfzLoader::OnEditOp(edit));
    EXPECT_FLOAT_EQ(cutoff(0), low_before);

    // "High" is reached by the other editors the same way.
    VoiceOscOpMessage osc;
    osc.request_id = 8200;
    osc.op = VOICE_OSC_SET;
    Address(osc, KeyAt(1));
    osc.value.level = 0.25f;
    ASSERT_TRUE(SfzLoader::OnOscOp(osc));
    EXPECT_FLOAT_EQ(voices.At(1).sound.osc.level, 0.25f);
    EXPECT_NE(voices.At(0).sound.osc.level, 0.25f);
    const auto osc_state = SfzLoader::ReadOscState(high.slot, high.id);
    EXPECT_EQ(osc_state.voice, high.slot);
    EXPECT_EQ(osc_state.voice_id, high.id);
    EXPECT_FLOAT_EQ(osc_state.value.level, 0.25f);
    VoiceModOpMessage mod;
    mod.request_id = 8300;
    mod.index = 0;
    mod.op = VOICE_MOD_SET_ENV;
    Address(mod, KeyAt(0));
    mod.envelope.attack_s = 0.5f;
    ASSERT_TRUE(SfzLoader::OnModOp(mod));
    EXPECT_FLOAT_EQ(voices.At(0).sound.env[0].attack_s, 0.5f);
    EXPECT_NE(voices.At(1).sound.env[0].attack_s, 0.5f);
    EXPECT_FLOAT_EQ(SfzLoader::ReadModState(low.slot, low.id).envelopes[0].attack_s, 0.5f);
    VoiceLfoOpMessage lfo;
    lfo.request_id = 8400;
    lfo.index = 0;
    lfo.op = VOICE_LFO_SET;
    Address(lfo, KeyAt(0));
    lfo.value.rate_hz = 3.0f;
    ASSERT_TRUE(SfzLoader::OnLfoOp(lfo));
    EXPECT_FLOAT_EQ(voices.At(0).sound.lfo[0].rate_hz, 3.0f);
    EXPECT_NE(voices.At(1).sound.lfo[0].rate_hz, 3.0f);
    EXPECT_FLOAT_EQ(SfzLoader::ReadLfoState(low.slot, low.id).values[0].rate_hz, 3.0f);
    // Sound-scope allocation names the Voice and no Track.
    AllocationOpMessage alloc;
    alloc.request_id = 8500;
    alloc.scope = ALLOC_SOUND;
    alloc.op = ALLOC_SET;
    Address(alloc, KeyAt(0));
    alloc.policy = {WaveX::Allocation::PlayMode::Mono, 3, WaveX::Allocation::StealFrom::OwnFirst};
    ASSERT_TRUE(SfzLoader::OnAllocationOp(alloc));
    EXPECT_EQ(voices.At(0).sound.allocation.limit, 3);
    EXPECT_NE(voices.At(1).sound.allocation.limit, 3);
    const auto policy = SfzLoader::ReadAllocationState(ALLOC_SOUND, 0, low.slot, low.id);
    EXPECT_EQ(policy.voice, low.slot);
    EXPECT_EQ(policy.voice_id, low.id);
    EXPECT_EQ(policy.sound.limit, 3);
    // The Track readback describes the Track's first Voice.
    SfzLoader::OnTrackStateRequest({8600, 4});
    SfzLoader::PumpEditorReply();
    EXPECT_EQ(WaveX::Comm::last_track_state.loaded, 1);
    EXPECT_STREQ(WaveX::Comm::last_track_state.name, "High");
}

TEST_F(VoiceAddressTest, KeyMapPadSoundAndVoiceOpsAddressTheVoiceToo) {
    ASSERT_TRUE(Load(0));
    const auto sample = SampleId("/kits/a.wav");
    ASSERT_NE(sample, 0u);
    const auto keyed = KeyAt(SfzLoader::TrackVoiceSlot(0));
    VoiceKeyMapOpMessage get;
    get.request_id = ++next_request_;
    Address(get, keyed);
    SfzLoader::OnKeyMapOp(get);
    SfzLoader::PumpEditorReply();
    EXPECT_EQ(WaveX::Comm::last_key_map.voice, keyed.slot);
    EXPECT_EQ(WaveX::Comm::last_key_map.voice_id, keyed.id);
    EXPECT_EQ(WaveX::Comm::last_key_map.revision, keyed.revision);
    EXPECT_EQ(WaveX::Comm::last_key_map.loaded, 1);

    // A kit Voice that no Preset references: pads, pad sound, tags and name all work.
    const auto kit_id = SfzLoader::CreateVoice(pool_, "Loose kit", VoiceMode::Drum);
    ASSERT_NE(kit_id, 0u);
    auto kit = KeyOfId(kit_id);
    ASSERT_EQ(SfzLoader::VoiceTracks(kit.slot), 0u);
    auto pad = OpAt(kit, VOICE_OP_SET_PAD_SAMPLE);
    pad.pad_index = 3;
    pad.pad_sample_id = sample;
    auto reply = Drive(pad);
    EXPECT_EQ(reply.error, VOICE_ERROR_NONE);
    EXPECT_EQ(reply.voice, kit.slot);
    EXPECT_EQ(reply.voice_id, kit.id);
    EXPECT_EQ(reply.pads[3].sample_id, sample);
    kit = KeyOfId(kit_id);
    EXPECT_GT(kit.revision, pad.revision);
    EXPECT_EQ(reply.revision, kit.revision);
    ASSERT_TRUE(SfzLoader::OnPadSoundOp(VoicePadSoundOpMessage(
        ++next_request_, kit.slot, kit.id, kit.revision, 3, PAD_SOUND_CUTOFF, sample, 900)));
    SfzLoader::PumpEditorReply();
    EXPECT_EQ(WaveX::Comm::last_pad_sound.voice, kit.slot);
    EXPECT_EQ(WaveX::Comm::last_pad_sound.voice_id, kit.id);
    EXPECT_EQ(WaveX::Comm::last_pad_sound.cutoff_hz, 900);
    EXPECT_EQ(WaveX::Comm::last_pad_sound.own, 1);
    EXPECT_GT(WaveX::Comm::last_pad_sound.revision, kit.revision);
    kit = KeyOfId(kit_id);
    auto tags = OpAt(kit, VOICE_OP_SET_TAGS);
    tags.tags = 0x5A;
    reply = Drive(tags);
    EXPECT_EQ(reply.error, VOICE_ERROR_NONE);
    EXPECT_EQ(reply.tags, 0x5A);
    kit = KeyOfId(kit_id);
    reply = Drive(OpAt(kit, VOICE_OP_SET_NAME, "Renamed kit"));
    EXPECT_EQ(reply.error, VOICE_ERROR_NONE);
    EXPECT_STREQ(SfzLoader::WorkingVoices()->Find(kit_id)->sound.name, "Renamed kit");
    kit = KeyOfId(kit_id);
    reply = Drive(OpAt(kit, VOICE_OP_GET_PAD_MAP));
    EXPECT_EQ(reply.voice_id, kit.id);
    EXPECT_EQ(reply.revision, kit.revision);
    EXPECT_EQ(reply.mode, 1);
    EXPECT_EQ(reply.pads[3].sample_id, sample);
    // Save names the Voice as well.
    reply = Drive(OpAt(kit, VOICE_OP_SAVE, "Loose saved"));
    EXPECT_EQ(reply.error, VOICE_ERROR_NONE);
    EXPECT_NE(MockFatFS::Instance().GetFile("0:/wavex/voices/Loose saved.wxv"), nullptr);
}

TEST_F(VoiceAddressTest, AStaleVoiceIdIsRefusedAndTheVoiceNowInTheSlotIsUntouched) {
    ASSERT_NE(SfzLoader::CreateVoice(pool_, "Old", VoiceMode::Keyboard), 0u);
    const auto old_key = KeyAt(0);
    ASSERT_TRUE(SfzLoader::RemoveVoice(pool_, memory_, old_key.id, old_key.revision));
    ASSERT_NE(SfzLoader::CreateVoice(pool_, "Fresh", VoiceMode::Drum), 0u);  // reuses slot 0
    const auto fresh = KeyAt(0);
    ASSERT_NE(fresh.id, old_key.id);
    ASSERT_STREQ(SfzLoader::WorkingVoices()->At(0).sound.name, "Fresh");

    // Reads for the old id answer "no such Voice" with the placeholder revision.
    EXPECT_FALSE(SfzLoader::ReadEditState(old_key.slot, old_key.id).valid);
    EXPECT_EQ(SfzLoader::ReadEditState(old_key.slot, old_key.id).revision, 1u);
    EXPECT_FALSE(SfzLoader::ReadOscState(old_key.slot, old_key.id).valid);
    EXPECT_EQ(SfzLoader::ReadOscState(old_key.slot, old_key.id).revision, 1u);
    EXPECT_FALSE(SfzLoader::ReadLfoState(old_key.slot, old_key.id).valid);
    EXPECT_EQ(SfzLoader::ReadLfoState(old_key.slot, old_key.id).revision, 1u);
    EXPECT_FALSE(SfzLoader::ReadModState(old_key.slot, old_key.id).valid);
    EXPECT_EQ(SfzLoader::ReadModState(old_key.slot, old_key.id).revision, 1u);
    const auto alloc = SfzLoader::ReadAllocationState(ALLOC_SOUND, 0, old_key.slot, old_key.id);
    EXPECT_FALSE(alloc.valid);
    EXPECT_EQ(alloc.revision, 1u);
    EXPECT_EQ(alloc.voice_id, old_key.id);  // the reply still echoes what was asked
    SampleEditBinding binding;
    EXPECT_FALSE(SfzLoader::ReadSampleEditBinding(old_key.slot, old_key.id, 0, binding));

    // No editor applies it - not with the old revision and not with the fresh one either.
    EXPECT_EQ(ApplyEveryEditor(old_key, old_key.revision), 0u);
    EXPECT_EQ(ApplyEveryEditor(old_key, fresh.revision), 0u);
    // Nor an id that was never issued, nor a slot past the Pool.
    EXPECT_EQ(ApplyEveryEditor({old_key.slot, fresh.id + 1000, fresh.revision}, fresh.revision),
              0u);
    EXPECT_EQ(
        ApplyEveryEditor({WaveX::kVoicePoolCapacity, fresh.id, fresh.revision}, fresh.revision),
        0u);
    EXPECT_EQ(ApplyEveryEditor({old_key.slot, 0, fresh.revision}, fresh.revision), 0u);

    // The Voice ops: refused with the stale error, nothing saved, renamed or tagged.
    for (const uint8_t op: {VOICE_OP_SET_TAGS,
                            VOICE_OP_SET_NAME,
                            VOICE_OP_SAVE,
                            VOICE_OP_SET_PAD_SAMPLE,
                            VOICE_OP_SET_MAP_MODE}) {
        auto request = OpAt({old_key.slot, old_key.id, fresh.revision}, op, "Stale");
        request.tags = 3;
        request.pad_sample_id = 0;
        request.reserved = op == VOICE_OP_SET_MAP_MODE ? 1 : 0;
        const auto reply = Drive(request);
        EXPECT_EQ(reply.completed_request_id, request.request_id) << int(op);
        EXPECT_EQ(reply.error, VOICE_ERROR_BAD_FILE) << int(op);
        EXPECT_EQ(reply.voice_id, old_key.id) << int(op);
    }
    const auto read = Drive(OpAt({old_key.slot, old_key.id, 0}, VOICE_OP_GET_PAD_MAP));
    EXPECT_EQ(read.loaded, 0);
    EXPECT_EQ(read.revision, 1u);
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/voices/Stale.wxv"), nullptr);

    // The Voice that took the slot over saw none of it.
    const auto& now = SfzLoader::WorkingVoices()->At(0);
    EXPECT_EQ(now.id, fresh.id);
    EXPECT_EQ(now.revision, fresh.revision);
    EXPECT_STREQ(now.sound.name, "Fresh");
    EXPECT_EQ(now.sound.tags, 0);
    EXPECT_NE(now.sound.filter.cutoff_hz, 4321.0f);
    EXPECT_NE(now.sound.osc.level, 0.125f);
    EXPECT_NE(now.sound.lfo[0].rate_hz, 7.0f);
    EXPECT_NE(now.sound.env[0].attack_s, 0.75f);
    EXPECT_NE(now.sound.allocation.limit, 3);
    EXPECT_NE(now.sound.mod_slots[0].depth, 999);
    EXPECT_EQ(now.sound.mode, VoiceMode::Drum);
}

TEST_F(VoiceAddressTest, AWrongRevisionIsRefusedForEveryEditor) {
    SetUpStack();
    const auto spare = KeyAt(2);
    for (const uint32_t wrong: {uint32_t{0}, spare.revision + 1, spare.revision + 100}) {
        EXPECT_EQ(ApplyEveryEditor(spare, wrong), 0u) << wrong;
        EXPECT_EQ(KeyAt(2).revision, spare.revision) << wrong;
    }
    // A stale revision is also refused for a Voice that Tracks play.
    const auto low = KeyAt(0);
    EXPECT_EQ(ApplyEveryEditor(low, low.revision + 1), 0u);
    EXPECT_EQ(KeyAt(0).revision, low.revision);
    auto tags = OpAt({low.slot, low.id, low.revision + 1}, VOICE_OP_SET_TAGS);
    tags.tags = 9;
    EXPECT_EQ(Drive(tags).error, VOICE_ERROR_BAD_FILE);
    EXPECT_EQ(KeyAt(0).revision, low.revision);
    // The current revision applies every one of them.
    EXPECT_GE(ApplyEveryEditor(spare, spare.revision), 1u);  // the first edit moves the revision
    EXPECT_GT(KeyAt(2).revision, spare.revision);
}

TEST_F(VoiceAddressTest, AnUnassignedVoiceIsEditableAndRepublishesNothingToAnyTrack) {
    SetUpStack();
    ASSERT_TRUE(Load(1));  // a Track playing a Voice of its own, as a bystander
    SfzLoader::SetLoadedSampleResolver({nullptr, [](const void*, uint16_t) {
                                            static const int16_t pcm[64]{};
                                            SampleRef ref;
                                            ref.data = pcm;
                                            ref.frames = 64;
                                            ref.sample_rate_hz = 48000;
                                            return ref;
                                        }});
    const auto spare = KeyAt(2);
    ASSERT_EQ(SfzLoader::VoiceTracks(spare.slot), 0u);
    for (uint8_t track = 0; track < 16; ++track)
        EXPECT_EQ(SfzLoader::VoiceLayers(spare.slot, track), 0u);

    // Prepared maps and the callback-side mod tables of every Track before the edit.
    SequencerVoiceMap before_map, after_map;
    SfzLoader::PrepareSequencerVoices(before_map);
    int16_t depths[16];
    for (uint8_t track = 0; track < 16; ++track)
        depths[track] = SfzLoader::GetModSlots(track)[0].depth;

    VoiceEditOpMessage edit;
    edit.request_id = 9300;
    Address(edit, spare);
    edit.op = VOICE_EDIT_FILTER;
    edit.sound.cutoff_hz = 2222;
    edit.sound.resonance = 0.4f;
    ASSERT_TRUE(SfzLoader::OnEditOp(edit));
    const auto after = SfzLoader::ReadEditState(spare.slot, spare.id);
    EXPECT_TRUE(after.valid);
    EXPECT_FLOAT_EQ(after.sound.cutoff_hz, 2222.0f);
    EXPECT_GT(after.revision, spare.revision);
    EXPECT_EQ(after.revision, SfzLoader::WorkingVoices()->At(spare.slot).revision);

    VoiceModOpMessage mod;
    mod.request_id = 9301;
    mod.op = VOICE_MOD_SET_ENV;
    Address(mod, KeyAt(spare.slot));
    mod.envelope.attack_s = 0.5f;
    ASSERT_TRUE(SfzLoader::OnModOp(mod));
    VoiceOscOpMessage osc;
    osc.request_id = 9302;
    osc.op = VOICE_OSC_SET;
    Address(osc, KeyAt(spare.slot));
    osc.value.level = 0.5f;
    ASSERT_TRUE(SfzLoader::OnOscOp(osc));
    AllocationOpMessage alloc;
    alloc.request_id = 9303;
    alloc.scope = ALLOC_SOUND;
    alloc.op = ALLOC_SET;
    Address(alloc, KeyAt(spare.slot));
    alloc.policy = {WaveX::Allocation::PlayMode::Mono, 2, WaveX::Allocation::StealFrom::OwnFirst};
    ASSERT_TRUE(SfzLoader::OnAllocationOp(alloc));
    ModSlot slot;
    slot.source = SRC_LFO1;
    slot.dest = DEST_CUTOFF;
    slot.depth = 4321;
    ASSERT_TRUE(SfzLoader::SetModSlot(spare.slot, spare.id, KeyAt(spare.slot).revision, 0, slot));
    EXPECT_EQ(SfzLoader::WorkingVoices()->At(spare.slot).sound.mod_slots[0].depth, 4321);
    auto tags = OpAt(KeyAt(spare.slot), VOICE_OP_SET_TAGS);
    tags.tags = 0x11;
    EXPECT_EQ(Drive(tags).error, VOICE_ERROR_NONE);
    EXPECT_EQ(SfzLoader::WorkingVoices()->At(spare.slot).sound.tags, 0x11);

    // No Track's mod table or prepared map moved.
    EXPECT_EQ(SfzLoader::VoiceTracks(spare.slot), 0u);
    SfzLoader::PrepareSequencerVoices(after_map);
    for (uint8_t track = 0; track < 16; ++track) {
        const auto& was = before_map.tracks[track];
        const auto& now = after_map.tracks[track];
        ASSERT_EQ(now.count, was.count) << int(track);
        for (uint8_t i = 0; i < now.count; ++i) {
            EXPECT_EQ(now.zones[i].filter_cutoff_hz, was.zones[i].filter_cutoff_hz);
            EXPECT_EQ(now.zones[i].filter_resonance, was.zones[i].filter_resonance);
        }
        EXPECT_EQ(SfzLoader::GetModSlots(track)[0].depth, depths[track]) << int(track);
        for (uint8_t layer = 0; layer < WaveX::kMaxPresetRefs; ++layer)
            EXPECT_NE(SfzLoader::GetModSlots(track, layer)[0].depth, 4321) << int(track);
    }
    // It is still the same, unreferenced Voice.
    EXPECT_STREQ(SfzLoader::WorkingVoices()->At(spare.slot).sound.name, "Spare");

    // Control: the same edit on the Voice Track 1 plays does reach Track 1's prepared map.
    const auto played = KeyAt(SfzLoader::TrackVoiceSlot(1));
    ASSERT_EQ(SfzLoader::VoiceTracks(played.slot), 1u << 1);
    ASSERT_GT(after_map.tracks[1].count, 0);
    VoiceEditOpMessage live;
    live.request_id = 9304;
    Address(live, played);
    live.op = VOICE_EDIT_FILTER;
    live.sound.cutoff_hz = 1111;
    live.sound.resonance = 0.4f;
    ASSERT_TRUE(SfzLoader::OnEditOp(live));
    SequencerVoiceMap control_map;
    SfzLoader::PrepareSequencerVoices(control_map);
    EXPECT_FLOAT_EQ(control_map.tracks[1].zones[0].filter_resonance, 0.4f);
    EXPECT_NE(before_map.tracks[1].zones[0].filter_resonance, 0.4f);
}

TEST_F(VoiceAddressTest, EditingAVoicePlayedByTwoTracksAndTwoLayersStillFansOut) {
    SetUpStack();  // Track 4: ref 0 = "High" (slot 1), ref 1 = "Low" (slot 0)
    auto presets = MakePresets(memory_, pool_);
    // Track 9 plays the same Preset.
    auto assign = PresetRequest(10, PRESET_ASSIGN, 0);
    assign.track = 9;
    ASSERT_TRUE(presets.Request(assign));
    // Track 6 has its own Preset naming "Low" in both of its refs.
    PresetOpMessage twin;
    twin.request_id = 11;
    twin.op = PRESET_NEW;
    twin.dest = PRESET_FIRST_FREE;
    twin.voice = PRESET_NONE;
    twin.track = 6;
    std::strcpy(twin.name, "Twin");
    ASSERT_TRUE(presets.Request(twin));
    const auto* live = SfzLoader::WorkingPresets();
    uint16_t moved = 0;
    for (uint8_t i = 0; i < 2; ++i) {
        WaveX::VoiceRef ref;
        ref.voice = 0;
        ASSERT_EQ(
            SfzLoader::SetPresetRef(pool_, live->At(1).id, live->At(1).revision, i, ref, moved),
            PRESET_OK);
    }
    EXPECT_EQ(SfzLoader::VoiceTracks(0), (1u << 4) | (1u << 9) | (1u << 6));
    EXPECT_EQ(SfzLoader::VoiceTracks(1), (1u << 4) | (1u << 9));
    EXPECT_EQ(SfzLoader::VoiceTracks(2), 0u);
    EXPECT_EQ(SfzLoader::VoiceLayers(0, 4), 0b10);
    EXPECT_EQ(SfzLoader::VoiceLayers(0, 9), 0b10);
    EXPECT_EQ(SfzLoader::VoiceLayers(0, 6), 0b11);  // both of Track 6's layers
    EXPECT_EQ(SfzLoader::VoiceLayers(1, 4), 0b01);
    EXPECT_EQ(SfzLoader::VoiceLayers(1, 9), 0b01);
    EXPECT_EQ(SfzLoader::VoiceLayers(1, 6), 0);
    EXPECT_EQ(SfzLoader::VoiceLayers(0, 5), 0);
    EXPECT_EQ(SfzLoader::LinkedTracks(4), (1u << 4) | (1u << 9));  // the first Voice, "High"
    EXPECT_EQ(SfzLoader::LinkedLayers(4, 9), 0b01);

    // Every (Track, layer) that names "Low" sees the edit: a mod-slot edit republishes them all.
    ModSlot slot;
    slot.source = SRC_LFO1;
    slot.dest = DEST_CUTOFF;
    slot.depth = 1500;
    ASSERT_TRUE(SfzLoader::SetModSlot(0, KeyAt(0).id, KeyAt(0).revision, 0, slot));
    for (const auto [track, layer]: {std::pair<uint8_t, uint8_t>{4, 1}, {9, 1}, {6, 0}, {6, 1}})
        EXPECT_EQ(SfzLoader::GetModSlots(track, layer)[0].depth, 1500)
            << int(track) << "/" << int(layer);
    // ...and none of the layers that name another Voice.
    EXPECT_NE(SfzLoader::GetModSlots(4, 0)[0].depth, 1500);
    EXPECT_NE(SfzLoader::GetModSlots(9, 0)[0].depth, 1500);
    EXPECT_NE(SfzLoader::GetModSlots(5, 0)[0].depth, 1500);
}

TEST_F(VoiceAddressTest, TheTrackAllocationOverrideStaysTrackAddressedWithItsOwnRevision) {
    ASSERT_TRUE(Load(3));
    const auto voice = KeyAt(SfzLoader::TrackVoiceSlot(3));
    const auto before = SfzLoader::ReadAllocationState(ALLOC_TRACK, 3, 0, 0);
    ASSERT_TRUE(before.valid);
    EXPECT_EQ(before.track, 3);
    EXPECT_EQ(before.voice, 0);
    EXPECT_EQ(before.voice_id, 0u);
    EXPECT_TRUE(before.inherited);
    AllocationOpMessage op;
    op.request_id = 9400;
    op.track = 3;
    op.scope = ALLOC_TRACK;
    op.op = ALLOC_SET;
    op.revision = before.revision;
    op.policy = {WaveX::Allocation::PlayMode::Mono, 4, WaveX::Allocation::StealFrom::OwnFirst};
    ASSERT_TRUE(SfzLoader::OnAllocationOp(op));
    const auto after = SfzLoader::ReadAllocationState(ALLOC_TRACK, 3, 0, 0);
    EXPECT_FALSE(after.inherited);
    EXPECT_EQ(after.track_policy.limit, 4);
    EXPECT_NE(after.revision, before.revision);
    // The Voice's revision is not the Track override's: the Voice did not move.
    EXPECT_EQ(KeyAt(voice.slot).revision, voice.revision);
    // A wrong Track-override revision is refused, and a Voice address on the Track scope is
    // not a valid message at all.
    op.request_id++;
    op.revision = after.revision + 7;
    EXPECT_FALSE(SfzLoader::OnAllocationOp(op));
    op.request_id++;
    op.revision = after.revision;
    op.voice = voice.slot;
    op.voice_id = voice.id;
    EXPECT_FALSE(IsValidAllocationOp(op));
    EXPECT_FALSE(SfzLoader::OnAllocationOp(op));
}

TEST_F(VoiceAddressTest, NewNamesTheNewVoiceInItsReplyAndFailureNamesNone) {
    const auto reply = Edit(VOICE_OP_NEW, 5, "Fresh kit");
    ASSERT_EQ(reply.error, VOICE_ERROR_NONE);
    const uint8_t slot = SfzLoader::TrackVoiceSlot(5);
    ASSERT_LT(slot, WaveX::kVoicePoolCapacity);
    EXPECT_EQ(reply.voice, slot);  // the new Voice's slot, not the Track
    EXPECT_NE(reply.voice, 5);
    EXPECT_EQ(reply.voice_id, SfzLoader::TrackVoiceId(5));
    EXPECT_NE(reply.voice_id, 0u);
    EXPECT_EQ(reply.revision, SfzLoader::WorkingVoices()->At(slot).revision);
    EXPECT_STREQ(reply.name, "Fresh kit");
    // A replayed request id answers with the same Voice and creates no second one.
    const auto count = SfzLoader::WorkingVoices()->Count();
    VoiceOpMessage replay(next_request_, 5, VOICE_OP_NEW, "Fresh kit");
    const auto again = Drive(replay);
    EXPECT_EQ(again.voice, reply.voice);
    EXPECT_EQ(again.voice_id, reply.voice_id);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), count);
    // A New that cannot make a Voice (the Pool is full) names no Voice.
    for (unsigned i = SfzLoader::WorkingVoices()->Count(); i < VoicePool::kCapacity; ++i)
        ASSERT_NE(SfzLoader::CreateVoice(pool_, "Fill", VoiceMode::Keyboard), 0u);
    const auto full = Edit(VOICE_OP_NEW, 6, "One too many");
    EXPECT_NE(full.error, VOICE_ERROR_NONE);
    EXPECT_EQ(full.voice, 0xFF);
    EXPECT_EQ(full.voice_id, 0u);
}

TEST_F(VoiceAddressTest, SampleEditBindingsAreAddressedByVoiceSlotAndId) {
    ASSERT_TRUE(Load(0));
    const auto key = KeyAt(SfzLoader::TrackVoiceSlot(0));
    SampleEditBinding binding;
    ASSERT_TRUE(SfzLoader::ReadSampleEditBinding(key.slot, key.id, 0, binding));
    EXPECT_EQ(binding.revision, key.revision);
    EXPECT_NE(binding.zone.sample_id, 0u);
    EXPECT_FALSE(SfzLoader::ReadSampleEditBinding(key.slot, key.id + 1, 0, binding));
    EXPECT_FALSE(SfzLoader::ReadSampleEditBinding(key.slot, 0, 0, binding));
    EXPECT_FALSE(SfzLoader::ReadSampleEditBinding(WaveX::kVoicePoolCapacity, key.id, 0, binding));
    // A replacement for a stale id changes nothing, even with a fresh binding in hand.
    ASSERT_TRUE(SfzLoader::ReadSampleEditBinding(key.slot, key.id, 0, binding));
    const Zone original = binding.zone;
    Zone other = original;
    other.sample_id = SampleId("/kits/b.wav");
    EXPECT_FALSE(
        SfzLoader::ReplaceSampleEditBinding(pool_, key.slot, key.id + 1, 0, binding, other, true));
    SampleEditBinding unchanged;
    ASSERT_TRUE(SfzLoader::ReadSampleEditBinding(key.slot, key.id, 0, unchanged));
    EXPECT_EQ(unchanged.zone.sample_id, original.sample_id);
    EXPECT_EQ(unchanged.revision, binding.revision);
}

TEST_F(SfzLoaderTest, RemovingAVoiceClearsItsRefsFromEveryPresetOnConfirmation) {
    ASSERT_NE(SfzLoader::CreateVoice(pool_, "Low", VoiceMode::Keyboard), 0u);
    ASSERT_NE(SfzLoader::CreateVoice(pool_, "High", VoiceMode::Keyboard), 0u);
    auto presets = MakePresets(memory_, pool_);
    // Preset 0: Low then High, played by Track 4. Preset 1: Low only, Track 6.
    PresetOpMessage stack;
    stack.request_id = 1;
    stack.op = PRESET_NEW;
    stack.dest = PRESET_FIRST_FREE;
    stack.voice = PRESET_NONE;
    stack.track = 4;
    std::strcpy(stack.name, "Stack");
    ASSERT_TRUE(presets.Request(stack));
    PresetOpMessage low_only = stack;
    low_only.request_id = 2;
    low_only.voice = 0;
    low_only.track = 6;
    low_only.name[0] = 0;
    ASSERT_TRUE(presets.Request(low_only));
    const auto* live = SfzLoader::WorkingPresets();
    uint16_t moved = 0;
    for (uint8_t voice: {uint8_t{0}, uint8_t{1}})
        ASSERT_EQ(SfzLoader::SetPresetRef(
                      pool_,
                      live->At(0).id,
                      live->At(0).revision,
                      voice,
                      [&] {
                          WaveX::VoiceRef ref;
                          ref.voice = voice;
                          return ref;
                      }(),
                      moved),
                  PRESET_OK);
    ASSERT_EQ(live->At(0).preset.count, 2);
    const auto low = MutableVoices().At(0).id;
    const auto high = MutableVoices().At(1).id;
    const auto revision = live->At(1).revision;
    auto pool_session = MakePool(memory_, pool_);
    auto remove = PoolRequest(10, POOL_REMOVE, 0);
    EXPECT_FALSE(pool_session.Request(remove));  // the UI asks first
    EXPECT_EQ(pool_session.Status().error, POOL_CONFIRM_REQUIRED);
    EXPECT_EQ(live->At(0).preset.count, 2);
    remove.request_id = 11;
    remove.flags = POOL_CONFIRM;
    ASSERT_TRUE(pool_session.Request(remove));
    EXPECT_EQ(pool_session.Status().tracks, (1u << 4) | (1u << 6));
    EXPECT_EQ(bank_stopped_mask, (1u << 4) | (1u << 6));
    // The stack keeps its other ref (now first); the single-ref Preset is emptied.
    ASSERT_EQ(live->At(0).preset.count, 1);
    EXPECT_EQ(live->At(0).preset.refs[0].voice, 1);
    EXPECT_EQ(live->At(1).preset.count, 0);
    EXPECT_NE(live->At(1).revision, revision);
    EXPECT_EQ(SfzLoader::TrackVoiceId(4), high);  // Track 4 still sounds the other Voice
    EXPECT_EQ(SfzLoader::TrackVoiceId(6), 0u);
    EXPECT_NE(SfzLoader::TrackPresetId(6), 0u);  // ... and keeps its (now empty) Preset
    EXPECT_EQ(SfzLoader::WorkingVoices()->Find(low), nullptr);
    EXPECT_EQ(SfzLoader::VoiceUsers(high), 1u << 4);
}

TEST_F(SfzLoaderTest, PresetEditsCoverRefsGlobalsAndTypeAndReplyWithTheWholePreset) {
    ASSERT_NE(SfzLoader::CreateVoice(pool_, "One", VoiceMode::Keyboard), 0u);
    ASSERT_NE(SfzLoader::CreateVoice(pool_, "Two", VoiceMode::Drum), 0u);
    auto session = MakePresets(memory_, pool_);
    PresetOpMessage made;
    made.request_id = 1;
    made.op = PRESET_NEW;
    made.dest = 7;
    made.voice = PRESET_NONE;
    made.track = 3;
    made.type = PRESET_TYPE_DRUM;
    std::strcpy(made.name, "Edited");
    ASSERT_TRUE(session.Request(made));
    const auto* live = SfzLoader::WorkingPresets();
    ASSERT_EQ(session.Status().slot, 7);
    EXPECT_EQ(live->At(7).preset.type, PresetType::Drum);
    EXPECT_FALSE(live->At(7).preset.flags & WaveX::kPresetFlagBridge);
    const auto edit = [&](uint8_t op) {
        PresetEditOpMessage m;
        m.request_id = 50u + op;
        m.op = op;
        m.slot = 7;
        m.id = live->At(7).id;
        m.revision = live->At(7).revision;
        return m;
    };
    auto set = edit(PRESET_EDIT_SET_REF);
    set.ref.voice = 1;
    set.ref.key_lo = 36;
    set.ref.key_hi = 51;
    set.ref.volume = 0.5f;
    set.ref.coarse_tune = -3;
    EXPECT_TRUE(session.Edit(set));
    EXPECT_EQ(session.EditSync().error, PRESET_OK);
    EXPECT_EQ(session.EditSync().request_id, set.request_id);
    EXPECT_EQ(session.EditSync().count, 1);
    EXPECT_STREQ(session.EditSync().name, "Edited");
    EXPECT_EQ(session.EditSync().type, PRESET_TYPE_DRUM);
    EXPECT_EQ(session.EditSync().refs[0].key_lo, 36);
    EXPECT_EQ(session.EditSync().refs[0].coarse_tune, -3);
    EXPECT_EQ(session.EditSync().revision, live->At(7).revision);
    EXPECT_TRUE(session.EditReplyPending());
    EXPECT_GT(bank_published, 0u);  // Track 3 plays it: prepared keys are republished
    // Append row 1; a gap, an empty Voice slot and a stale revision are refused.
    set = edit(PRESET_EDIT_SET_REF);
    set.index = 1;
    set.ref.voice = 0;
    EXPECT_TRUE(session.Edit(set));
    EXPECT_EQ(session.EditSync().count, 2);
    set = edit(PRESET_EDIT_SET_REF);
    set.index = 4;
    set.ref.voice = 0;
    EXPECT_FALSE(session.Edit(set));
    EXPECT_EQ(session.EditSync().error, PRESET_BAD_REF);
    set = edit(PRESET_EDIT_SET_REF);
    set.ref.voice = 90;  // nothing there
    EXPECT_FALSE(session.Edit(set));
    EXPECT_EQ(session.EditSync().error, PRESET_BAD_REF);
    set = edit(PRESET_EDIT_SET_REF);
    set.ref.voice = 0;
    --set.revision;
    EXPECT_FALSE(session.Edit(set));
    EXPECT_EQ(session.EditSync().error, PRESET_STALE);
    EXPECT_EQ(session.EditSync().count, 2);  // the reply is the unchanged Preset
    // Globals and type.
    auto globals = edit(PRESET_EDIT_SET_GLOBALS);
    globals.master_volume = 0.75f;
    globals.transpose = 5;
    globals.effect_send = 0.5f;
    EXPECT_TRUE(session.Edit(globals));
    EXPECT_FLOAT_EQ(live->At(7).preset.master_volume, 0.75f);
    EXPECT_EQ(live->At(7).preset.transpose, 5);
    EXPECT_FLOAT_EQ(session.EditSync().effect_send, 0.5f);
    auto type = edit(PRESET_EDIT_SET_TYPE);
    type.type = PRESET_TYPE_MELODIC;
    EXPECT_TRUE(session.Edit(type));
    EXPECT_EQ(session.EditSync().type, PRESET_TYPE_MELODIC);
    EXPECT_FALSE(SfzLoader::TrackIsKit(3));
    // Removing a row closes the stack; GET reads without a revision.
    auto remove = edit(PRESET_EDIT_REMOVE_REF);
    EXPECT_TRUE(session.Edit(remove));
    EXPECT_EQ(session.EditSync().count, 1);
    EXPECT_EQ(session.EditSync().refs[0].voice, 0);
    PresetEditOpMessage get;
    get.request_id = 90;
    get.op = PRESET_EDIT_GET;
    get.slot = 7;
    EXPECT_TRUE(session.Edit(get));
    EXPECT_EQ(session.EditSync().id, live->At(7).id);
    get.slot = 8;
    EXPECT_FALSE(session.Edit(get));
    EXPECT_EQ(session.EditSync().error, PRESET_EMPTY_SLOT);
    // Busy owners answer instead of dropping.
    EXPECT_FALSE(session.Edit(edit(PRESET_EDIT_SET_TYPE), true));
    EXPECT_EQ(session.EditSync().error, PRESET_BUSY);
    // Any edit hands the Preset to the user: the bridge no longer owns it.
    EXPECT_FALSE(live->At(7).preset.flags & WaveX::kPresetFlagBridge);
}

TEST_F(SfzLoaderTest, ThePresetPageListsSlotsTypesRefsAndTheTracksPlayingThem) {
    ASSERT_NE(SfzLoader::CreateVoice(pool_, "Page Voice", VoiceMode::Drum), 0u);
    auto session = MakePresets(memory_, pool_);
    ASSERT_TRUE(session.Request(BridgeAssign(1, 0, 3)));
    PresetPageMessage page;
    WaveX::Storage::PresetSession::Page(7, 0, page);
    EXPECT_TRUE(IsValidPresetPage(page));
    EXPECT_EQ(page.request_id, 7u);
    EXPECT_EQ(page.count, 1);
    EXPECT_EQ(page.generation, SfzLoader::PresetGeneration());
    EXPECT_EQ(page.entries[0].id, SfzLoader::WorkingPresets()->At(0).id);
    EXPECT_EQ(page.entries[0].tracks, 1u << 3);
    EXPECT_EQ(page.entries[0].type, PRESET_TYPE_DRUM);
    EXPECT_EQ(page.entries[0].refs, 1);
    EXPECT_STREQ(page.entries[0].name, "Page Voice");
    EXPECT_EQ(page.entries[1].id, 0u);
    WaveX::Storage::PresetSession::Page(8, 7, page);
    EXPECT_TRUE(IsValidPresetPage(page));
    const auto before = SfzLoader::PresetGeneration();
    auto rename = PresetRequest(2, PRESET_RENAME, 0);
    std::strcpy(rename.name, "Renamed");
    ASSERT_TRUE(session.Request(rename));
    EXPECT_NE(SfzLoader::PresetGeneration(), before);
    EXPECT_STREQ(SfzLoader::TrackName(3), "Renamed");
    EXPECT_FALSE(SfzLoader::WorkingPresets()->At(0).preset.flags & WaveX::kPresetFlagBridge);
    // A named Preset is the user's now: rebinding the Track leaves it behind.
    ASSERT_TRUE(session.Request(BridgeAssign(3, 0, 3, true)));
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 2);
}

TEST_F(SfzLoaderTest, FlatteningRefusesPresetsBeyondTheKeyCapacityAtEditAndAssignTime) {
    for (const char* name: {"A", "B", "C", "D", "E"})
        ASSERT_NE(SfzLoader::CreateVoice(pool_, name, VoiceMode::Keyboard), 0u);
    for (uint8_t voice = 0; voice < 5; ++voice)
        FillZones(voice, WaveX::AudioEngine::kMaxZones);
    auto session = MakePresets(memory_, pool_);
    PresetOpMessage made;
    made.request_id = 1;
    made.op = PRESET_NEW;
    made.dest = PRESET_FIRST_FREE;
    made.voice = PRESET_NONE;
    made.track = PRESET_NONE;
    std::strcpy(made.name, "Big");
    ASSERT_TRUE(session.Request(made));
    const auto* live = SfzLoader::WorkingPresets();
    const auto set_ref = [&](uint8_t index, uint8_t voice) {
        PresetEditOpMessage m;
        m.request_id = 200u + index;
        m.op = PRESET_EDIT_SET_REF;
        m.slot = 0;
        m.id = live->At(0).id;
        m.revision = live->At(0).revision;
        m.index = index;
        m.ref.voice = voice;
        return session.Edit(m);
    };
    for (uint8_t i = 0; i < 4; ++i)
        ASSERT_TRUE(set_ref(i, i)) << int(i);  // 4 x 32 = 128 keys: exactly the capacity
    const auto revision = live->At(0).revision;
    EXPECT_FALSE(set_ref(4, 4));  // a fifth full Voice would make 160
    EXPECT_EQ(session.EditSync().error, PRESET_TOO_MANY_KEYS);
    EXPECT_EQ(live->At(0).preset.count, 4);  // never truncated, never half applied
    EXPECT_EQ(live->At(0).revision, revision);
    // A narrower window on the fifth ref brings it back under the capacity.
    PresetEditOpMessage narrow;
    narrow.request_id = 300;
    narrow.op = PRESET_EDIT_SET_REF;
    narrow.slot = 0;
    narrow.id = live->At(0).id;
    narrow.revision = live->At(0).revision;
    narrow.index = 3;
    narrow.ref.voice = 3;
    narrow.ref.key_lo = 200 > 127 ? 127 : 0;  // one key: still every zone spans it
    narrow.ref.key_hi = 127;
    EXPECT_TRUE(session.Edit(narrow));
    // Assigning a Preset that no longer flattens (a Voice grew a zone) is refused.
    auto assign = PresetRequest(2, PRESET_ASSIGN, 0);
    assign.track = 1;
    ASSERT_TRUE(session.Request(assign));
    MutableVoices().At(4).sound.osc.zones[0].in_use = false;  // restore a free zone
    FillZones(4, 1);
    auto grown = PresetRequest(3, PRESET_ASSIGN, 0);
    grown.track = 2;
    ASSERT_TRUE(session.Request(grown));  // still 128: fine
    // Now stack the fifth Voice by editing the sixth..eighth zone counts instead.
    ASSERT_EQ(live->At(0).preset.count, 4);
    FillZones(0, WaveX::AudioEngine::kMaxZones);
    PresetOpMessage duplicate;
    duplicate.request_id = 4;
    duplicate.op = PRESET_DUPLICATE;
    duplicate.slot = 0;
    duplicate.id = live->At(0).id;
    duplicate.revision = live->At(0).revision;
    duplicate.dest = PRESET_FIRST_FREE;
    std::strcpy(duplicate.name, "Copy");
    ASSERT_TRUE(session.Request(duplicate));
    EXPECT_FALSE(live->At(1).preset.flags & WaveX::kPresetFlagBridge);
    // Pre-existing Presets are only ever assigned when they still fit.
    FillZones(1, 0);
    EXPECT_EQ(live->Count(), 2);
}

TEST_F(SfzLoaderTest, PreparedMapFlattensMultiRefPresetsAndTheTypeDecidesTheDrumRow) {
    ASSERT_TRUE(Load(0));  // Voice slot 0: zones on keys 60 and 61
    ASSERT_TRUE(Load(1));  // Voice slot 1: the same
    SfzLoader::SetLoadedSampleResolver({nullptr, [](const void*, uint16_t) {
                                            static const int16_t pcm[4]{};
                                            SampleRef ref;
                                            ref.data = pcm;
                                            ref.frames = 4;
                                            ref.sample_rate_hz = 48000;
                                            return ref;
                                        }});
    auto session = MakePresets(memory_, pool_);
    PresetOpMessage layered;
    layered.request_id = 1;
    layered.op = PRESET_NEW;
    layered.dest = PRESET_FIRST_FREE;
    layered.voice = PRESET_NONE;
    layered.track = 7;
    std::strcpy(layered.name, "Layered");
    ASSERT_TRUE(session.Request(layered));
    const auto* live = SfzLoader::WorkingPresets();
    const uint8_t slot = session.Status().slot;
    for (uint8_t i = 0; i < 2; ++i) {
        PresetEditOpMessage m;
        m.request_id = 10u + i;
        m.op = PRESET_EDIT_SET_REF;
        m.slot = slot;
        m.id = live->At(slot).id;
        m.revision = live->At(slot).revision;
        m.index = i;
        m.ref.voice = i;
        m.ref.volume = i ? 0.5f : 1.0f;
        ASSERT_TRUE(session.Edit(m));
    }
    SequencerVoiceMap map;
    SfzLoader::PrepareSequencerVoices(map);
    EXPECT_EQ(map.tracks[7].count, 4);  // two zones per ref
    VoiceTriggerParams out[4];
    ASSERT_EQ(map.Resolve(7, 60, 100, out), 2);
    EXPECT_EQ(out[0].layer, 0);
    EXPECT_EQ(out[1].layer, 1);
    EXPECT_FLOAT_EQ(out[1].gain_mul, out[0].gain_mul * 0.5f);
    EXPECT_EQ(map.DrumTracks() & (1u << 7), 0u);  // melodic Preset
    // The Preset type, not the Voices' modes, decides the row kind.
    PresetEditOpMessage type;
    type.request_id = 30;
    type.op = PRESET_EDIT_SET_TYPE;
    type.slot = slot;
    type.id = live->At(slot).id;
    type.revision = live->At(slot).revision;
    type.type = PRESET_TYPE_DRUM;
    ASSERT_TRUE(session.Edit(type));
    SfzLoader::PrepareSequencerVoices(map, 1u << 7);
    EXPECT_EQ(map.DrumTracks(), 1u << 7);
    EXPECT_TRUE(SfzLoader::TrackIsKit(7));
    // The Track override still wins over every ref's Voice policy.
    AllocationOpMessage op;
    op.request_id = 940100;
    op.track = 7;
    op.revision = AllocOf(7, ALLOC_TRACK).revision;
    op.op = ALLOC_SET;
    op.scope = ALLOC_TRACK;
    op.inherit = 0;
    op.policy = {Allocation::PlayMode::Mono, 3, Allocation::StealFrom::OwnOnly};
    ASSERT_TRUE(SfzLoader::OnAllocationOp(op));
    SfzLoader::PrepareSequencerVoices(map, 1u << 7);
    EXPECT_EQ(map.Describe(map.Select(7, 60, 100)).policy, op.policy);
    // Linked layers: editing the Track's Voice (slot 0) reaches only the ref that names it.
    EXPECT_EQ(SfzLoader::LinkedTracks(7), (1u << 7) | 1u);  // Track 0 plays Voice 0 too
    EXPECT_EQ(SfzLoader::LinkedLayers(7, 7), 0b01);
    EXPECT_EQ(SfzLoader::LinkedLayers(7, 0), 0b01);
    EXPECT_EQ(SfzLoader::LinkedLayers(7, 1), 0);  // Track 1 plays Voice 1 only
    EXPECT_EQ(SfzLoader::TrackLayers(7), 0b11);
    EXPECT_EQ(SfzLoader::TrackLayers(8), 0b01);  // a Preset-less Track still has layer 0
}

// Two-layer Preset on Track 7: Voice slots 0 and 1, each with its own mod
// routing and LFO. Returns the session so the caller can keep editing.
namespace {
void MakeLayeredPreset(WaveX::Storage::PresetSession& session, uint8_t track, uint8_t refs) {
    PresetOpMessage layered;
    layered.request_id = 1;
    layered.op = PRESET_NEW;
    layered.dest = PRESET_FIRST_FREE;
    layered.voice = PRESET_NONE;
    layered.track = track;
    std::strcpy(layered.name, "Layered");
    ASSERT_TRUE(session.Request(layered));
    const auto* live = SfzLoader::WorkingPresets();
    const uint8_t slot = session.Status().slot;
    for (uint8_t i = 0; i < refs; ++i) {
        PresetEditOpMessage m;
        m.request_id = 10u + i;
        m.op = PRESET_EDIT_SET_REF;
        m.slot = slot;
        m.id = live->At(slot).id;
        m.revision = live->At(slot).revision;
        m.index = i;
        m.ref.voice = refs == 2 ? i : 0;
        ASSERT_TRUE(session.Edit(m));
    }
}
}  // namespace

TEST_F(SfzLoaderTest, EachLayerOfAStackedPresetUsesItsOwnVoicesModSlotsAndLfo) {
    ASSERT_TRUE(Load(0));  // Voice slot 0
    ASSERT_TRUE(Load(1));  // Voice slot 1
    SfzLoader::SetLoadedSampleResolver({nullptr, [](const void*, uint16_t) {
                                            static const int16_t pcm[4]{};
                                            SampleRef ref;
                                            ref.data = pcm;
                                            ref.frames = 4;
                                            ref.sample_rate_hz = 48000;
                                            return ref;
                                        }});
    ModSlot first;
    first.source = SRC_LFO1;
    first.dest = DEST_CUTOFF;
    first.depth = 1000;
    ModSlot second;
    second.source = SRC_MACRO_1;
    second.dest = DEST_PITCH;
    second.depth = 2000;
    ASSERT_TRUE(SetModSlotOf(0, 0, first));
    ASSERT_TRUE(SetModSlotOf(1, 0, second));
    MutableVoices().At(0).sound.lfo[0].rate_hz = 1.5f;
    MutableVoices().At(1).sound.lfo[0].rate_hz = 7.0f;

    auto session = MakePresets(memory_, pool_);
    MakeLayeredPreset(session, 7, 2);
    // Layer i plays the Voice its ref i names, not the Track's first Voice.
    EXPECT_EQ(SfzLoader::GetModSlots(7, 0)[0].depth, 1000);
    EXPECT_EQ(SfzLoader::GetModSlots(7, 0)[0].source, SRC_LFO1);
    EXPECT_EQ(SfzLoader::GetModSlots(7, 1)[0].depth, 2000);
    EXPECT_EQ(SfzLoader::GetModSlots(7, 1)[0].source, SRC_MACRO_1);
    EXPECT_EQ(SfzLoader::GetModSlots(7, 2)[0].source, SRC_NONE);  // past the Preset: identity
    EXPECT_EQ(SfzLoader::GetModSlots(0, 0)[0].depth, 1000);
    EXPECT_EQ(SfzLoader::GetModSlots(1, 0)[0].depth, 2000);

    // The prepared keys carry each layer's own LFO settings.
    SequencerVoiceMap map;
    SfzLoader::PrepareSequencerVoices(map);
    VoiceTriggerParams out[4];
    ASSERT_EQ(map.Resolve(7, 60, 100, out), 2);
    EXPECT_FLOAT_EQ(out[0].lfo[0].rate_hz, 1.5f);
    EXPECT_FLOAT_EQ(out[1].lfo[0].rate_hz, 7.0f);

    // Editing Voice 1's mod slot (through Track 1) republishes every layer that
    // plays it and leaves the other Voice's layers alone.
    second.depth = 3000;
    ASSERT_TRUE(SetModSlotOf(1, 0, second));
    EXPECT_EQ(SfzLoader::GetModSlots(7, 1)[0].depth, 3000);
    EXPECT_EQ(SfzLoader::GetModSlots(1, 0)[0].depth, 3000);
    EXPECT_EQ(SfzLoader::GetModSlots(7, 0)[0].depth, 1000);
    EXPECT_EQ(SfzLoader::GetModSlots(0, 0)[0].depth, 1000);
    // And the same for Voice 0's edit: layer 1 keeps Voice 1's routing.
    first.depth = -500;
    ASSERT_TRUE(SetModSlotOf(0, 0, first));
    EXPECT_EQ(SfzLoader::GetModSlots(7, 0)[0].depth, -500);
    EXPECT_EQ(SfzLoader::GetModSlots(7, 1)[0].depth, 3000);
}

TEST_F(SfzLoaderTest, AZoneAddThatPushesAReferencingPresetPast128KeysIsRefused) {
    ASSERT_TRUE(Load(0));  // Voice slot 0 on Track 0: zones 0 and 1
    auto session = MakePresets(memory_, pool_);
    MakeLayeredPreset(session, 3, 5);  // five refs, all to Voice 0 (a Preset of its own)
    auto assign_zone = [&](uint8_t zone, uint32_t id) {
        const auto before = KeyRead(0);
        VoiceKeyMapOpMessage m;
        AddressTrackVoice(m, 0);
        m.request_id = id;
        m.revision = before.revision;
        m.op = KEY_MAP_ASSIGN;
        m.zone = zone;
        m.value.sample_id = before.zones[0].sample_id;
        SfzLoader::OnKeyMapOp(m);
        SfzLoader::ConfirmVoicesStopped(pool_, memory_);
        return KeyRead(0, id + 1);
    };
    const auto sample = KeyRead(0).zones[0].sample_id;
    // 5 refs x 3 zones = 15 keys: fine.
    auto ok = assign_zone(2, 92000);
    EXPECT_EQ(ok.error, VOICE_ERROR_NONE);
    EXPECT_EQ(ok.zones[2].sample_id, sample);
    // Fill to 25 zones (125 keys), then the 26th would make 130.
    auto& sound = MutableVoices().At(0).sound;
    for (uint8_t i = 3; i < 25; ++i) {
        sound.osc.zones[i] = sound.osc.zones[0];
        sound.osc.zones[i].in_use = true;
    }
    const auto revision = KeyRead(0).revision;
    const auto refused = assign_zone(25, 92002);
    EXPECT_EQ(refused.error, VOICE_ERROR_PRESET_TOO_MANY_KEYS);
    EXPECT_EQ(refused.zones[25].sample_id, 0);  // rolled back
    EXPECT_EQ(refused.revision, revision);
    EXPECT_FALSE(sound.osc.zones[25].in_use);
    EXPECT_LE(FlattenedKeyCount(SfzLoader::WorkingPresets()->At(session.Status().slot).preset,
                                *SfzLoader::WorkingVoices()),
              WaveX::kMaxPresetKeys);
    // Freeing a zone makes room again.
    sound.osc.zones[24] = Zone{};
    EXPECT_EQ(assign_zone(25, 92004).error, VOICE_ERROR_NONE);
}

TEST_F(SfzLoaderTest, ProjectSaveAndLoadRestoresMultiRefPresetsAndTheirTrackBindings) {
    project_stop_allowed = true;
    ASSERT_TRUE(Load(0));
    ASSERT_TRUE(Load(1));
    auto session = MakePresets(memory_, pool_);
    PresetOpMessage layered;
    layered.request_id = 1;
    layered.op = PRESET_NEW;
    layered.dest = 100;
    layered.voice = PRESET_NONE;
    layered.track = 11;
    layered.type = PRESET_TYPE_DRUM;
    std::strcpy(layered.name, "Saved stack");
    ASSERT_TRUE(session.Request(layered));
    const auto* live = SfzLoader::WorkingPresets();
    for (uint8_t i = 0; i < 2; ++i) {
        PresetEditOpMessage m;
        m.request_id = 10u + i;
        m.op = PRESET_EDIT_SET_REF;
        m.slot = 100;
        m.id = live->At(100).id;
        m.revision = live->At(100).revision;
        m.index = i;
        m.ref.voice = static_cast<uint8_t>(1 - i);  // Voice 1 first, then Voice 0
        m.ref.key_lo = static_cast<uint8_t>(10 * i);
        m.ref.key_hi = static_cast<uint8_t>(100 + i);
        m.ref.vel_lo = 5;
        m.ref.volume = 0.75f;
        m.ref.pan = i ? -0.5f : 0.5f;
        m.ref.coarse_tune = static_cast<int8_t>(3 - 6 * i);
        m.ref.fine_tune = static_cast<int8_t>(12 * i);
        ASSERT_TRUE(session.Edit(m));
    }
    PresetEditOpMessage globals;
    globals.request_id = 20;
    globals.op = PRESET_EDIT_SET_GLOBALS;
    globals.slot = 100;
    globals.id = live->At(100).id;
    globals.revision = live->At(100).revision;
    globals.master_volume = 1.25f;
    globals.transpose = -5;
    globals.effect_send = 0.4f;
    ASSERT_TRUE(session.Edit(globals));
    const auto bridge_preset = SfzLoader::TrackPresetId(0);  // Track 0's bridge Preset
    ASSERT_NE(bridge_preset, 0u);
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession project(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    ASSERT_TRUE(project.Request(ProjectRequest(960001, PROJECT_SAVE_COPY, "Presets")));
    RunProject(project, exchange, transport);
    ASSERT_EQ(project.Status().error, PROJECT_OK);
    const auto& saved = *project.Current();
    EXPECT_EQ(saved.tracks[11].preset, 100);
    EXPECT_EQ(saved.tracks[0].preset, SfzLoader::WorkingPresets()->Slot(bridge_preset));
    EXPECT_EQ(saved.tracks[5].preset, kNoPreset);
    // New clears the Track bindings and keeps the Presets.
    ASSERT_TRUE(project.Request(ProjectRequest(960002, PROJECT_NEW)));
    RunProject(project, exchange, transport);
    ASSERT_EQ(SfzLoader::WorkingPresets()->Count(), 3);
    EXPECT_EQ(SfzLoader::TrackPresetId(11), 0u);
    // Take the stack away, then Load: the folder Bank brings it back at slot 100.
    uint16_t cleared = 0;
    ASSERT_EQ(SfzLoader::RemovePreset(pool_,
                                      SfzLoader::WorkingPresets()->At(100).id,
                                      SfzLoader::WorkingPresets()->At(100).revision,
                                      cleared),
              PRESET_OK);
    ASSERT_EQ(SfzLoader::WorkingPresets()->Count(), 2);
    auto reload = ProjectRequest(960003, PROJECT_LOAD, "Presets");
    reload.flags = PROJECT_DISCARD_CHANGES;
    ASSERT_TRUE(project.Request(reload));
    RunProject(project, exchange, transport);
    ASSERT_EQ(project.Status().error, PROJECT_OK);
    live = SfzLoader::WorkingPresets();
    EXPECT_EQ(live->Count(), 3);  // two bridge Presets and the stack
    ASSERT_TRUE(live->At(100).id);
    EXPECT_EQ(SfzLoader::TrackPresetId(11), live->At(100).id);
    EXPECT_EQ(SfzLoader::TrackPresetSlot(11), 100);
    const auto& stack = live->At(100).preset;
    EXPECT_STREQ(stack.name, "Saved stack");
    EXPECT_EQ(stack.type, PresetType::Drum);
    EXPECT_FLOAT_EQ(stack.master_volume, 1.25f);
    EXPECT_EQ(stack.transpose, -5);
    EXPECT_FLOAT_EQ(stack.effect_send, 0.4f);
    ASSERT_EQ(stack.count, 2);
    EXPECT_EQ(stack.refs[0].voice, 1);
    EXPECT_EQ(stack.refs[1].voice, 0);
    EXPECT_EQ(stack.refs[1].key_lo, 10);
    EXPECT_EQ(stack.refs[1].key_hi, 101);
    EXPECT_EQ(stack.refs[1].vel_lo, 5);
    EXPECT_FLOAT_EQ(stack.refs[1].volume, 0.75f);
    EXPECT_FLOAT_EQ(stack.refs[1].pan, -0.5f);
    EXPECT_EQ(stack.refs[1].coarse_tune, -3);
    EXPECT_EQ(stack.refs[1].fine_tune, 12);
    EXPECT_TRUE(SfzLoader::TrackIsKit(11));
    EXPECT_EQ(SfzLoader::TrackVoiceId(11), SfzLoader::WorkingVoices()->At(1).id);
    EXPECT_TRUE(SfzLoader::TrackLoaded(0));  // Track 0's bridge Preset came back too
    EXPECT_EQ(SfzLoader::TrackPresetId(5), 0u);
}

// ---------------------------------------------------------------------------------------
// Stage 8b (decision 22): ROM waveforms and the Init sounds booted from them.
// ---------------------------------------------------------------------------------------
namespace {
namespace Rom = WaveX::Audio::RomWaveforms;
SamplePool* rom_test_pool = nullptr;
SampleMemMgr* rom_test_memory = nullptr;
// The engine's resolver (audio_engine.cpp ResolveLoadedSample) over the fixture's Pool.
SampleRef RomTestResolve(const void*, uint16_t id) {
    SampleRef ref;
    const auto* record = rom_test_pool->Find(id);
    void* pcm = nullptr;
    if (!record || !SampleIsPlayable(record->payload) ||
        !rom_test_memory->ptr(record->payload.handle, &pcm) || !pcm)
        return ref;
    const auto& info = record->payload;
    ref.data = static_cast<const int16_t*>(pcm);
    ref.frames = info.loaded_bytes / (2u * info.channels);
    ref.channels = info.channels;
    ref.sample_rate_hz = info.sample_rate;
    auto m = info.meta;
    m.Resolve();
    ref.start_frame = m.start_frame;
    ref.end_frame = m.end_frame;
    ref.loop_enabled = m.loop_enabled != 0;
    ref.loop_start = m.loop_start;
    ref.loop_end = m.loop_end;
    ref.fade_in_ms = m.fade_in_ms;
    ref.fade_out_ms = m.fade_out_ms;
    return ref;
}
}  // namespace

class RomWaveformTest : public SfzLoaderTest {
   protected:
    void SetUp() override {
        SfzLoaderTest::SetUp();
        rom_test_pool = &pool_;
        rom_test_memory = &memory_;
        SfzLoader::SetLoadedSampleResolver({nullptr, RomTestResolve});
    }
    void TearDown() override {
        rom_test_pool = nullptr;
        rom_test_memory = nullptr;
        SfzLoaderTest::TearDown();
    }
    // Boot: the tables, then the Init sounds (the order audio_engine.cpp Init uses).
    bool Boot() {
        return RomSamples::RegisterAll(pool_, memory_) == Rom::kTableCount &&
               SfzLoader::InstallInitSounds(pool_, memory_);
    }
    const void* Pcm(uint16_t id) {
        void* pcm = nullptr;
        memory_.ptr(pool_.Find(id)->payload.handle, &pcm);
        return pcm;
    }
    // What clearing the sounds and unloading the samples leaves: nothing resident.
    void EmptyEverything() {
        ASSERT_TRUE(SfzLoader::ClearAllSounds(pool_));
        std::vector<uint16_t> ids;
        pool_.ForEach([&](SamplePool::Record& r) { ids.push_back(r.sample_id); });
        for (const auto id: ids) {
            ASSERT_TRUE(pool_.Releasable(id));
            auto handle = pool_.Find(id)->payload.handle;
            memory_.release(&handle);
            ASSERT_TRUE(pool_.Remove(id));
        }
        ASSERT_EQ(pool_.Count(), 0u);
    }
    uint32_t PathCount(const std::vector<uint8_t>& file, const char* needle) {
        uint32_t count = 0;
        const size_t length = std::strlen(needle);
        for (size_t i = 0; i + length <= file.size(); ++i)
            count += std::memcmp(file.data() + i, needle, length) == 0;
        return count;
    }
};

TEST_F(RomWaveformTest, TablesRegisterAsResidentLoopedMonoSamplesAndRegisterOnce) {
    ASSERT_EQ(RomSamples::RegisterAll(pool_, memory_), Rom::kTableCount);
    ASSERT_EQ(pool_.Count(), size_t{Rom::kTableCount});
    char path[Rom::kMaxPathBytes];
    for (uint8_t index = 0; index < Rom::kTableCount; ++index) {
        ASSERT_TRUE(Rom::FormatPath(index, path, sizeof(path)));
        const auto* record = pool_.FindByPath(path);
        ASSERT_NE(record, nullptr) << path;
        const auto& info = record->payload;
        EXPECT_STREQ(info.path, path);
        EXPECT_EQ(info.channels, 1);
        EXPECT_EQ(info.bit_depth, 16);
        EXPECT_EQ(info.sample_rate, Rom::kSampleRateHz);
        EXPECT_EQ(info.meta.total_frames, Rom::kTableFrames);
        EXPECT_EQ(info.meta.sample_rate, Rom::kSampleRateHz);
        EXPECT_EQ(info.meta.loop_enabled, 1);  // the whole cycle, forward
        EXPECT_EQ(info.meta.loop_start, 0u);
        EXPECT_EQ(info.meta.loop_end, Rom::kTableFrames);
        EXPECT_EQ(info.meta.start_frame, 0u);
        EXPECT_EQ(info.meta.end_frame, Rom::kTableFrames);
        EXPECT_EQ(info.meta.loop_crossfade_ms, 0);
        EXPECT_EQ(info.meta.fade_in_ms, 0);
        EXPECT_EQ(info.meta.fade_out_ms, 0);
        EXPECT_FALSE(record->pinned);
        EXPECT_TRUE(pool_.Releasable(record->sample_id));  // unowned: Unload is allowed
        EXPECT_EQ(std::memcmp(Pcm(record->sample_id), Rom::Table(index), Rom::kTableBytes), 0);
        EXPECT_EQ(RomSamples::Register(pool_, memory_, index), record->sample_id);
    }
    EXPECT_EQ(pool_.Count(), size_t{Rom::kTableCount});
    EXPECT_EQ(RomSamples::Register(pool_, memory_, Rom::kTableCount), 0);  // no such table
}

TEST_F(RomWaveformTest, BootInstallsTheFourInitVoicesPresetsAndBindsTrackOne) {
    ASSERT_TRUE(Boot());
    const auto* voices = SfzLoader::WorkingVoices();
    const auto* presets = SfzLoader::WorkingPresets();
    ASSERT_EQ(voices->Count(), 4);
    ASSERT_EQ(presets->Count(), 4);
    const char* names[] = {"Init Saw", "Init Square", "Init Triangle", "Init Sine"};
    const Rom::Wave waves[] = {
        Rom::Wave::Saw, Rom::Wave::Square, Rom::Wave::Triangle, Rom::Wave::Sine};
    for (uint8_t slot = 0; slot < 4; ++slot) {
        const auto& voice = voices->At(slot).sound;
        EXPECT_STREQ(voice.name, names[slot]);
        EXPECT_EQ(voice.mode, VoiceMode::Keyboard);
        EXPECT_EQ(voice.origin, VoiceOrigin::Built);
        EXPECT_EQ(voice.allocation, Allocation::Policy{});  // poly, default allocation
        EXPECT_EQ(voice.filter.type, VOICE_FILTER_LP);
        EXPECT_FLOAT_EQ(voice.filter.cutoff_hz, 20000.f);
        EXPECT_FLOAT_EQ(voice.filter.resonance, 0.f);
        EXPECT_NEAR(voice.env[0].attack_s, 0.002f, 1e-6);
        EXPECT_NEAR(voice.env[0].decay_s, 0.1f, 1e-6);
        EXPECT_FLOAT_EQ(voice.env[0].sustain, 1.0f);
        EXPECT_NEAR(voice.env[0].release_s, 0.15f, 1e-6);
        const bool sine = waves[slot] == Rom::Wave::Sine;
        uint8_t zones = 0, next_key = 0;
        for (const auto& zone: voice.osc.zones) {
            if (!zone.in_use)
                continue;
            EXPECT_EQ(zone.key_lo, next_key);  // contiguous from key 0
            next_key = static_cast<uint8_t>(zone.key_hi + 1);
            EXPECT_EQ(zone.root_note, Rom::kRootNote);
            EXPECT_EQ(zone.loop_mode, ZONE_LOOP_FORWARD);
            EXPECT_EQ(zone.flags & ZONE_FLAG_OWN_FILTER_ENV, 0);  // follows the Voice
            char expected[Rom::kMaxPathBytes];
            ASSERT_TRUE(
                Rom::FormatPath(Rom::TableIndex(waves[slot], zones), expected, sizeof(expected)));
            const auto* sample = pool_.Find(zone.sample_id);
            ASSERT_NE(sample, nullptr);
            EXPECT_STREQ(sample->payload.path, expected);
            EXPECT_TRUE(sample->voice_owners.Test(slot));
            EXPECT_EQ(zone.key_hi, sine ? 127 : Rom::ZoneKeyHigh(zones));
            ++zones;
        }
        EXPECT_EQ(zones, sine ? 1 : Rom::kZones);
        EXPECT_EQ(next_key, 128 - 128 + (voice.osc.zones[zones - 1].key_hi + 1));
        EXPECT_EQ(voice.osc.zones[zones - 1].key_hi, 127);
        // Preset N wraps Voice N: one ref, full range, unity, melodic.
        const auto& preset = presets->At(slot).preset;
        EXPECT_STREQ(preset.name, names[slot]);
        EXPECT_EQ(preset.type, PresetType::Melodic);
        ASSERT_EQ(preset.count, 1);
        EXPECT_EQ(preset.refs[0].voice, slot);
        EXPECT_EQ(preset.refs[0].key_lo, 0);
        EXPECT_EQ(preset.refs[0].key_hi, 127);
        EXPECT_FLOAT_EQ(preset.refs[0].volume, 1.f);
        EXPECT_FLOAT_EQ(preset.refs[0].pan, 0.f);
        EXPECT_EQ(preset.refs[0].coarse_tune, 0);
        EXPECT_EQ(preset.refs[0].fine_tune, 0);
        EXPECT_FLOAT_EQ(preset.master_volume, 1.f);
        EXPECT_EQ(preset.transpose, 0);
        EXPECT_FALSE(presets->At(slot).preset.flags & WaveX::kPresetFlagBridge);
    }
    // Track 1 (index 0) plays Preset 1 / Voice 1; no other Track is bound.
    EXPECT_EQ(SfzLoader::TrackPresetSlot(0), 0);
    EXPECT_EQ(SfzLoader::TrackPresetId(0), presets->At(0).id);
    EXPECT_EQ(SfzLoader::TrackVoiceSlot(0), 0);
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), voices->At(0).id);
    EXPECT_TRUE(SfzLoader::TrackLoaded(0));
    for (uint8_t track = 1; track < 16; ++track)
        EXPECT_EQ(SfzLoader::TrackPresetSlot(track), WaveX::kNoPreset) << int(track);
    // Boot defaults only ever fill an empty session.
    EXPECT_FALSE(SfzLoader::InstallInitSounds(pool_, memory_));
    EXPECT_EQ(voices->Count(), 4);
}

TEST_F(RomWaveformTest, InitSoundsAreTheCleanBaselineOfTheUnsavedChangesDigests) {
    ASSERT_TRUE(Boot());
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(
        memory_,
        pool_,
        bank,
        exchange,
        mixer,
        io_.data(),
        io_.size(),
        {StopProjectTestVoices, PublishProjectTest, nullptr, nullptr, &transport});
    EXPECT_EQ(session.Dirty(), 0);
    EXPECT_EQ(session.Status().dirty, 0);
    // A real edit is seen against that baseline.
    auto filter = *SfzLoader::GetVoiceSoundFilter(0);
    filter.cutoff_hz = 900;
    ASSERT_TRUE(SfzLoader::SetVoiceSoundFilter(0, filter));
    EXPECT_EQ(session.Dirty(), PROJECT_DIRTY_SOUNDS);
}

TEST_F(RomWaveformTest, InitSoundsPlayEveryKeyInTuneFromTheRightOctaveTable) {
    ASSERT_TRUE(Boot());
    WaveX::AudioEngine::NotePitchTable pitch;
    pitch.Init();
    const Rom::Wave waves[] = {
        Rom::Wave::Saw, Rom::Wave::Square, Rom::Wave::Triangle, Rom::Wave::Sine};
    double worst_cents = 0;
    for (uint8_t slot = 0; slot < 4; ++slot) {
        ASSERT_TRUE(SfzLoader::AssignPreset(pool_,
                                            5,
                                            SfzLoader::WorkingPresets()->At(slot).id,
                                            SfzLoader::WorkingPresets()->At(slot).revision) ==
                    PRESET_OK);
        for (int note = 0; note < 128; ++note) {
            VoiceTriggerParams out[4];
            ASSERT_EQ(SfzLoader::ResolveNote(5, static_cast<uint8_t>(note), 100, out, 4), 1)
                << "voice " << int(slot) << " note " << note;
            const auto& p = out[0];
            const Rom::Wave wave = waves[slot];
            const uint8_t table = wave == Rom::Wave::Sine
                                      ? uint8_t{0}
                                      : Rom::TableForKey(wave, static_cast<uint8_t>(note));
            EXPECT_EQ(p.sample,
                      Rom::Table(table)
                          ? static_cast<const int16_t*>(Pcm(RomSamples::IdOf(pool_, table)))
                          : nullptr);
            EXPECT_EQ(p.sample_frames, Rom::kTableFrames);
            EXPECT_EQ(p.sample_rate_hz, Rom::kSampleRateHz);
            EXPECT_EQ(p.root_note, Rom::kRootNote);
            EXPECT_TRUE(p.loop);
            EXPECT_EQ(p.loop_start, 0u);
            EXPECT_EQ(p.loop_end, Rom::kTableFrames);
            EXPECT_EQ(p.fade_in_ms, 0);
            // VoiceManager::Trigger: rate_ratio * pitch_ratio_mul * key_ratio.
            const float rate_ratio = static_cast<float>(p.sample_rate_hz) / 48000.0f;
            const float increment =
                rate_ratio * p.pitch_ratio_mul * pitch.Ratio(p.note, p.root_note);
            const double hz = double(increment) * 48000.0 / Rom::kTableFrames;
            const double exact = 440.0 * std::pow(2.0, (note - 69) / 12.0);
            const double cents = 1200.0 * std::log2(hz / exact);
            worst_cents = std::max(worst_cents, std::fabs(cents));
            EXPECT_LT(std::fabs(cents), 0.1) << "voice " << int(slot) << " note " << note;
            if (note == 69) {
                EXPECT_NEAR(hz, 440.0, 0.01);
            }
            EXPECT_FLOAT_EQ(p.filter_cutoff_hz, 20000.f);
            EXPECT_FLOAT_EQ(p.sustain_level, 1.0f);
        }
    }
    EXPECT_LT(worst_cents, 0.01);
}

TEST_F(RomWaveformTest, RomPathsAreSavedVerbatimAndLoadWithoutAnyCardFile) {
    ASSERT_TRUE(Boot());
    auto& fs = MockFatFS::Instance();
    // Plain save and "save with samples" both keep the rom: paths: nothing is copied.
    ASSERT_EQ(Edit(VOICE_OP_SAVE, 0, "Rom saw").error, VOICE_ERROR_NONE);
    ASSERT_EQ(SaveWithSamples(0, "Rom copy"), VOICE_ERROR_NONE);
    for (const char* name: {"Rom saw", "Rom copy"}) {
        char file[96];
        std::snprintf(file, sizeof(file), "0:/wavex/voices/%s.wxv", name);
        const auto* saved = fs.GetFile(file);
        ASSERT_NE(saved, nullptr) << file;
        EXPECT_EQ(PathCount(*saved, "rom:/saw/o"), uint32_t{Rom::kZones}) << file;
        EXPECT_NE(PathCount(*saved, "rom:/saw/o4"), 0u);
        EXPECT_EQ(PathCount(*saved, "Rom copy/"), 0u);
    }
    EXPECT_EQ(fs.GetFile("0:/wavex/voices/Rom copy/o4"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/voices/Rom copy/o4.wav"), nullptr);
    // Nothing is left on the card for the tables: unload everything and load the file.
    EmptyEverything();
    ASSERT_TRUE(
        SfzLoader::Load("0:/wavex/voices/Rom saw.wxv", 2, pool_, memory_, io_.data(), io_.size()));
    ASSERT_EQ(pool_.Count(), size_t{Rom::kZones});  // only the saw tables came back
    for (uint8_t z = 0; z < Rom::kZones; ++z) {
        const auto id = RomSamples::IdOf(pool_, Rom::TableIndex(Rom::Wave::Saw, z));
        ASSERT_NE(id, 0) << int(z);
        const auto* record = pool_.Find(id);
        EXPECT_EQ(record->payload.meta.loop_enabled, 1);
        EXPECT_EQ(record->payload.meta.fade_in_ms, 0);
        EXPECT_EQ(
            std::memcmp(Pcm(id), Rom::Table(Rom::TableIndex(Rom::Wave::Saw, z)), Rom::kTableBytes),
            0);
    }
    VoiceTriggerParams out[4];
    ASSERT_EQ(SfzLoader::ResolveNote(2, 69, 100, out, 4), 1);
    EXPECT_EQ(out[0].sample_rate_hz, Rom::kSampleRateHz);
    EXPECT_EQ(out[0].root_note, Rom::kRootNote);
    // An unknown rom: spelling is a missing file, never opened on the card.
    EXPECT_TRUE(SfzLoader::WorkingVoices()->Count() > 0);
}

TEST_F(RomWaveformTest, BankRoundTripKeepsRomRefsAndNeedsNoCardFile) {
    ASSERT_TRUE(Boot());
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.RequestExport(ExportRequest(bank, 1, "Init set")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    EXPECT_EQ(bank.Status().presets, 4);
    EXPECT_EQ(bank.Status().voices, 4);
    const auto* saved = MockFatFS::Instance().GetFile("0:/wavex/banks/Init set.wxb");
    ASSERT_NE(saved, nullptr);
    EXPECT_NE(PathCount(*saved, "rom:/square/o3"), 0u);
    EXPECT_NE(PathCount(*saved, "rom:/sine/all"), 0u);
    // A Bank copy with samples skips the rom: zones instead of failing on a missing card
    // file, and the paths stay verbatim.
    {
        WaveX::Storage::BankFileJob copy;
        auto scratch = std::make_unique<WaveX::Wxv::VoiceFile>();
        ASSERT_TRUE(copy.SaveCopy("Init copy", 2, "Init set", true, scratch.get()));
        for (unsigned i = 0; i < 70000 && copy.Busy(); ++i)
            copy.Pump();
        ASSERT_EQ(copy.Status(), WaveX::Storage::BankFileJob::Result::Saved);
        const auto* copied = MockFatFS::Instance().GetFile("0:/wavex/banks/Init copy.wxb");
        ASSERT_NE(copied, nullptr);
        EXPECT_NE(PathCount(*copied, "rom:/saw/o4"), 0u);
        EXPECT_EQ(PathCount(*copied, "Init copy/"), 0u);
    }
    EmptyEverything();
    ASSERT_TRUE(bank.Request(BankRequest(bank, 3, BANK_OPEN, "Init set")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    ASSERT_TRUE(
        bank.RequestImport(ImportRequest(bank, 4, BANK_IMPORT_ALL, {}, BANK_CONFIRM_REPLACE)));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    const auto* voices = SfzLoader::WorkingVoices();
    ASSERT_EQ(voices->Count(), 4);
    EXPECT_STREQ(voices->At(0).sound.name, "Init Saw");
    EXPECT_STREQ(voices->At(3).sound.name, "Init Sine");
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 4);
    for (uint8_t z = 0; z < Rom::kZones; ++z)
        EXPECT_NE(RomSamples::IdOf(pool_, Rom::TableIndex(Rom::Wave::Triangle, z)), 0) << int(z);
    EXPECT_NE(RomSamples::IdOf(pool_, 0), 0);
    EXPECT_EQ(pool_.Count(), size_t{Rom::kTableCount});
    // The samples resolve to the right PCM, so the restored Voices sound.
    ASSERT_TRUE(SfzLoader::AssignPreset(pool_,
                                        3,
                                        SfzLoader::WorkingPresets()->At(1).id,
                                        SfzLoader::WorkingPresets()->At(1).revision) == PRESET_OK);
    VoiceTriggerParams out[4];
    ASSERT_EQ(SfzLoader::ResolveNote(3, 60, 100, out, 4), 1);
    EXPECT_EQ(out[0].sample,
              static_cast<const int16_t*>(
                  Pcm(RomSamples::IdOf(pool_, Rom::TableForKey(Rom::Wave::Square, 60)))));
}

TEST_F(RomWaveformTest, ProjectRoundTripKeepsRomRefsAndTrackOneBinding) {
    ASSERT_TRUE(Boot());
    project_stop_allowed = true;
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(
        memory_,
        pool_,
        bank,
        exchange,
        mixer,
        io_.data(),
        io_.size(),
        {StopProjectTestVoices, PublishProjectTest, nullptr, nullptr, &transport});
    ASSERT_EQ(session.Dirty(), 0);
    ASSERT_TRUE(session.Request(ProjectRequest(1, PROJECT_SAVE_COPY, "Init project")));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    const auto* sounds = MockFatFS::Instance().GetFile("0:/wavex/projects/Init project/sounds.wxb");
    ASSERT_NE(sounds, nullptr);
    EXPECT_NE(PathCount(*sounds, "rom:/saw/o4"), 0u);
    // Clear all sounds, unload the tables, then load the Project with no card file for them.
    auto clear = ProjectRequest(2, PROJECT_CLEAR_SOUNDS);
    clear.flags = PROJECT_DISCARD_CHANGES;
    EXPECT_FALSE(session.Request(clear));
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 0);
    EXPECT_FALSE(SfzLoader::TrackLoaded(0));
    EXPECT_EQ(pool_.Count(), size_t{Rom::kTableCount});  // resident, unowned
    pool_.ForEach([&](SamplePool::Record& r) {
        EXPECT_FALSE(r.voice_owners.Any());
        EXPECT_TRUE(pool_.Releasable(r.sample_id));
    });
    EmptyEverything();
    auto load = ProjectRequest(3, PROJECT_LOAD, "Init project");
    load.flags = PROJECT_DISCARD_CHANGES;
    ASSERT_TRUE(session.Request(load));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 4);
    EXPECT_EQ(SfzLoader::WorkingPresets()->Count(), 4);
    EXPECT_EQ(SfzLoader::TrackPresetSlot(0), 0);
    EXPECT_STREQ(SfzLoader::WorkingPresets()->At(0).preset.name, "Init Saw");
    EXPECT_EQ(pool_.Count(), size_t{Rom::kTableCount});  // the tables came back from ROM
    EXPECT_EQ(session.Dirty(), 0);
    VoiceTriggerParams out[4];
    ASSERT_EQ(SfzLoader::ResolveNote(0, 69, 100, out, 4), 1);
    EXPECT_EQ(out[0].sample_rate_hz, Rom::kSampleRateHz);
    // New keeps the sounds (decision 16); after Clear all it leaves the pools empty.
    EXPECT_FALSE(session.Request(clear));
    auto fresh = ProjectRequest(5, PROJECT_NEW);
    fresh.flags = PROJECT_DISCARD_CHANGES;
    ASSERT_TRUE(session.Request(fresh));
    RunProject(session, exchange, transport);
    ASSERT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 0);
    EXPECT_FALSE(SfzLoader::TrackLoaded(0));
}

TEST_F(RomWaveformTest, RomPathsResolveInSfzFilesAndUnknownSpellingsAreMissing) {
    const char sfz[] = "<region> sample=rom:/sine/all key=60\n<region> sample=rom:/saw/o9 key=61\n";
    MockFatFS::Instance().AddFile("/kits/rom.sfz", {sfz, sfz + std::strlen(sfz)});
    ASSERT_TRUE(SfzLoader::Load("/kits/rom.sfz", 0, pool_, memory_, io_.data(), io_.size()));
    EXPECT_NE(RomSamples::IdOf(pool_, 0), 0);
    EXPECT_NE(RomSamples::IdOf(pool_, Rom::TableIndex(Rom::Wave::Saw, 9)), 0);
    const char bad[] = "<region> sample=rom:/saw/o99 key=60\n";
    MockFatFS::Instance().AddFile("/kits/bad.sfz", {bad, bad + std::strlen(bad)});
    EXPECT_FALSE(SfzLoader::Load("/kits/bad.sfz", 1, pool_, memory_, io_.data(), io_.size()));
    EXPECT_EQ(pool_.FindByPath("rom:/saw/o99"), nullptr);
}

// Main-loop stall conversion: a Track stop the callback has not answered yet
// defers the command instead of blocking; it runs again from the main loop.
TEST_F(SfzLoaderTest, PoolCommandWaitsForAPendingStopAndCompletesOnResume) {
    ASSERT_TRUE(Load(0));
    auto session = MakePool(memory_, pool_);
    const uint8_t voices = SfzLoader::WorkingVoices()->Count();
    auto remove = PoolRequest(1, POOL_REMOVE, 0);
    remove.flags = POOL_CONFIRM;
    bank_stop_pending = 2;
    EXPECT_FALSE(session.Request(remove));
    EXPECT_TRUE(session.Deferred());
    EXPECT_FALSE(session.ReplyPending());
    EXPECT_EQ(bank_stopped_mask, 0x0001);
    EXPECT_EQ(bank_published, 0u);  // the Track stays revoked while it waits
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), voices);
    // Other commands are dropped meanwhile; the frontend retries them.
    auto other = PoolRequest(2, POOL_RENAME, 0);
    std::strcpy(other.name, "Other");
    EXPECT_FALSE(session.Request(other));
    EXPECT_FALSE(session.ReplyPending());
    EXPECT_FALSE(session.Resume());  // still pending
    EXPECT_TRUE(session.Deferred());
    EXPECT_TRUE(session.Resume());
    EXPECT_FALSE(session.Deferred());
    EXPECT_TRUE(session.ReplyPending());
    EXPECT_EQ(session.Status().request_id, 1u);
    EXPECT_EQ(session.Status().error, POOL_OK);
    EXPECT_EQ(bank_published, 1u);
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 0);
    EXPECT_FALSE(session.Resume());  // nothing left to run
}
TEST_F(SfzLoaderTest, PoolCommandDeferredThenBusyIsRefusedAndRepublished) {
    ASSERT_TRUE(Load(0));
    auto session = MakePool(memory_, pool_);
    const uint8_t voices = SfzLoader::WorkingVoices()->Count();
    auto remove = PoolRequest(1, POOL_REMOVE, 0);
    remove.flags = POOL_CONFIRM;
    bank_stop_pending = 1;
    EXPECT_FALSE(session.Request(remove));
    ASSERT_TRUE(session.Deferred());
    EXPECT_FALSE(session.Resume(true));  // storage became busy: refused, not lost
    EXPECT_FALSE(session.Deferred());
    EXPECT_TRUE(session.ReplyPending());
    EXPECT_EQ(session.Status().error, POOL_BUSY);
    EXPECT_EQ(bank_published, 1u);  // the stopped Track gets its sound back
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), voices);
}
TEST_F(SfzLoaderTest, MidiProgramWaitsForAPendingStopAndRunsOnResume) {
    ASSERT_TRUE(Load(0));
    ASSERT_TRUE(Load(1));
    ASSERT_TRUE(SfzLoader::SetTrackMidiIn(0, TRACK_MIDI_IN_OMNI));
    ASSERT_TRUE(SfzLoader::SetTrackMidiIn(1, TRACK_MIDI_IN_OMNI));
    for (uint8_t track = 2; track < 16; ++track)
        ASSERT_TRUE(SfzLoader::SetTrackProgramChange(track, false));
    const auto first = SfzLoader::TrackVoiceId(0);
    const auto second = SfzLoader::TrackVoiceId(1);
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    const auto completed = bank.Status().completed_request_id;
    bank_stopped_mask = bank_published = 0;
    bank_stop_pending = 1;
    EXPECT_FALSE(bank.ProgramChange(MidiProgramMessage(1, 15)));
    EXPECT_EQ(bank_stopped_mask, 1u);
    EXPECT_EQ(bank_published, 0u);
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), first);
    EXPECT_EQ(bank.Status().completed_request_id, completed);
    EXPECT_FALSE(bank.ReplyPending());
    bank.ResumeProgramChange();
    EXPECT_EQ(SfzLoader::TrackVoiceId(0), second);
    EXPECT_EQ(SfzLoader::TrackVoiceId(1), second);
    EXPECT_NE(bank.Status().completed_request_id, completed);
    EXPECT_EQ(bank.Status().error, BANK_OK);
    EXPECT_TRUE(bank.ReplyPending());
    EXPECT_EQ(bank_published, 1u);
    bank_stop_calls = 0;
    bank.ResumeProgramChange();  // nothing left deferred
    EXPECT_EQ(bank_stop_calls, 0u);
}
TEST_F(SfzLoaderTest, BankImportAllWaitsForPendingStops) {
    ASSERT_TRUE(Load(0));
    MockFatFS::Instance().AddFile("/new.wav", PcmWave(2048));
    WriteBank("Whole", {{3, "Whole", {0}}}, {"/new.wav"});
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    ASSERT_TRUE(bank.Request(BankRequest(bank, 1, BANK_OPEN, "Whole")));
    ASSERT_EQ(RunBank(bank), BANK_OK);
    bank_stop_ok = true;
    bank_stop_calls = 0;
    bank_stop_pending = 3;
    ASSERT_TRUE(
        bank.RequestImport(ImportRequest(bank, 2, BANK_IMPORT_ALL, {}, BANK_CONFIRM_REPLACE)));
    EXPECT_EQ(RunBank(bank), BANK_OK);
    EXPECT_EQ(bank_stop_pending, 0u);
    EXPECT_GE(bank_stop_calls, 4u);  // asked again on each pass until answered
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 1);
    EXPECT_NE(SampleId("/new.wav"), 0u);
}
TEST_F(SfzLoaderTest, ProjectNewWaitsForAPendingVoiceStop) {
    project_stop_allowed = true;
    ASSERT_TRUE(Load(0));
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    project_stop_pending = 3;
    ASSERT_TRUE(session.Request(ProjectRequest(5000, PROJECT_NEW)));
    RunProject(session, exchange, transport);
    EXPECT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_EQ(project_stop_pending, 0u);
    EXPECT_NE(session.Current(), nullptr);
}
TEST_F(SfzLoaderTest, ClearSoundsWaitsForAPendingStopShowingBusy) {
    project_stop_allowed = true;
    ASSERT_TRUE(Load(0));
    WaveX::Sequencer::PatternExchange exchange;
    WaveX::Sequencer::SequencerTransport transport;
    transport.Init(48000, 48);
    MixerControlHandoff mixer;
    mixer.Init();
    WaveX::Storage::BankSession bank(
        memory_, pool_, io_.data(), io_.size(), {StopBankTest, PublishBankTest});
    WaveX::Storage::ProjectSession session(memory_,
                                           pool_,
                                           bank,
                                           exchange,
                                           mixer,
                                           io_.data(),
                                           io_.size(),
                                           {StopProjectTestVoices, PublishProjectTest});
    const uint8_t voices = SfzLoader::WorkingVoices()->Count();
    ASSERT_GT(voices, 0);
    auto clear = ProjectRequest(5100, PROJECT_CLEAR_SOUNDS);
    clear.flags = PROJECT_DISCARD_CHANGES;
    project_stop_pending = 1;
    EXPECT_FALSE(session.Request(clear));
    EXPECT_TRUE(session.Busy());
    EXPECT_EQ(session.Status().active_request_id, 5100u);
    EXPECT_EQ(session.Status().active_op, PROJECT_CLEAR_SOUNDS);  // the reply shows it busy
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), voices);
    // A competing job is refused while it waits.
    EXPECT_FALSE(session.Request(ProjectRequest(5101, PROJECT_SAVE_COPY, "During")));
    EXPECT_EQ(session.Status().active_request_id, 5100u);
    session.ReplySent();
    session.Pump();
    EXPECT_FALSE(session.Busy());
    EXPECT_EQ(session.Status().completed_request_id, 5100u);
    EXPECT_EQ(session.Status().completed_op, PROJECT_CLEAR_SOUNDS);
    EXPECT_EQ(session.Status().error, PROJECT_OK);
    EXPECT_TRUE(session.ReplyPending());
    EXPECT_EQ(SfzLoader::WorkingVoices()->Count(), 0);
}
