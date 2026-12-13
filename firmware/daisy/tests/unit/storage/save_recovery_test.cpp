#include "storage/save_recovery.hpp"

#include <gtest/gtest.h>

#include "fatfs_mock.h"

#include <string>
#include <vector>

namespace {
using WaveX::Storage::SaveRecovery;
using Bytes = std::vector<uint8_t>;
const Bytes kOld{1, 1, 1}, kNew{2, 2, 2};
// The mock lists only what a test declares, so each file goes in its folder too.
struct SaveRecoveryTest : testing::Test {
    SaveRecovery job;
    void SetUp() override { MockFatFS::Instance().Reset(); }
    void List(const std::string& directory, const std::string& name, bool folder) {
        auto& fs = MockFatFS::Instance();
        auto entries =
            fs.GetDirectory(directory) ? *fs.GetDirectory(directory) : std::vector<MockFileEntry>{};
        entries.emplace_back(name, folder, 0, true);
        fs.AddDirectory(directory, entries);
    }
    void Put(const std::string& directory, const std::string& name, const Bytes& data) {
        List(directory, name, false);
        MockFatFS::Instance().AddFile(directory + "/" + name, data);
    }
    void Folder(const std::string& directory, const std::string& name) {
        List(directory, name, true);
        if (!MockFatFS::Instance().GetDirectory(directory + "/" + name))
            MockFatFS::Instance().AddDirectory(directory + "/" + name, {});
    }
    const Bytes* Get(const char* path) { return MockFatFS::Instance().GetFile(path); }
    void Run() {
        job.Start();
        for (unsigned i = 0; i < 1000 && job.Busy(); ++i)
            job.Pump();
        ASSERT_FALSE(job.Busy());
    }
};
constexpr char kProjects[] = "0:/wavex/projects";
constexpr char kSet[] = "0:/wavex/projects/Set";

// The Project file's rename consumed its temporary: the Save committed.
TEST_F(SaveRecoveryTest, ACommittedProjectSaveDropsItsBackups) {
    Put(kProjects, "Set.wxp", kNew);
    Put(kProjects, "Set.wxp.old", kOld);
    Folder(kProjects, "Set");
    Put(kSet, "sounds.wxb", kNew);
    Put(kSet, ".sounds-00000006.old", kOld);
    Run();
    EXPECT_EQ(*Get("0:/wavex/projects/Set.wxp"), kNew);
    EXPECT_EQ(*Get("0:/wavex/projects/Set/sounds.wxb"), kNew);
    EXPECT_EQ(Get("0:/wavex/projects/Set.wxp.old"), nullptr);
    EXPECT_EQ(Get("0:/wavex/projects/Set/.sounds-00000006.old"), nullptr);
    EXPECT_EQ(job.Removed(), 2);
    EXPECT_EQ(job.Restored(), 0);
    EXPECT_EQ(job.Failed(), 0);
}
// The new Bank is in place but the Project file never was: the old Bank goes back.
TEST_F(SaveRecoveryTest, AnUncommittedSaveRestoresThePreviousBank) {
    Put(kProjects, "Set.wxp", kOld);
    Put(kProjects, ".Set-00000006.tmp", kNew);
    Folder(kProjects, "Set");
    Put(kSet, "sounds.wxb", kNew);
    Put(kSet, ".sounds-00000006.old", kOld);
    Run();
    EXPECT_EQ(*Get("0:/wavex/projects/Set.wxp"), kOld);
    EXPECT_EQ(*Get("0:/wavex/projects/Set/sounds.wxb"), kOld);
    EXPECT_EQ(Get("0:/wavex/projects/Set/.sounds-00000006.old"), nullptr);
    EXPECT_EQ(Get("0:/wavex/projects/.Set-00000006.tmp"), nullptr);
    EXPECT_EQ(job.Restored(), 1);
    EXPECT_EQ(job.Failed(), 0);
}
// A reset between the Project file's two renames: both old files come back.
TEST_F(SaveRecoveryTest, FailedFolderOpenKeepsTheMarkerUntilTheNextMount) {
    Put(kProjects, "Set.wxp", kOld);
    Folder(kProjects, "Set");
    Put(kProjects, ".Set-00000006.tmp", kNew);
    Put(kSet, "sounds.wxb", kNew);
    Put(kSet, ".sounds-00000006.old", kOld);
    job.Start();
    job.Pump();  // open projects
    job.Pump();  // Set.wxp
    MockFatFS::Instance().SetOpendirResult(FR_DISK_ERR);
    job.Pump();  // Set/
    MockFatFS::Instance().SetOpendirResult(FR_OK);
    for (unsigned i = 0; i < 1000 && job.Busy(); ++i)
        job.Pump();
    ASSERT_FALSE(job.Busy());
    EXPECT_TRUE(job.ProjectsFailed());
    EXPECT_EQ(job.Failed(), 1);
    ASSERT_NE(Get("0:/wavex/projects/.Set-00000006.tmp"), nullptr);
    Run();
    EXPECT_FALSE(job.ProjectsFailed());
    ASSERT_NE(Get("0:/wavex/projects/Set/sounds.wxb"), nullptr);
    EXPECT_EQ(*Get("0:/wavex/projects/Set/sounds.wxb"), kOld);
    EXPECT_EQ(*Get("0:/wavex/projects/Set.wxp"), kOld);
    EXPECT_EQ(Get("0:/wavex/projects/.Set-00000006.tmp"), nullptr);
}

TEST_F(SaveRecoveryTest, AResetBetweenTheProjectRenamesRestoresBothOldFiles) {
    Put(kProjects, "Set.wxp.old", kOld);
    Put(kProjects, ".Set-00000006.tmp", kNew);
    Folder(kProjects, "Set");
    Put(kSet, "sounds.wxb", kNew);
    Put(kSet, ".sounds-00000006.old", kOld);
    Run();
    EXPECT_EQ(*Get("0:/wavex/projects/Set.wxp"), kOld);
    EXPECT_EQ(*Get("0:/wavex/projects/Set/sounds.wxb"), kOld);
    EXPECT_EQ(Get("0:/wavex/projects/Set.wxp.old"), nullptr);
    EXPECT_EQ(Get("0:/wavex/projects/.Set-00000006.tmp"), nullptr);
    EXPECT_EQ(job.Restored(), 2);
}
// A reset between the Bank's two renames: no sounds.wxb at all.
TEST_F(SaveRecoveryTest, AResetBetweenTheBankRenamesPutsTheBankBack) {
    Put(kProjects, "Set.wxp", kOld);
    Put(kProjects, ".Set-00000006.tmp", kNew);
    Folder(kProjects, "Set");
    Put(kSet, ".sounds-00000006.old", kOld);
    Put(kSet, ".sounds-00000006.tmp", kNew);
    Run();
    EXPECT_EQ(*Get("0:/wavex/projects/Set/sounds.wxb"), kOld);
    EXPECT_EQ(Get("0:/wavex/projects/Set/.sounds-00000006.tmp"), nullptr);
    EXPECT_EQ(Get("0:/wavex/projects/.Set-00000006.tmp"), nullptr);
    EXPECT_EQ(job.Failed(), 0);
}
// Request temps go, user files stay, and a sidecar beside no WAV goes.
TEST_F(SaveRecoveryTest, RemovesRequestTempsAndOrphanSidecarsOnly) {
    Put("0:/wavex/patterns", ".Beat-0000000a.tmp", kNew);
    Put("0:/wavex/patterns", "Beat.wxpat", kOld);
    Put("0:/wavex/voices", ".Pad-0000000b.tmp", kNew);
    Put("0:/wavex/banks", ".Kit-0000000c.tmp", kNew);
    Put("0:/wavex/banks", "Kit.wxb", kOld);
    Put("0:/wavex/samples", "Kick.wav-00000001.tmp", kNew);
    Put("0:/wavex/samples", "Kick.wav.wxs-00000001.tmp", kNew);
    Put("0:/wavex/samples", "Snare.wav", kOld);
    Put("0:/wavex/samples", "Snare.wav.wxs", kOld);
    Put("0:/wavex/samples", "Snare.wav.wxs.bak", kOld);
    Put("/wavex/recordings", "00001234.tmp", kNew);
    Put("/wavex/recordings", "00001234.met", kNew);
    Put("/wavex/recordings", "wx00abcd.tmp", kNew);
    Put("/wavex/recordings", "Take.wav", kOld);
    Put("/wavex/recordings", "Take.wav.wxs", kOld);
    Put("/wavex/recordings", "Lost.wav.wxs", kOld);
    Put("/wavex/recordings", "notes.tmp", kOld);
    Run();
    for (const char* gone: {"0:/wavex/patterns/.Beat-0000000a.tmp",
                            "0:/wavex/voices/.Pad-0000000b.tmp",
                            "0:/wavex/banks/.Kit-0000000c.tmp",
                            "0:/wavex/samples/Kick.wav-00000001.tmp",
                            "0:/wavex/samples/Kick.wav.wxs-00000001.tmp",
                            "/wavex/recordings/00001234.tmp",
                            "/wavex/recordings/00001234.met",
                            "/wavex/recordings/wx00abcd.tmp",
                            "/wavex/recordings/Lost.wav.wxs"})
        EXPECT_EQ(Get(gone), nullptr) << gone;
    for (const char* kept: {"0:/wavex/patterns/Beat.wxpat",
                            "0:/wavex/banks/Kit.wxb",
                            "0:/wavex/samples/Snare.wav",
                            "0:/wavex/samples/Snare.wav.wxs",
                            "0:/wavex/samples/Snare.wav.wxs.bak",
                            "/wavex/recordings/Take.wav",
                            "/wavex/recordings/Take.wav.wxs",
                            "/wavex/recordings/notes.tmp"})
        EXPECT_NE(Get(kept), nullptr) << kept;
    EXPECT_EQ(job.Removed(), 9);
    EXPECT_EQ(job.Failed(), 0);  // the folders never made hold nothing
}
TEST_F(SaveRecoveryTest, AReadErrorEndsThatFolderAndCancelStopsThePass) {
    Put("0:/wavex/patterns", ".Beat-0000000a.tmp", kNew);
    MockFatFS::Instance().FailReaddirAfter(0);
    Run();
    EXPECT_GT(job.Failed(), 0);
    EXPECT_NE(Get("0:/wavex/patterns/.Beat-0000000a.tmp"), nullptr);
    MockFatFS::Instance().Reset();
    Put("0:/wavex/patterns", ".Beat-0000000a.tmp", kNew);
    job.Start();
    job.Pump();
    EXPECT_TRUE(job.Busy());
    job.Cancel();
    EXPECT_FALSE(job.Busy());
    EXPECT_NE(Get("0:/wavex/patterns/.Beat-0000000a.tmp"), nullptr);
}
}  // namespace
