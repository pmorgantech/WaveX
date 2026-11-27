#include "storage/sample_file_job.hpp"

#include <gtest/gtest.h>

#include "fatfs_mock.h"

#include "audio/mu_law.hpp"
#include "audio/rom_samples.hpp"
#include <cstdlib>

namespace {
using namespace WaveX;
using namespace WaveX::Protocol;
class SampleFileJobTest : public ::testing::Test {
   protected:
    Storage::SampleFileJob job;
    SampleFile::Document geometry;
    void SetUp() override {
        auto& fs = MockFatFS::Instance();
        fs.Reset();
        std::vector<uint8_t> wave(44 + 20000);
        std::memcpy(wave.data(), "RIFF", 4);
        std::memcpy(wave.data() + 8, "WAVEfmt ", 8);
        Wxcf::detail::WriteU32LE(wave.data() + 4, static_cast<uint32_t>(wave.size() - 8));
        Wxcf::detail::WriteU32LE(wave.data() + 16, 16);
        Wxcf::detail::WriteU16LE(wave.data() + 20, 1);
        Wxcf::detail::WriteU16LE(wave.data() + 22, 2);
        Wxcf::detail::WriteU32LE(wave.data() + 24, 48000);
        Wxcf::detail::WriteU32LE(wave.data() + 28, 192000);
        Wxcf::detail::WriteU16LE(wave.data() + 32, 4);
        Wxcf::detail::WriteU16LE(wave.data() + 34, 16);
        std::memcpy(wave.data() + 36, "data", 4);
        Wxcf::detail::WriteU32LE(wave.data() + 40, 20000);
        for (size_t i = 44; i < wave.size(); ++i)
            wave[i] = static_cast<uint8_t>(i);
        fs.AddFile("/samples/source.wav", wave);
        ASSERT_TRUE(Storage::ProbeSampleFile("/samples/source.wav", geometry));
        geometry.sample.sample_id = 1234;
        geometry.sample.start_frame = 50;
        geometry.sample.loop_start = 70;
        geometry.sample.loop_end = 4000;
        geometry.sample.end_frame = 4500;
        geometry.sample.gain_db_x10 = -75;
    }
    void TearDown() override { job.Cancel(); }
    void Begin(uint8_t op = SAMPLE_FILE_SAVE, uint32_t id = 1, uint8_t flags = 0) {
        SampleFileOpMessage request;
        request.request_id = id;
        request.op = op;
        request.sample_id = 1234;
        request.reserved = flags;
        std::strcpy(request.name, "Copy");
        ASSERT_TRUE(job.Begin(request, "/samples/source.wav", geometry.sample));
    }
    uint8_t Complete() {
        for (unsigned i = 0; i < 100 && job.Busy(); ++i)
            job.Pump();
        EXPECT_FALSE(job.Busy());
        return job.Error();
    }
};
TEST_F(SampleFileJobTest, SaveRestoreAndBackupRecovery) {
    Begin();
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    auto restored = geometry.sample;
    restored.start_frame = 0;
    ASSERT_EQ(Storage::ReadSampleSidecar("/samples/source.wav", geometry, restored),
              Storage::SampleSidecarResult::Loaded);
    EXPECT_EQ(restored.start_frame, 50u);
    EXPECT_EQ(restored.gain_db_x10, -75);
    geometry.sample.start_frame = 60;
    Begin(SAMPLE_FILE_SAVE, 2);
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    auto& fs = MockFatFS::Instance();
    ASSERT_NE(fs.GetFile("/samples/source.wav.wxs.bak"), nullptr);
    fs.RemoveFile("/samples/source.wav.wxs");  // reset between replacement renames
    ASSERT_EQ(Storage::ReadSampleSidecar("/samples/source.wav", geometry, restored),
              Storage::SampleSidecarResult::Loaded);
    EXPECT_EQ(restored.start_frame, 50u);
    Begin(SAMPLE_FILE_SAVE, 3);
    EXPECT_EQ(Complete(), SAMPLE_FILE_OK);
}
TEST_F(SampleFileJobTest, CopyYieldsAndPublishesIndependentAudioAndSidecar) {
    Begin(SAMPLE_FILE_COPY);
    job.Pump();
    job.Pump();
    job.Pump();
    ASSERT_TRUE(job.Busy());
    auto& fs = MockFatFS::Instance();
    EXPECT_EQ(fs.GetFile("/samples/Copy.wav"), nullptr);
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    ASSERT_NE(fs.GetFile("/samples/Copy.wav"), nullptr);
    EXPECT_EQ(*fs.GetFile("/samples/Copy.wav"), *fs.GetFile("/samples/source.wav"));
    SampleMetadata restored = geometry.sample;
    ASSERT_EQ(Storage::ReadSampleSidecar("/samples/Copy.wav", geometry, restored),
              Storage::SampleSidecarResult::Loaded);
    EXPECT_EQ(restored.start_frame, 50u);
    Begin(SAMPLE_FILE_COPY, 2);
    EXPECT_EQ(Complete(), SAMPLE_FILE_EXISTS);
}
// The WAV is published before its sidecar: a reset between the renames leaves a
// playable WAV, not a sidecar that blocks the name; a failed sidecar rename takes
// the published WAV back out.
TEST_F(SampleFileJobTest, CopyPublishesTheWavBeforeItsSidecar) {
    auto& fs = MockFatFS::Instance();
    Begin(SAMPLE_FILE_COPY);
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    ASSERT_EQ(fs.renames.size(), 2u);
    EXPECT_EQ(fs.renames[0].second, "/samples/Copy.wav");
    EXPECT_EQ(fs.renames[1].second, "/samples/Copy.wav.wxs");
    fs.renames.clear();
    SampleFileOpMessage request;
    request.request_id = 7;
    request.op = SAMPLE_FILE_COPY;
    request.sample_id = 1234;
    std::strcpy(request.name, "Late");
    ASSERT_TRUE(job.Begin(request, "/samples/source.wav", geometry.sample));
    for (unsigned i = 0; i < 100 && job.Busy() && !fs.GetFile("/samples/Late.wav-00000007.tmp");
         ++i)
        job.Pump();  // past the existence preflight
    ASSERT_TRUE(job.Busy());
    fs.AddFile("/samples/Late.wav.wxs", {1});  // the sidecar rename now fails
    EXPECT_EQ(Complete(), SAMPLE_FILE_IO);
    EXPECT_EQ(fs.GetFile("/samples/Late.wav"), nullptr);
    EXPECT_EQ(fs.GetFile("/samples/Late.wav-00000007.tmp"), nullptr);
    EXPECT_EQ(fs.GetFile("/samples/Late.wav.wxs-00000007.tmp"), nullptr);
}

TEST_F(SampleFileJobTest, EiiPreparationNormalizesSelectedStereoRangeAndRetainsSourceRate) {
    auto& fs = MockFatFS::Instance();
    auto* source = fs.MutableFile("/samples/source.wav");
    // A louder frame outside the trim must not lower the prepared region's level.
    for (size_t frame = 0; frame < 5000; ++frame) {
        const int16_t left = frame < 50 ? 30000 : 1000;
        const int16_t right = frame < 50 ? -30000 : -250;
        std::memcpy(source->data() + 44 + frame * 4, &left, 2);
        std::memcpy(source->data() + 46 + frame * 4, &right, 2);
    }
    const auto original = *source;
    geometry.sample.flags = SAMPLE_META_RESIDENT | SAMPLE_META_PINNED;
    Begin(SAMPLE_FILE_RENDER_TRIM_GAIN, 1, SAMPLE_FILE_FLAG_EII_PREPARE);
    // EII normalization overrides saved attenuation even through a GAIN request.
    for (unsigned i = 0; job.Busy() && i < 150; ++i) {
        job.Pump();
        job.ObserveStep(480u * 2500u, 480u);
    }
    ASSERT_FALSE(job.Busy());
    ASSERT_EQ(job.Error(), SAMPLE_FILE_OK);
    EXPECT_EQ(*fs.GetFile("/samples/source.wav"), original);
    const auto* output = fs.GetFile("/samples/Copy.wav");
    ASSERT_NE(output, nullptr);
    ASSERT_EQ(output->size(), 44u + 4450u * 4u);
    EXPECT_EQ(Wxcf::detail::ReadU32LE(output->data() + 24), 48000u);
    for (size_t offset = 44; offset < output->size(); offset += 4) {
        int16_t left, right;
        std::memcpy(&left, output->data() + offset, 2);
        std::memcpy(&right, output->data() + offset + 2, 2);
        ASSERT_EQ(left, 32124);          // largest positive mu-law code, not linear PCM max
        ASSERT_NEAR(right, -8192, 256);  // one stereo-linked gain, not per-channel peaks
        ASSERT_EQ(Audio::MuLaw::Decode(Audio::MuLaw::Encode(right)), right);
    }
    SampleFile::Document file;
    ASSERT_TRUE(Storage::ProbeSampleFile("/samples/Copy.wav", file));
    auto metadata = file.sample;
    ASSERT_EQ(Storage::ReadSampleSidecar("/samples/Copy.wav", file, metadata),
              Storage::SampleSidecarResult::Loaded);
    EXPECT_EQ(metadata.flags, SAMPLE_META_EII_PREPARED);
    EXPECT_EQ(metadata.bits_per_sample, 16);
    EXPECT_EQ(metadata.gain_db_x10, 0);
    EXPECT_EQ(metadata.total_frames, 4450u);
    EXPECT_EQ(metadata.start_frame, 0u);
    EXPECT_EQ(metadata.fade_in_ms, geometry.sample.fade_in_ms);
}

TEST_F(SampleFileJobTest, EiiPreparationScansWholeFileBeforeQuantizingAndKeepsSilence) {
    auto& fs = MockFatFS::Instance();
    auto* source = fs.MutableFile("/samples/source.wav");
    std::fill(source->begin() + 44, source->end(), uint8_t(0));
    const int16_t first = 100, last = -1000;
    std::memcpy(source->data() + 44, &first, 2);
    std::memcpy(source->data() + source->size() - 2, &last, 2);
    Begin(SAMPLE_FILE_COPY, 1, SAMPLE_FILE_FLAG_EII_PREPARE);
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    const auto* output = fs.GetFile("/samples/Copy.wav");
    int16_t low, peak;
    std::memcpy(&low, output->data() + 44, 2);
    std::memcpy(&peak, output->data() + output->size() - 2, 2);
    EXPECT_NEAR(low, 3277, 128);
    EXPECT_EQ(peak, -32124);
    EXPECT_TRUE(std::all_of(
        output->begin() + 46, output->end() - 2, [](uint8_t byte) { return byte == 0; }));
    fs.RemoveFile("/samples/Copy.wav");
    fs.RemoveFile("/samples/Copy.wav.wxs");
    source = fs.MutableFile("/samples/source.wav");
    std::fill(source->begin() + 44, source->end(), uint8_t(0));
    Begin(SAMPLE_FILE_COPY, 2, SAMPLE_FILE_FLAG_EII_PREPARE);
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    output = fs.GetFile("/samples/Copy.wav");
    EXPECT_TRUE(
        std::all_of(output->begin() + 44, output->end(), [](uint8_t byte) { return byte == 0; }));
}

TEST_F(SampleFileJobTest, EiiPreparationFailureAndCancellationNeverPublishOrModifySource) {
    const auto source = *MockFatFS::Instance().GetFile("/samples/source.wav");
    Begin(SAMPLE_FILE_COPY, 1, SAMPLE_FILE_FLAG_EII_PREPARE);
    job.Pump();
    job.Pump();
    job.Pump();  // peak scan; cancellation must still own no published output
    job.Cancel();
    EXPECT_EQ(job.Error(), SAMPLE_FILE_CANCELLED);
    EXPECT_EQ(MockFatFS::Instance().GetFile("/samples/Copy.wav"), nullptr);
    Begin(SAMPLE_FILE_COPY, 2, SAMPLE_FILE_FLAG_EII_PREPARE);
    MockFatFS::Instance().write_limit = 100;
    EXPECT_EQ(Complete(), SAMPLE_FILE_IO);
    EXPECT_EQ(MockFatFS::Instance().GetFile("/samples/Copy.wav"), nullptr);
    EXPECT_EQ(MockFatFS::Instance().GetFile("/samples/Copy.wav.wxs"), nullptr);
    EXPECT_EQ(*MockFatFS::Instance().GetFile("/samples/source.wav"), source);
}
TEST_F(SampleFileJobTest, RenderChunkAdaptsToMeasuredStepCost) {
    Begin(SAMPLE_FILE_RENDER_TRIM);
    EXPECT_EQ(job.ChunkBytes(), 4096u);
    job.ObserveStep(480u * 2500u, 480u);
    EXPECT_EQ(job.ChunkBytes(), 2048u);
    EXPECT_EQ(job.BudgetOverruns(), 1u);
    EXPECT_EQ(job.MaxStepCycles(), 480u * 2500u);
    for (unsigned i = 0; i < 8; ++i)
        job.ObserveStep(480u * 500u, 480u);
    EXPECT_EQ(job.ChunkBytes(), 4096u);
    for (unsigned i = 0; i < 8; ++i)
        job.ObserveStep(480u * 2500u, 480u);
    EXPECT_EQ(job.ChunkBytes(), 512u);
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    EXPECT_EQ(MockFatFS::Instance().GetFile("/samples/Copy.wav")->size(), 44u + (4500u - 50u) * 4u);
    // Closing/publication may be the slowest step; retain terminal feedback.
    job.ObserveStep(480u * 9000u, 480u);
    EXPECT_EQ(job.MaxStepCycles(), 480u * 9000u);
    Begin(SAMPLE_FILE_RENDER_TRIM, 2);
    EXPECT_EQ(job.ChunkBytes(), 4096u);
    EXPECT_EQ(job.BudgetOverruns(), 0u);
}
TEST_F(SampleFileJobTest, RenderTrimWritesSelectedPcmAndRebasedSidecar) {
    geometry.sample.loop_enabled = 1;
    const auto source = *MockFatFS::Instance().GetFile("/samples/source.wav");
    Begin(SAMPLE_FILE_RENDER_TRIM);
    job.Pump();
    job.Pump();
    EXPECT_EQ(MockFatFS::Instance().GetFile("/samples/Copy.wav"), nullptr);
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    const auto* rendered = MockFatFS::Instance().GetFile("/samples/Copy.wav");
    ASSERT_NE(rendered, nullptr);
    ASSERT_EQ(rendered->size(), 44u + (4500u - 50u) * 4u);
    EXPECT_EQ(Wxcf::detail::ReadU32LE(rendered->data() + 40), (4500u - 50u) * 4u);
    EXPECT_TRUE(
        std::equal(rendered->begin() + 44, rendered->end(), source.begin() + 44 + 50u * 4u));
    EXPECT_EQ(*MockFatFS::Instance().GetFile("/samples/source.wav"), source);
    SampleFile::Document output;
    ASSERT_TRUE(Storage::ProbeSampleFile("/samples/Copy.wav", output));
    auto restored = output.sample;
    ASSERT_EQ(Storage::ReadSampleSidecar("/samples/Copy.wav", output, restored),
              Storage::SampleSidecarResult::Loaded);
    EXPECT_EQ(restored.total_frames, 4450u);
    EXPECT_EQ(restored.start_frame, 0u);
    EXPECT_EQ(restored.end_frame, 4450u);
    EXPECT_EQ(restored.loop_start, 20u);
    EXPECT_EQ(restored.loop_end, 3950u);
    EXPECT_EQ(restored.gain_db_x10, -75);
}
TEST_F(SampleFileJobTest, RenderTrimFailureLeavesSourceAndNoPublishedOutput) {
    const auto source = *MockFatFS::Instance().GetFile("/samples/source.wav");
    Begin(SAMPLE_FILE_RENDER_TRIM);
    MockFatFS::Instance().write_limit = 100;
    EXPECT_EQ(Complete(), SAMPLE_FILE_IO);
    EXPECT_EQ(MockFatFS::Instance().GetFile("/samples/Copy.wav"), nullptr);
    EXPECT_EQ(MockFatFS::Instance().GetFile("/samples/Copy.wav-00000001.tmp"), nullptr);
    EXPECT_EQ(*MockFatFS::Instance().GetFile("/samples/source.wav"), source);
}
TEST_F(SampleFileJobTest, RenderLoopPrintsStereoSeamAcrossAdaptiveChunks) {
    auto& fs = MockFatFS::Instance();
    auto* wave = fs.MutableFile("/samples/source.wav");
    for (uint32_t frame = 0; frame < 5000; ++frame) {
        const int16_t left = static_cast<int16_t>(frame * 5);
        const int16_t right = static_cast<int16_t>(-int32_t(frame) * 3);
        std::memcpy(wave->data() + 44 + frame * 4, &left, 2);
        std::memcpy(wave->data() + 46 + frame * 4, &right, 2);
    }
    const auto original = *wave;
    geometry.sample.loop_enabled = 1;
    geometry.sample.loop_crossfade_ms = 20;  // 960 source frames
    geometry.sample.fade_in_ms = 20;
    geometry.sample.fade_out_ms = 40;
    geometry.sample.channel_mode = SAMPLE_CH_RIGHT;
    Begin(SAMPLE_FILE_RENDER_LOOP);
    for (unsigned i = 0; i < 100 && job.Busy(); ++i) {
        job.Pump();
        job.ObserveStep(480u * 2500u, 480u);
    }
    ASSERT_FALSE(job.Busy());
    ASSERT_EQ(job.Error(), SAMPLE_FILE_OK);
    const auto* rendered = fs.GetFile("/samples/Copy.wav");
    ASSERT_NE(rendered, nullptr);
    constexpr uint32_t first = 70 + 960, count = 4000 - first;
    ASSERT_EQ(rendered->size(), 44u + count * 4u);
    for (uint32_t frame = 0; frame < count; ++frame) {
        const uint32_t source = first + frame;
        double position = source;
        if (source >= 4000 - 960) {
            const uint32_t offset = source - (4000 - 960);
            const double weight = double(offset) / 959;
            position = source * (1.0 - weight) + (70 + offset) * weight;
        }
        int16_t left = 0, right = 0;
        std::memcpy(&left, rendered->data() + 44 + frame * 4, 2);
        std::memcpy(&right, rendered->data() + 46 + frame * 4, 2);
        EXPECT_NEAR(left, position * 5, 2);
        EXPECT_NEAR(right, position * -3, 2);
    }
    SampleFile::Document output;
    ASSERT_TRUE(Storage::ProbeSampleFile("/samples/Copy.wav", output));
    auto restored = output.sample;
    ASSERT_EQ(Storage::ReadSampleSidecar("/samples/Copy.wav", output, restored),
              Storage::SampleSidecarResult::Loaded);
    EXPECT_EQ(restored.total_frames, count);
    EXPECT_EQ(restored.loop_enabled, 1);
    EXPECT_EQ(restored.start_frame, 0u);
    EXPECT_EQ(restored.loop_start, 0u);
    EXPECT_EQ(restored.end_frame, count);
    EXPECT_EQ(restored.loop_end, count);
    EXPECT_EQ(restored.loop_crossfade_ms, 0u);
    EXPECT_EQ(restored.fade_in_ms, 0u);
    EXPECT_EQ(restored.fade_out_ms, 0u);
    EXPECT_EQ(restored.gain_db_x10, -75);
    EXPECT_EQ(restored.channel_mode, SAMPLE_CH_RIGHT);
    EXPECT_EQ(*fs.GetFile("/samples/source.wav"), original);
}
TEST_F(SampleFileJobTest, RenderLoopWithoutCrossfadeCopiesOnlyLoopFrames) {
    geometry.sample.loop_enabled = 1;
    const auto original = *MockFatFS::Instance().GetFile("/samples/source.wav");
    Begin(SAMPLE_FILE_RENDER_LOOP);
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    const auto* rendered = MockFatFS::Instance().GetFile("/samples/Copy.wav");
    ASSERT_NE(rendered, nullptr);
    ASSERT_EQ(rendered->size(), 44u + (4000u - 70u) * 4u);
    EXPECT_TRUE(
        std::equal(rendered->begin() + 44, rendered->end(), original.begin() + 44 + 70 * 4));
}
TEST_F(SampleFileJobTest, RenderMonoLoopClampsOverlapAndPreservesExactEndpoints) {
    auto& fs = MockFatFS::Instance();
    auto* wave = fs.MutableFile("/samples/source.wav");
    Wxcf::detail::WriteU16LE(wave->data() + 22, 1);
    Wxcf::detail::WriteU32LE(wave->data() + 28, 96000);
    Wxcf::detail::WriteU16LE(wave->data() + 32, 2);
    for (uint32_t frame = 100; frame < 700; ++frame) {
        const int16_t value = frame < 400 ? 32767 : -32768;
        std::memcpy(wave->data() + 44 + frame * 2, &value, 2);
    }
    ASSERT_TRUE(Storage::ProbeSampleFile("/samples/source.wav", geometry));
    geometry.sample.loop_enabled = 1;
    geometry.sample.loop_start = 100;
    geometry.sample.loop_end = 700;
    geometry.sample.loop_crossfade_ms = 20;  // capped to half the 600-frame loop
    Begin(SAMPLE_FILE_RENDER_LOOP);
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    const auto* rendered = fs.GetFile("/samples/Copy.wav");
    ASSERT_NE(rendered, nullptr);
    ASSERT_EQ(rendered->size(), 44u + 300u * 2u);
    int16_t first = 0, last = 0;
    std::memcpy(&first, rendered->data() + 44, 2);
    std::memcpy(&last, rendered->data() + 44 + 299 * 2, 2);
    EXPECT_EQ(first, -32768);
    EXPECT_EQ(last, 32767);
}
TEST_F(SampleFileJobTest, RenderLoopRejectsDisabledAndShortLoopsBeforeCreatingOutput) {
    Begin(SAMPLE_FILE_RENDER_LOOP);
    EXPECT_EQ(Complete(), SAMPLE_FILE_BAD_SAMPLE);
    geometry.sample.loop_enabled = 1;
    geometry.sample.loop_end = geometry.sample.loop_start + 255;
    Begin(SAMPLE_FILE_RENDER_LOOP, 2);
    EXPECT_EQ(Complete(), SAMPLE_FILE_BAD_SAMPLE);
    EXPECT_EQ(MockFatFS::Instance().GetFile("/samples/Copy.wav"), nullptr);
    EXPECT_EQ(MockFatFS::Instance().GetFile("/samples/Copy.wav-00000002.tmp"), nullptr);
}
TEST_F(SampleFileJobTest, RenderLoopRejectsPcm24BeforeCreatingOutput) {
    auto& fs = MockFatFS::Instance();
    auto* wave = fs.MutableFile("/samples/source.wav");
    wave->resize(44 + 19998);  // complete stereo PCM24 frames
    Wxcf::detail::WriteU32LE(wave->data() + 4, static_cast<uint32_t>(wave->size() - 8));
    Wxcf::detail::WriteU32LE(wave->data() + 28, 288000);
    Wxcf::detail::WriteU16LE(wave->data() + 32, 6);
    Wxcf::detail::WriteU16LE(wave->data() + 34, 24);
    Wxcf::detail::WriteU32LE(wave->data() + 40, 19998);
    ASSERT_TRUE(Storage::ProbeSampleFile("/samples/source.wav", geometry));
    geometry.sample.loop_enabled = 1;
    Begin(SAMPLE_FILE_RENDER_LOOP);
    EXPECT_EQ(Complete(), SAMPLE_FILE_BAD_SAMPLE);
    EXPECT_EQ(fs.GetFile("/samples/Copy.wav"), nullptr);
    EXPECT_EQ(fs.GetFile("/samples/Copy.wav-00000001.tmp"), nullptr);
}
TEST_F(SampleFileJobTest, CancelLoopRenderRemovesOwnedTemporaryAndRetainsSource) {
    auto& fs = MockFatFS::Instance();
    const auto original = *fs.GetFile("/samples/source.wav");
    geometry.sample.loop_enabled = 1;
    geometry.sample.loop_crossfade_ms = 20;
    Begin(SAMPLE_FILE_RENDER_LOOP);
    for (unsigned i = 0; i < 4; ++i)
        job.Pump();
    ASSERT_TRUE(job.Busy());
    ASSERT_NE(fs.GetFile("/samples/Copy.wav-00000001.tmp"), nullptr);
    job.Cancel();
    EXPECT_EQ(job.Error(), SAMPLE_FILE_CANCELLED);
    EXPECT_EQ(fs.GetFile("/samples/Copy.wav"), nullptr);
    EXPECT_EQ(fs.GetFile("/samples/Copy.wav-00000001.tmp"), nullptr);
    EXPECT_EQ(*fs.GetFile("/samples/source.wav"), original);
}
TEST_F(SampleFileJobTest, RenderGainPrintsPcmAndClearsGainButKeepsRegion) {
    geometry.sample.gain_db_x10 = -60;
    const auto source = *MockFatFS::Instance().GetFile("/samples/source.wav");
    Begin(SAMPLE_FILE_RENDER_GAIN);
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    const auto* rendered = MockFatFS::Instance().GetFile("/samples/Copy.wav");
    ASSERT_NE(rendered, nullptr);
    ASSERT_EQ(rendered->size(), source.size());
    for (size_t i = 44; i < 64; i += 2) {
        int16_t before = 0, after = 0;
        std::memcpy(&before, source.data() + i, 2);
        std::memcpy(&after, rendered->data() + i, 2);
        EXPECT_NEAR(after, before * 0.50118723, 2.0);
    }
    SampleFile::Document output;
    ASSERT_TRUE(Storage::ProbeSampleFile("/samples/Copy.wav", output));
    auto restored = output.sample;
    ASSERT_EQ(Storage::ReadSampleSidecar("/samples/Copy.wav", output, restored),
              Storage::SampleSidecarResult::Loaded);
    EXPECT_EQ(restored.gain_db_x10, 0);
    EXPECT_EQ(restored.start_frame, 50u);
    EXPECT_EQ(restored.end_frame, 4500u);
    EXPECT_EQ(*MockFatFS::Instance().GetFile("/samples/source.wav"), source);
}
TEST_F(SampleFileJobTest, NormalizeScansBeforePublishingAndWritesFullScalePcm) {
    auto& fs = MockFatFS::Instance();
    auto* source = fs.MutableFile("/samples/source.wav");
    ASSERT_NE(source, nullptr);
    for (size_t i = 44; i < source->size(); i += 2) {
        const int16_t value = ((i / 2) & 1u) ? -1000 : 1000;
        std::memcpy(source->data() + i, &value, 2);
    }
    const auto original = *source;
    Begin(SAMPLE_FILE_RENDER_NORMALIZE);
    job.Pump();
    job.Pump();
    job.Pump();
    EXPECT_EQ(fs.GetFile("/samples/Copy.wav"), nullptr);
    EXPECT_GT(job.Progress(), 0u);
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    const auto* rendered = fs.GetFile("/samples/Copy.wav");
    ASSERT_NE(rendered, nullptr);
    ASSERT_EQ(rendered->size(), original.size());
    for (size_t i = 44; i < 60; i += 2) {
        int16_t value = 0;
        std::memcpy(&value, rendered->data() + i, 2);
        EXPECT_NEAR(std::abs(value), 32767, 2);
    }
    SampleFile::Document output;
    ASSERT_TRUE(Storage::ProbeSampleFile("/samples/Copy.wav", output));
    auto restored = output.sample;
    ASSERT_EQ(Storage::ReadSampleSidecar("/samples/Copy.wav", output, restored),
              Storage::SampleSidecarResult::Loaded);
    EXPECT_EQ(restored.gain_db_x10, 0);
    EXPECT_EQ(restored.start_frame, 50u);
    EXPECT_EQ(*fs.GetFile("/samples/source.wav"), original);
}
TEST_F(SampleFileJobTest, FadePrintUsesSavedRegionAndClearsOnlyPrintedFadeMetadata) {
    auto& fs = MockFatFS::Instance();
    auto* source = fs.MutableFile("/samples/source.wav");
    ASSERT_NE(source, nullptr);
    for (size_t i = 44; i < source->size(); i += 2) {
        const int16_t value = 10000;
        std::memcpy(source->data() + i, &value, 2);
    }
    const auto original = *source;
    geometry.sample.fade_in_ms = 1;
    geometry.sample.fade_out_ms = 1;
    Begin(SAMPLE_FILE_COPY, 1, SAMPLE_FILE_FLAG_PRINT_FADES);
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    const auto* rendered = fs.GetFile("/samples/Copy.wav");
    ASSERT_NE(rendered, nullptr);
    auto sample_at = [&](uint32_t frame) {
        int16_t value = 0;
        std::memcpy(&value, rendered->data() + 44 + frame * 4, 2);
        return value;
    };
    EXPECT_EQ(sample_at(49), 10000);
    EXPECT_EQ(sample_at(50), 0);
    EXPECT_GT(sample_at(51), 0);
    EXPECT_NEAR(sample_at(100), 10000, 2);
    EXPECT_EQ(sample_at(4499), 0);
    EXPECT_EQ(sample_at(4500), 10000);
    EXPECT_EQ(*fs.GetFile("/samples/source.wav"), original);
    SampleFile::Document output;
    ASSERT_TRUE(Storage::ProbeSampleFile("/samples/Copy.wav", output));
    auto restored = output.sample;
    ASSERT_EQ(Storage::ReadSampleSidecar("/samples/Copy.wav", output, restored),
              Storage::SampleSidecarResult::Loaded);
    EXPECT_EQ(restored.fade_in_ms, 0);
    EXPECT_EQ(restored.fade_out_ms, 0);
    EXPECT_EQ(restored.gain_db_x10, -75);
    EXPECT_EQ(restored.start_frame, 50u);
}
TEST_F(SampleFileJobTest, FadePrintRejectsActiveLoopCrossfadeBeforeOutput) {
    geometry.sample.loop_enabled = 1;
    geometry.sample.loop_crossfade_ms = 5;
    Begin(SAMPLE_FILE_COPY, 1, SAMPLE_FILE_FLAG_PRINT_FADES);
    EXPECT_EQ(Complete(), SAMPLE_FILE_BAD_SAMPLE);
    EXPECT_EQ(MockFatFS::Instance().GetFile("/samples/Copy.wav"), nullptr);
}
TEST_F(SampleFileJobTest, ReverseTrimReordersFramesAndMirrorsLoopAndFades) {
    auto& fs = MockFatFS::Instance();
    auto* source = fs.MutableFile("/samples/source.wav");
    ASSERT_NE(source, nullptr);
    for (uint32_t frame = 0; frame < 5000; ++frame) {
        const int16_t left = static_cast<int16_t>(frame);
        const int16_t right = -left;
        std::memcpy(source->data() + 44 + frame * 4, &left, 2);
        std::memcpy(source->data() + 46 + frame * 4, &right, 2);
    }
    const auto original = *source;
    geometry.sample.loop_enabled = 1;
    geometry.sample.fade_in_ms = 10;
    geometry.sample.fade_out_ms = 20;
    Begin(SAMPLE_FILE_RENDER_TRIM, 1, SAMPLE_FILE_FLAG_REVERSE);
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    const auto* rendered = fs.GetFile("/samples/Copy.wav");
    ASSERT_NE(rendered, nullptr);
    ASSERT_EQ(rendered->size(), 44u + 4450u * 4u);
    for (uint32_t frame: {0u, 1023u, 1024u, 4449u}) {
        const uint32_t original_frame = 4499u - frame;
        EXPECT_EQ(
            std::memcmp(
                rendered->data() + 44 + frame * 4, original.data() + 44 + original_frame * 4, 4),
            0);
    }
    SampleFile::Document output;
    ASSERT_TRUE(Storage::ProbeSampleFile("/samples/Copy.wav", output));
    auto restored = output.sample;
    ASSERT_EQ(Storage::ReadSampleSidecar("/samples/Copy.wav", output, restored),
              Storage::SampleSidecarResult::Loaded);
    EXPECT_EQ(restored.loop_start, 500u);
    EXPECT_EQ(restored.loop_end, 4430u);
    EXPECT_EQ(restored.fade_in_ms, 20u);
    EXPECT_EQ(restored.fade_out_ms, 10u);
    EXPECT_EQ(*fs.GetFile("/samples/source.wav"), original);
}
TEST_F(SampleFileJobTest, ReversePreservesStereoPcm24FrameGroupingAcrossBlocks) {
    auto& fs = MockFatFS::Instance();
    std::vector<uint8_t> wave(44 + 1000 * 6);
    std::memcpy(wave.data(), "RIFF", 4);
    Wxcf::detail::WriteU32LE(wave.data() + 4, static_cast<uint32_t>(wave.size() - 8));
    std::memcpy(wave.data() + 8, "WAVEfmt ", 8);
    Wxcf::detail::WriteU32LE(wave.data() + 16, 16);
    Wxcf::detail::WriteU16LE(wave.data() + 20, 1);
    Wxcf::detail::WriteU16LE(wave.data() + 22, 2);
    Wxcf::detail::WriteU32LE(wave.data() + 24, 48000);
    Wxcf::detail::WriteU32LE(wave.data() + 28, 288000);
    Wxcf::detail::WriteU16LE(wave.data() + 32, 6);
    Wxcf::detail::WriteU16LE(wave.data() + 34, 24);
    std::memcpy(wave.data() + 36, "data", 4);
    Wxcf::detail::WriteU32LE(wave.data() + 40, 6000);
    for (uint32_t frame = 0; frame < 1000; ++frame)
        for (uint32_t byte = 0; byte < 6; ++byte)
            wave[44 + frame * 6 + byte] = static_cast<uint8_t>((frame + byte * 37u) & 255u);
    fs.AddFile("/samples/source.wav", wave);
    ASSERT_TRUE(Storage::ProbeSampleFile("/samples/source.wav", geometry));
    geometry.sample.sample_id = 1234;
    Begin(SAMPLE_FILE_COPY, 1, SAMPLE_FILE_FLAG_REVERSE);
    // Vary the chunk while rendering six-byte frames; the minimum is rounded
    // to 510 bytes, and no channel bytes may move into an adjacent frame.
    for (unsigned i = 0; i < 100 && job.Busy(); ++i) {
        job.Pump();
        job.ObserveStep(480u * 2500u, 480u);
    }
    ASSERT_FALSE(job.Busy());
    ASSERT_EQ(job.Error(), SAMPLE_FILE_OK);
    const auto* rendered = fs.GetFile("/samples/Copy.wav");
    ASSERT_NE(rendered, nullptr);
    for (uint32_t frame = 0; frame < 1000; ++frame)
        EXPECT_EQ(std::memcmp(
                      rendered->data() + 44 + frame * 6, wave.data() + 44 + (999u - frame) * 6, 6),
                  0);
}
TEST_F(SampleFileJobTest, ReverseFullFileMirrorsUntrimmedRegionAndLoop) {
    geometry.sample.loop_enabled = 1;
    geometry.sample.fade_in_ms = 2;
    geometry.sample.fade_out_ms = 3;
    Begin(SAMPLE_FILE_COPY, 1, SAMPLE_FILE_FLAG_REVERSE);
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    SampleFile::Document output;
    ASSERT_TRUE(Storage::ProbeSampleFile("/samples/Copy.wav", output));
    auto restored = output.sample;
    ASSERT_EQ(Storage::ReadSampleSidecar("/samples/Copy.wav", output, restored),
              Storage::SampleSidecarResult::Loaded);
    EXPECT_EQ(restored.start_frame, 500u);
    EXPECT_EQ(restored.end_frame, 4950u);
    EXPECT_EQ(restored.loop_start, 1000u);
    EXPECT_EQ(restored.loop_end, 4930u);
    EXPECT_EQ(restored.fade_in_ms, 3u);
    EXPECT_EQ(restored.fade_out_ms, 2u);
}
TEST_F(SampleFileJobTest, WriteCloseRenameAndSpaceFailuresPreserveOldSave) {
    Begin();
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    auto& fs = MockFatFS::Instance();
    const auto saved = *fs.GetFile("/samples/source.wav.wxs");
    for (unsigned failure = 0; failure < 4; ++failure) {
        if (failure == 0)
            fs.write_limit = 10;
        if (failure == 1)
            fs.close_result = FR_DISK_ERR;
        if (failure == 2)
            fs.rename_result = FR_DISK_ERR;
        if (failure == 3)
            fs.free_clusters = 0;
        Begin(SAMPLE_FILE_SAVE, failure + 2);
        EXPECT_NE(Complete(), SAMPLE_FILE_OK);
        ASSERT_NE(fs.GetFile("/samples/source.wav.wxs"), nullptr);
        EXPECT_EQ(*fs.GetFile("/samples/source.wav.wxs"), saved);
        fs.write_limit = -1;
        fs.close_result = fs.rename_result = FR_OK;
        fs.free_clusters = 100000;
    }
}
TEST_F(SampleFileJobTest, CancellationAndUnownedTemporaryDoNotPublishOrDeleteOtherFiles) {
    auto& fs = MockFatFS::Instance();
    fs.AddFile("/samples/source.wav.wxs-00000001.tmp", {7});
    Begin();
    EXPECT_EQ(Complete(), SAMPLE_FILE_EXISTS);
    EXPECT_EQ(*fs.GetFile("/samples/source.wav.wxs-00000001.tmp"), std::vector<uint8_t>{7});
    Begin(SAMPLE_FILE_COPY, 2);
    job.Pump();
    job.Pump();
    job.Pump();
    job.Cancel();
    EXPECT_EQ(job.Error(), SAMPLE_FILE_CANCELLED);
    EXPECT_EQ(fs.GetFile("/samples/Copy.wav"), nullptr);
    EXPECT_EQ(fs.GetFile("/samples/Copy.wav-00000002.tmp"), nullptr);
}
TEST_F(SampleFileJobTest, ChangedWavAndMalformedSidecarAreRejected) {
    Begin();
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    auto& fs = MockFatFS::Instance();
    fs.MutableFile("/samples/source.wav.wxs")->pop_back();
    auto restored = geometry.sample;
    EXPECT_EQ(Storage::ReadSampleSidecar("/samples/source.wav", geometry, restored),
              Storage::SampleSidecarResult::Invalid);
    EXPECT_EQ(restored.start_frame, 50u);
    ++geometry.sample.sample_rate;
    Begin(SAMPLE_FILE_SAVE, 2);
    EXPECT_EQ(Complete(), SAMPLE_FILE_CHANGED);
}
// Stage 8b: a ROM waveform is read-only. Save, every render and an unknown spelling are
// refused; Save As copies the table to the card as an ordinary WAV plus sidecar.
TEST_F(SampleFileJobTest, RomWaveformIsReadOnlyButSaveAsCopiesItToTheCard) {
    namespace Rom = WaveX::Audio::RomWaveforms;
    const auto rom = AudioEngine::RomSamples::Document().sample;
    SampleFileOpMessage request;
    request.request_id = 70;
    request.sample_id = 1234;
    std::strcpy(request.name, "Saw copy");
    for (const uint8_t op: {SAMPLE_FILE_SAVE,
                            SAMPLE_FILE_RENDER_TRIM,
                            SAMPLE_FILE_RENDER_GAIN,
                            SAMPLE_FILE_RENDER_NORMALIZE,
                            SAMPLE_FILE_RENDER_LOOP}) {
        request.op = op;
        EXPECT_FALSE(job.Begin(request, "rom:/saw/o4", rom)) << int(op);
        EXPECT_EQ(job.Error(), SAMPLE_FILE_BAD_SAMPLE) << int(op);
    }
    request.op = SAMPLE_FILE_COPY;
    request.reserved = SAMPLE_FILE_FLAG_REVERSE;
    EXPECT_FALSE(job.Begin(request, "rom:/saw/o4", rom));
    request.reserved = 0;
    EXPECT_FALSE(job.Begin(request, "rom:/saw/o99", rom));
    EXPECT_EQ(job.Error(), SAMPLE_FILE_BAD_SAMPLE);
    ASSERT_TRUE(job.Begin(request, "rom:/saw/o4", rom));
    EXPECT_TRUE(job.RomSource());
    ASSERT_EQ(Complete(), SAMPLE_FILE_OK);
    auto& fs = MockFatFS::Instance();
    const auto* wave = fs.GetFile("0:/wavex/samples/Saw copy.wav");
    ASSERT_NE(wave, nullptr);
    ASSERT_EQ(wave->size(), 44u + Rom::kTableBytes);
    EXPECT_EQ(std::memcmp(wave->data(), "RIFF", 4), 0);
    EXPECT_EQ(
        std::memcmp(
            wave->data() + 44, Rom::Table(Rom::TableIndex(Rom::Wave::Saw, 4)), Rom::kTableBytes),
        0);
    EXPECT_NE(fs.GetFile("0:/wavex/samples/Saw copy.wav.wxs"), nullptr);
    SampleFile::Document copy;
    ASSERT_TRUE(Storage::ProbeSampleFile("0:/wavex/samples/Saw copy.wav", copy));
    EXPECT_EQ(copy.sample.sample_rate, Rom::kSampleRateHz);
    EXPECT_EQ(copy.sample.total_frames, Rom::kTableFrames);
    EXPECT_EQ(copy.sample.channels, 1);
    EXPECT_EQ(copy.sample.bits_per_sample, 16);
    // A name already on the card is never overwritten.
    request.request_id = 71;
    ASSERT_TRUE(job.Begin(request, "rom:/saw/o4", rom));
    EXPECT_EQ(Complete(), SAMPLE_FILE_EXISTS);
}
}  // namespace
