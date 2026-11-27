#include "storage/recording_save.hpp"

#include <gtest/gtest.h>

#include "fatfs_mock.h"

#include "storage/sample_file_job.hpp"
#include <vector>

using namespace WaveX;
using namespace WaveX::Protocol;
namespace {
struct RecordingSaveTest : testing::Test {
    Storage::RecordingSave job;
    std::vector<int16_t> pcm = std::vector<int16_t>(6000, 0);
    void SetUp() override { MockFatFS::Instance().Reset(); }
    void Finish() {
        for (unsigned i = 0; i < 100 && job.Busy(); ++i)
            job.Pump();
        ASSERT_FALSE(job.Busy());
    }
};
TEST_F(RecordingSaveTest, WritesStereoPcmAndPaddedNondestructiveTrim) {
    pcm[2000] = 1000;
    pcm[4001] = -1000;
    ASSERT_TRUE(job.Begin(1, "Stereo take", pcm.data(), 3000, 2));
    job.Pump();
    EXPECT_TRUE(job.Busy());
    EXPECT_EQ(MockFatFS::Instance().GetFile(job.Path()), nullptr);
    Finish();
    ASSERT_EQ(job.Error(), REC_OK);
    auto* wave = MockFatFS::Instance().GetFile(job.Path());
    ASSERT_NE(wave, nullptr);
    ASSERT_EQ(wave->size(), 44u + pcm.size() * 2);
    EXPECT_EQ(std::memcmp(wave->data() + 44, pcm.data(), pcm.size() * 2), 0);
    SampleFile::Document geometry;
    ASSERT_TRUE(Storage::ProbeSampleFile(job.Path(), geometry));
    EXPECT_EQ(geometry.sample.total_frames, 3000u);
    auto metadata = geometry.sample;
    ASSERT_EQ(Storage::ReadSampleSidecar(job.Path(), geometry, metadata),
              Storage::SampleSidecarResult::Loaded);
    EXPECT_EQ(metadata.start_frame, 520u);
    EXPECT_EQ(metadata.end_frame, 2481u);
    EXPECT_EQ(geometry.sample.channels, 2u);
    ASSERT_TRUE(job.Begin(2, "Stereo take", pcm.data(), 3000, 2));
    Finish();
    EXPECT_EQ(job.Error(), REC_EXISTS);
}
TEST_F(RecordingSaveTest, LongUserNameUsesShortExclusiveTransactionFiles) {
    const char* name = "HIL take 1790011998501251523 0";
    ASSERT_TRUE(job.Begin(0x1234, name, pcm.data(), 3000, 2));
    job.Pump();
    ASSERT_NE(MockFatFS::Instance().GetFile("/wavex/recordings/00001234.tmp"), nullptr);
    Finish();
    ASSERT_EQ(job.Error(), REC_OK);
    ASSERT_NE(
        MockFatFS::Instance().GetFile("/wavex/recordings/HIL take 1790011998501251523 0.wav.wxs"),
        nullptr);
    EXPECT_EQ(MockFatFS::Instance().GetFile("/wavex/recordings/00001234.tmp"), nullptr);
    EXPECT_EQ(MockFatFS::Instance().GetFile("/wavex/recordings/00001234.met"), nullptr);
}
// The WAV is published before its sidecar: a reset between the renames leaves a
// playable take, never a sidecar alone that blocks the name. A sidecar rename that
// fails takes the published WAV back out.
TEST_F(RecordingSaveTest, PublishesTheWavBeforeItsSidecar) {
    auto& fs = MockFatFS::Instance();
    ASSERT_TRUE(job.Begin(0x21, "Order", pcm.data(), 3000, 2));
    Finish();
    ASSERT_EQ(job.Error(), REC_OK);
    ASSERT_EQ(fs.renames.size(), 2u);
    EXPECT_EQ(fs.renames[0].second, "/wavex/recordings/Order.wav");
    EXPECT_EQ(fs.renames[1].second, "/wavex/recordings/Order.wav.wxs");
    ASSERT_TRUE(job.Begin(0x22, "Blocked", pcm.data(), 3000, 2));
    job.Pump();  // past the existence check
    fs.AddFile("/wavex/recordings/Blocked.wav.wxs", {1});
    Finish();
    EXPECT_EQ(job.Error(), REC_IO);
    EXPECT_EQ(fs.GetFile("/wavex/recordings/Blocked.wav"), nullptr);
    EXPECT_EQ(fs.GetFile("/wavex/recordings/00000022.tmp"), nullptr);
    EXPECT_EQ(fs.GetFile("/wavex/recordings/00000022.met"), nullptr);
}
TEST_F(RecordingSaveTest, SavesSilentOddMonoLengthWithoutTrimmingItAway) {
    ASSERT_TRUE(job.Begin(1, "Mono", pcm.data(), 3001, 1));
    Finish();
    ASSERT_EQ(job.Error(), REC_OK);
    EXPECT_EQ(job.Metadata().start_frame, 0u);
    EXPECT_EQ(job.Metadata().end_frame, 3001u);
    EXPECT_EQ(MockFatFS::Instance().GetFile(job.Path())->size(), 6046u);
}
TEST_F(RecordingSaveTest, RejectsInvalidNameAndNoCapture) {
    EXPECT_FALSE(job.Begin(1, "../bad", pcm.data(), 1, 1));
    EXPECT_EQ(job.Error(), REC_BAD_NAME);
    EXPECT_FALSE(job.Begin(1, "take", pcm.data(), 0, 1));
    EXPECT_EQ(job.Error(), REC_BAD_STATE);
}
TEST_F(RecordingSaveTest, WriteFailureLeavesTakeAndNoPublishedFile) {
    pcm[0] = 123;
    ASSERT_TRUE(job.Begin(1, "Retry", pcm.data(), 3000, 2));
    job.Pump();
    MockFatFS::Instance().write_limit = 10;
    Finish();
    EXPECT_EQ(job.Error(), REC_IO);
    EXPECT_EQ(MockFatFS::Instance().GetFile(job.Path()), nullptr);
    EXPECT_EQ(pcm[0], 123);
    MockFatFS::Instance().write_limit = -1;
    ASSERT_TRUE(job.Begin(2, "Retry", pcm.data(), 3000, 2));
    Finish();
    EXPECT_EQ(job.Error(), REC_OK);
}
TEST_F(RecordingSaveTest, StandalonePcmBeyondCaptureLimitColdReloadsNativeGeometryAndEdits) {
    constexpr uint32_t frames = 5760001;
    for (uint8_t channels: {1, 2}) {
        SCOPED_TRACE(channels);
        std::vector<int16_t> audio(size_t(frames) * channels);
        for (size_t i = 0; i < audio.size(); ++i)
            audio[i] = static_cast<int16_t>(static_cast<int>(i % 30000) - 15000);
        SampleMetadata metadata;
        metadata.sample_rate = channels == 1 ? 27700 : 44100;
        metadata.total_frames = frames;
        metadata.channels = channels;
        metadata.bits_per_sample = 16;
        metadata.start_frame = 123;
        metadata.end_frame = frames - 99;
        metadata.loop_start = 456;
        metadata.loop_end = frames - 500;
        metadata.loop_enabled = 1;
        metadata.gain_db_x10 = -32;
        metadata.channel_mode = channels == 1 ? SAMPLE_CH_AS_RECORDED : SAMPLE_CH_RIGHT;
        EXPECT_FALSE(job.Begin(channels, "Capture", audio.data(), frames, channels));
        ASSERT_TRUE(job.BeginSample(
            channels, channels == 1 ? "Long mono" : "Long stereo", audio.data(), metadata));
        for (unsigned i = 0; i < 10000 && job.Busy(); ++i)
            job.Pump();
        ASSERT_FALSE(job.Busy());
        ASSERT_EQ(job.Error(), REC_OK);
        const auto* wave = MockFatFS::Instance().GetFile(job.Path());
        ASSERT_NE(wave, nullptr);
        EXPECT_EQ(wave->size(), 44u + audio.size() * 2u);
        EXPECT_EQ(std::memcmp(wave->data() + 44, audio.data(), audio.size() * 2), 0);
        // A cold file probe and sidecar read own no capture/session state.
        SampleFile::Document loaded;
        ASSERT_TRUE(Storage::ProbeSampleFile(job.Path(), loaded));
        auto restored = loaded.sample;
        ASSERT_EQ(Storage::ReadSampleSidecar(job.Path(), loaded, restored),
                  Storage::SampleSidecarResult::Loaded);
        EXPECT_EQ(restored.total_frames, frames);
        EXPECT_EQ(restored.sample_rate, metadata.sample_rate);
        EXPECT_EQ(restored.channels, channels);
        EXPECT_EQ(restored.start_frame, 123u);
        EXPECT_EQ(restored.loop_start, 456u);
        EXPECT_EQ(restored.loop_end, frames - 500);
        EXPECT_EQ(restored.gain_db_x10, -32);
        EXPECT_EQ(restored.channel_mode, metadata.channel_mode);
    }
}
TEST_F(RecordingSaveTest, RejectsOverflowingWavGeometryBeforeFilesystemWork) {
    SampleMetadata metadata;
    metadata.sample_rate = 48000;
    metadata.total_frames = UINT32_MAX;
    metadata.channels = 2;
    metadata.bits_per_sample = 16;
    EXPECT_FALSE(job.BeginSample(1, "Overflow", pcm.data(), metadata));
    EXPECT_FALSE(job.Busy());
    metadata.total_frames = 100;
    metadata.sample_rate = UINT32_MAX;
    EXPECT_FALSE(job.BeginSample(2, "Rate overflow", pcm.data(), metadata));
    EXPECT_FALSE(job.Busy());
}
}  // namespace
