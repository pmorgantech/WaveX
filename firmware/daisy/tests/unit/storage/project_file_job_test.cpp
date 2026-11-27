#include "storage/project_file_job.hpp"

#include <gtest/gtest.h>

#include "fatfs_mock.h"

#include <memory>

namespace {
using WaveX::Storage::ProjectFileJob;
using Result = ProjectFileJob::Result;
class ProjectFileJobTest : public ::testing::Test {
   protected:
    std::unique_ptr<WaveX::Sequencer::Project> project;
    ProjectFileJob job;
    void SetUp() override {
        MockFatFS::Instance().Reset();
        project = std::make_unique<WaveX::Sequencer::Project>();
        std::strcpy(project->name, "Session");
        project->active_pattern = 127;
        project->patterns[127].used = true;
        std::strcpy(project->patterns[127].name, "Ending");
        project->patterns[127].pattern.length = 4;
        project->patterns[127].pattern.tracks[15].steps[63].SetPad(5, 91);
        project->tracks[3].mix.gain = .25f;
        project->tracks[3].mix.mute = true;
        project->tempo_bpm_x100 = 14250;
    }
    void TearDown() override { job.Cancel(); }
    Result Complete() {
        for (unsigned i = 0; i < 40000 && job.Busy(); ++i)
            job.Pump();
        EXPECT_FALSE(job.Busy());
        return job.Status();
    }
    void Save() {
        ASSERT_TRUE(job.SaveCopy(*project, 1));
        ASSERT_EQ(Complete(), Result::Saved);
    }
};
TEST_F(ProjectFileJobTest, RoundTripKeepsSparseSlotsHiddenStepsAndTrackMix) {
    ASSERT_TRUE(job.SaveCopy(*project, 1));
    job.Pump();
    EXPECT_TRUE(job.Busy());
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/projects/Session.wxp"), nullptr);
    EXPECT_EQ(Complete(), Result::Saved);
    const auto* saved = MockFatFS::Instance().GetFile("0:/wavex/projects/Session.wxp");
    ASSERT_NE(saved, nullptr);
    EXPECT_EQ(job.FileBytes(), saved->size());
    auto scratch = std::make_unique<WaveX::Sequencer::Project>();
    ASSERT_TRUE(job.Load("Session", *scratch));
    EXPECT_EQ(Complete(), Result::Loaded);
    EXPECT_EQ(scratch->active_pattern, 127);
    EXPECT_FALSE(scratch->patterns[0].used);
    EXPECT_TRUE(scratch->patterns[127].used);
    EXPECT_EQ(scratch->patterns[127].pattern.tracks[15].steps[63].PadVelocity(5), 91);
    EXPECT_FLOAT_EQ(scratch->tracks[3].mix.gain, .25f);
    EXPECT_TRUE(scratch->tracks[3].mix.mute);
    EXPECT_EQ(scratch->tempo_bpm_x100, 14250);
}
TEST_F(ProjectFileJobTest, RejectsInvalidInputAndCapacityBeforeCreatingFiles) {
    auto& fs = MockFatFS::Instance();
    project->patterns[127].pattern.tracks[15].steps[63].velocity = 200;
    ASSERT_TRUE(job.SaveCopy(*project, 1));
    EXPECT_EQ(Complete(), Result::Invalid);
    EXPECT_EQ(fs.GetDirectory("0:/wavex"), nullptr);
    project->patterns[127].pattern.tracks[15].steps[63].velocity = 100;
    fs.free_clusters = 0;
    ASSERT_TRUE(job.SaveCopy(*project, 2));
    EXPECT_EQ(Complete(), Result::NoSpace);
    EXPECT_EQ(fs.GetDirectory("0:/wavex"), nullptr);
    fs.free_result = FR_DISK_ERR;
    ASSERT_TRUE(job.SaveCopy(*project, 3));
    EXPECT_EQ(Complete(), Result::IoError);
    EXPECT_EQ(fs.GetDirectory("0:/wavex"), nullptr);
    EXPECT_FALSE(job.Load("../escape", *project));
    EXPECT_EQ(job.Status(), Result::BadName);
}
TEST_F(ProjectFileJobTest, ExistingDestinationAndUnownedTemporaryRemainUntouched) {
    Save();
    auto& fs = MockFatFS::Instance();
    const auto original = *fs.GetFile("0:/wavex/projects/Session.wxp");
    project->tempo_bpm_x100 = 9000;
    ASSERT_TRUE(job.SaveCopy(*project, 2));
    EXPECT_EQ(Complete(), Result::Exists);
    EXPECT_EQ(*fs.GetFile("0:/wavex/projects/Session.wxp"), original);
    std::strcpy(project->name, "Other");
    fs.AddFile("0:/wavex/projects/.Other-00000002.tmp", {1, 2, 3});
    ASSERT_TRUE(job.SaveCopy(*project, 2));
    EXPECT_EQ(Complete(), Result::Exists);
    ASSERT_NE(fs.GetFile("0:/wavex/projects/.Other-00000002.tmp"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/.Other-00000002.tmp")->size(), 3u);
}
TEST_F(ProjectFileJobTest, ShortWriteCloseAndRenameFailuresNeverPublish) {
    for (int failure = 0; failure < 3; ++failure) {
        auto& fs = MockFatFS::Instance();
        fs.Reset();
        if (failure == 0)
            fs.write_limit = 100;
        if (failure == 1)
            fs.close_result = FR_DISK_ERR;
        if (failure == 2)
            fs.rename_result = FR_DISK_ERR;
        ASSERT_TRUE(job.SaveCopy(*project, 1));
        EXPECT_EQ(Complete(), Result::IoError);
        EXPECT_EQ(fs.GetFile("0:/wavex/projects/Session.wxp"), nullptr);
        EXPECT_EQ(fs.GetFile("0:/wavex/projects/.Session-00000001.tmp"), nullptr);
    }
}
TEST_F(ProjectFileJobTest, BusyRequestCannotReplaceJobAndCancelRemovesOnlyOwnedTemp) {
    ASSERT_TRUE(job.SaveCopy(*project, 1));
    EXPECT_FALSE(job.Load("Elsewhere", *project));
    auto& fs = MockFatFS::Instance();
    for (int i = 0; i < 2000 && !fs.GetFile("0:/wavex/projects/.Session-00000001.tmp"); ++i)
        job.Pump();
    ASSERT_NE(fs.GetFile("0:/wavex/projects/.Session-00000001.tmp"), nullptr);
    job.Pump();
    job.Cancel();
    EXPECT_EQ(job.Status(), Result::Cancelled);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/.Session-00000001.tmp"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/Session.wxp"), nullptr);
    EXPECT_TRUE(job.SaveCopy(*project, 2));
    EXPECT_EQ(Complete(), Result::Saved);
}
// Project Save over the current Project: the previous file is replaced as a whole.
TEST_F(ProjectFileJobTest, ReplaceOverwritesAtomicallyAndKeepsTheOldFileOnFailure) {
    Save();
    auto& fs = MockFatFS::Instance();
    const auto original = *fs.GetFile("0:/wavex/projects/Session.wxp");
    project->tempo_bpm_x100 = 9000;
    // A new name never overwrites, but a Replace does.
    ASSERT_TRUE(job.SaveCopy(*project, 2, true));
    EXPECT_EQ(Complete(), Result::Saved);
    const auto replaced = *fs.GetFile("0:/wavex/projects/Session.wxp");
    EXPECT_NE(replaced, original);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/Session.wxp.old"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/.Session-00000002.tmp"), nullptr);
    auto scratch = std::make_unique<WaveX::Sequencer::Project>();
    ASSERT_TRUE(job.Load("Session", *scratch));
    ASSERT_EQ(Complete(), Result::Loaded);
    EXPECT_EQ(scratch->tempo_bpm_x100, 9000);
    EXPECT_STREQ(scratch->sounds, "sounds.wxb");
    // A write that fails leaves the previous file exactly as it was.
    project->tempo_bpm_x100 = 8000;
    fs.write_limit = 100;
    ASSERT_TRUE(job.SaveCopy(*project, 3, true));
    EXPECT_EQ(Complete(), Result::IoError);
    fs.write_limit = -1;
    EXPECT_EQ(*fs.GetFile("0:/wavex/projects/Session.wxp"), replaced);
    // A rename that fails after the old file moved aside puts it back.
    fs.rename_result = FR_DISK_ERR;
    ASSERT_TRUE(job.SaveCopy(*project, 4, true));
    EXPECT_EQ(Complete(), Result::IoError);
    fs.rename_result = FR_OK;
    EXPECT_EQ(*fs.GetFile("0:/wavex/projects/Session.wxp"), replaced);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/.Session-00000004.tmp"), nullptr);
}
TEST_F(ProjectFileJobTest, ReplaceWithNoPreviousFileJustSaves) {
    ASSERT_TRUE(job.SaveCopy(*project, 1, true));
    EXPECT_EQ(Complete(), Result::Saved);
    EXPECT_NE(MockFatFS::Instance().GetFile("0:/wavex/projects/Session.wxp"), nullptr);
}
TEST_F(ProjectFileJobTest, MissingTruncatedAndCloseFailedLoadsAreNotSuccessful) {
    auto scratch = std::make_unique<WaveX::Sequencer::Project>();
    ASSERT_TRUE(job.Load("Missing", *scratch));
    EXPECT_EQ(Complete(), Result::NotFound);
    Save();
    auto& fs = MockFatFS::Instance();
    fs.read_close_result = FR_DISK_ERR;
    ASSERT_TRUE(job.Load("Session", *scratch));
    EXPECT_EQ(Complete(), Result::IoError);
    fs.read_close_result = FR_OK;
    fs.read_result = FR_DISK_ERR;
    ASSERT_TRUE(job.Load("Session", *scratch));
    EXPECT_EQ(Complete(), Result::IoError);
    fs.read_result = FR_OK;
    fs.MutableFile("0:/wavex/projects/Session.wxp")->pop_back();
    ASSERT_TRUE(job.Load("Session", *scratch));
    EXPECT_EQ(Complete(), Result::Invalid);
    // The live Project was never handed to the decoder.
    EXPECT_EQ(project->patterns[127].pattern.tracks[15].steps[63].PadVelocity(5), 91);
}
// A held save stops with the new file complete beside the old one; the caller
// commits it, or discards the temporary itself, even after a failure.
TEST_F(ProjectFileJobTest, HeldSaveWaitsForCommitAndKeepsItsTemporaryForTheCaller) {
    auto& fs = MockFatFS::Instance();
    const char* temp = "0:/wavex/projects/.Session-00000009.tmp";
    ASSERT_TRUE(job.SaveCopy(*project, 9, false, true));
    EXPECT_EQ(Complete(), Result::Prepared);
    EXPECT_NE(fs.GetFile(temp), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/Session.wxp"), nullptr);
    job.Pump();  // nothing moves until Commit()
    EXPECT_EQ(job.Status(), Result::Prepared);
    ASSERT_TRUE(job.Commit());
    EXPECT_EQ(Complete(), Result::Saved);
    EXPECT_EQ(fs.GetFile(temp), nullptr);
    EXPECT_NE(fs.GetFile("0:/wavex/projects/Session.wxp"), nullptr);
    EXPECT_FALSE(job.Commit());
    // Cancelled while held: the temporary stays until Discard().
    ASSERT_TRUE(job.SaveCopy(*project, 10, true, true));
    EXPECT_EQ(Complete(), Result::Prepared);
    job.Cancel();
    EXPECT_EQ(job.Status(), Result::Cancelled);
    EXPECT_NE(fs.GetFile("0:/wavex/projects/.Session-0000000a.tmp"), nullptr);
    EXPECT_TRUE(job.Discard());
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/.Session-0000000a.tmp"), nullptr);
    // A publish that fails keeps the temporary too, and the old file stays.
    const auto saved = *fs.GetFile("0:/wavex/projects/Session.wxp");
    ASSERT_TRUE(job.SaveCopy(*project, 11, true, true));
    EXPECT_EQ(Complete(), Result::Prepared);
    fs.rename_result = FR_DISK_ERR;
    ASSERT_TRUE(job.Commit());
    EXPECT_EQ(Complete(), Result::IoError);
    fs.rename_result = FR_OK;
    EXPECT_EQ(*fs.GetFile("0:/wavex/projects/Session.wxp"), saved);
    EXPECT_NE(fs.GetFile("0:/wavex/projects/.Session-0000000b.tmp"), nullptr);
    EXPECT_TRUE(job.Discard());
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/.Session-0000000b.tmp"), nullptr);
}
}  // namespace
