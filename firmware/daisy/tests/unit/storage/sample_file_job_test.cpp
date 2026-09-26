#include "storage/sample_file_job.hpp"

#include <gtest/gtest.h>

#include "fatfs_mock.h"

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
}  // namespace
