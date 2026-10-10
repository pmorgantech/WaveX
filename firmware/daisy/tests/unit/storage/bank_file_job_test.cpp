#include "storage/bank_file_job.hpp"

#include <gtest/gtest.h>

#include "fatfs_mock.h"

#include <memory>

namespace {
using namespace WaveX;
using Storage::BankFileJob;
using R = BankFileJob::Result;
Preset MakePreset(const char* name, std::initializer_list<uint8_t> voices) {
    Preset p;
    std::strcpy(p.name, name);
    p.master_volume = 0.75f;
    for (const auto v: voices) {
        VoiceRef ref;
        ref.voice = v;
        PresetAddRef(p, ref);
    }
    return p;
}
class BankFileJobTest : public ::testing::Test {
   protected:
    BankFileJob job;
    std::unique_ptr<Wxv::VoiceFile> doc;
    void SetUp() override {
        MockFatFS::Instance().Reset();
        doc = std::make_unique<Wxv::VoiceFile>();
        std::strcpy(doc->name, "Keys");
        doc->tags = 2;
        doc->osc.zone_count = 1;
        std::strcpy(doc->osc.zones[0].path, "/keys.wav");
        doc->lfo[0].rate_hz = .01f;
        doc->lfo[1].rate_hz = 100.f;
    }
    void TearDown() override { job.Cancel(); }
    R Complete() {
        for (unsigned i = 0; i < 70000 && job.Busy(); ++i)
            job.Pump();
        EXPECT_FALSE(job.Busy());
        return job.Status();
    }
    // Presets 2 ("Stack", two refs) and 127 ("Solo") share Voice slot 0.
    // With `fails` an injected write failure may stop the Compose early.
    R ComposeBank(const char* name, uint32_t id, bool fails = false) {
        EXPECT_TRUE(job.Compose(name, id, 8, 8));
        for (unsigned i = 0; i < 70000 && job.Busy() && !job.ComposeReady(); ++i)
            job.Pump();
        if (!job.ComposeReady()) {
            EXPECT_TRUE(fails);
            return Complete();
        }
        auto second = std::make_unique<Wxv::VoiceFile>(*doc);
        std::strcpy(second->name, "Bass");
        // An injected failure may stop the appends or only the close and rename.
        const bool ok = job.AppendPreset(2, MakePreset("Stack", {0, 1})) &&
                        job.AppendPreset(127, MakePreset("Solo", {0})) &&
                        job.AppendVoice(0, *doc) && job.AppendVoice(1, *second) &&
                        job.FinishCompose();
        EXPECT_TRUE(ok || fails);
        return Complete();
    }
    void Save() { ASSERT_EQ(ComposeBank("Base", 1), R::Saved); }
};
TEST_F(BankFileJobTest, EmptyCreateComposeIndexAndReadsAreStable) {
    auto& fs = MockFatFS::Instance();
    ASSERT_TRUE(job.SaveCopy("Empty", 1));
    ASSERT_EQ(Complete(), R::Saved);
    ASSERT_TRUE(job.LoadIndex("Empty"));
    ASSERT_EQ(Complete(), R::Indexed);
    EXPECT_EQ(job.Index().PresetCount(), 0u);
    EXPECT_EQ(job.Index().VoiceCount(), 0u);
    Save();
    const auto original = *fs.GetFile("0:/wavex/banks/Base.wxb");
    EXPECT_EQ(original.size(), job.FileBytes());
    ASSERT_TRUE(job.LoadIndex("Base"));
    ASSERT_EQ(Complete(), R::Indexed);
    EXPECT_EQ(job.Index().PresetCount(), 2u);
    EXPECT_EQ(job.Index().VoiceCount(), 2u);
    EXPECT_STREQ(job.Index().presets[127].name, "Solo");
    auto read = std::make_unique<Wxv::VoiceFile>();
    ASSERT_TRUE(job.ReadVoice("Base", 0, *read));
    ASSERT_EQ(Complete(), R::VoiceRead);
    EXPECT_STREQ(read->name, "Keys");
    EXPECT_FLOAT_EQ(read->lfo[0].rate_hz, .01f);
    EXPECT_FLOAT_EQ(read->lfo[1].rate_hz, 100.f);
    ASSERT_TRUE(job.ReadVoice("Base", 1, *read));
    ASSERT_EQ(Complete(), R::VoiceRead);
    EXPECT_STREQ(read->name, "Bass");
    ASSERT_TRUE(job.ReadVoice("Base", 2, *read));
    EXPECT_EQ(Complete(), R::EmptySlot);
    Preset preset;
    ASSERT_TRUE(job.ReadPreset("Base", 2, preset));
    ASSERT_EQ(Complete(), R::PresetRead);
    EXPECT_STREQ(preset.name, "Stack");
    EXPECT_EQ(preset.count, 2);
    EXPECT_EQ(preset.refs[1].voice, 1);
    EXPECT_FLOAT_EQ(preset.master_volume, 0.75f);
    ASSERT_TRUE(job.ReadPreset("Base", 3, preset));
    EXPECT_EQ(Complete(), R::EmptySlot);
    EXPECT_EQ(*fs.GetFile("0:/wavex/banks/Base.wxb"), original);
}
// Project Save writes the folder Bank to a name of its choosing and keeps the closed file.
TEST_F(BankFileJobTest, ComposeAtLeavesTheClosedFileAtTheCallersPathAndCreatesNothingElse) {
    auto& fs = MockFatFS::Instance();
    ASSERT_TRUE(job.ComposeAt("0:/wavex/projects/Set/.sounds-00000001.tmp", "Set", 1, 2, 2));
    while (job.Busy() && !job.ComposeReady())
        job.Pump();
    ASSERT_TRUE(job.ComposeReady());
    auto second = std::make_unique<Wxv::VoiceFile>(*doc);
    std::strcpy(second->name, "Loose");
    ASSERT_TRUE(job.AppendPreset(4, MakePreset("Used", {7})));
    ASSERT_TRUE(job.AppendVoice(3, *second));  // no Preset names Voice slot 3
    ASSERT_TRUE(job.AppendVoice(7, *doc));
    ASSERT_TRUE(job.FinishCompose());
    ASSERT_EQ(Complete(), R::Saved);
    ASSERT_NE(fs.GetFile("0:/wavex/projects/Set/.sounds-00000001.tmp"), nullptr);
    EXPECT_EQ(fs.GetDirectory("0:/wavex/banks"), nullptr);  // no Banks folder was made
    EXPECT_EQ(fs.GetFile("0:/wavex/banks/Set.wxb"), nullptr);
    // The file is an ordinary Bank 4.0 once it has its final name.
    fs.AddFile("0:/wavex/projects/Set/sounds.wxb",
               *fs.GetFile("0:/wavex/projects/Set/.sounds-00000001.tmp"));
    job.SourceOverride("0:/wavex/projects/Set/sounds.wxb");
    ASSERT_TRUE(job.LoadIndex("Sounds"));
    ASSERT_EQ(Complete(), R::Indexed);
    EXPECT_EQ(job.Index().PresetCount(), 1u);
    EXPECT_EQ(job.Index().VoiceCount(), 2u);
    EXPECT_TRUE(job.Index().VoiceUsed(3));
    EXPECT_TRUE(job.Index().VoiceUsed(7));
    auto read = std::make_unique<Wxv::VoiceFile>();
    const auto known = std::make_unique<BankFile::Index>(job.Index());
    ASSERT_TRUE(job.ReadVoice("Sounds", 3, *read, known.get()));
    ASSERT_EQ(Complete(), R::VoiceRead);
    EXPECT_STREQ(read->name, "Loose");
    // Without the override the name is looked up in the Banks folder again.
    job.SourceOverride(nullptr);
    ASSERT_TRUE(job.LoadIndex("Sounds"));
    EXPECT_EQ(Complete(), R::NotFound);
}
TEST_F(BankFileJobTest, ComposeAtFailureRemovesItsTemporaryAndCancelDoesToo) {
    auto& fs = MockFatFS::Instance();
    fs.write_limit = 60;
    ASSERT_TRUE(job.ComposeAt("0:/wavex/projects/Set/.sounds-00000002.tmp", "Set", 2, 1, 1));
    while (job.Busy() && !job.ComposeReady())
        job.Pump();
    if (job.ComposeReady()) {
        job.AppendVoice(0, *doc);
        job.FinishCompose();
    }
    EXPECT_NE(Complete(), R::Saved);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/Set/.sounds-00000002.tmp"), nullptr);
    fs.write_limit = -1;
    ASSERT_TRUE(job.ComposeAt("0:/wavex/projects/Set/.sounds-00000003.tmp", "Set", 3, 1, 1));
    while (job.Busy() && !job.ComposeReady())
        job.Pump();
    ASSERT_TRUE(job.ComposeReady());
    job.Cancel();
    EXPECT_EQ(job.Status(), R::Cancelled);
    EXPECT_EQ(fs.GetFile("0:/wavex/projects/Set/.sounds-00000003.tmp"), nullptr);
    EXPECT_FALSE(job.ComposeAt("", "Bad/name", 4, 1, 1));
}
TEST_F(BankFileJobTest, ComposeEnforcesAscendingOrderLinksAndValidRecords) {
    ASSERT_TRUE(job.Compose("Order", 1, 8, 8));
    while (job.Busy() && !job.ComposeReady())
        job.Pump();
    ASSERT_TRUE(job.AppendPreset(5, MakePreset("Five", {0})));
    EXPECT_FALSE(job.AppendPreset(5, MakePreset("Again", {0})));
    EXPECT_EQ(job.Status(), R::Invalid);
    // A Preset naming a Voice slot that is never written cannot publish.
    ASSERT_TRUE(job.Compose("Dangling", 2, 8, 8));
    while (job.Busy() && !job.ComposeReady())
        job.Pump();
    ASSERT_TRUE(job.AppendPreset(0, MakePreset("Lost", {9})));
    ASSERT_TRUE(job.AppendVoice(0, *doc));
    EXPECT_FALSE(job.FinishCompose());
    EXPECT_EQ(job.Status(), R::Invalid);
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/banks/Dangling.wxb"), nullptr);
    EXPECT_EQ(MockFatFS::Instance().GetFile("0:/wavex/banks/.Dangling-00000002.tmp"), nullptr);
    ASSERT_TRUE(job.Compose("Names", 3, 8, 8));
    while (job.Busy() && !job.ComposeReady())
        job.Pump();
    EXPECT_FALSE(job.AppendPreset(0, MakePreset("", {0})));
    EXPECT_EQ(job.Status(), R::Invalid);
}
TEST_F(BankFileJobTest, SaveCopyDuplicatesPresetsAndVoicesAndPreservesTheSource) {
    Save();
    auto& fs = MockFatFS::Instance();
    const auto original = *fs.GetFile("0:/wavex/banks/Base.wxb");
    // A future embedded WXV extension must survive byte-for-byte.
    ASSERT_TRUE(job.LoadIndex("Base"));
    ASSERT_EQ(Complete(), R::Indexed);
    auto& extended = *fs.MutableFile("0:/wavex/banks/Base.wxb");
    const uint32_t chunk = job.Index().voice_offsets[1];
    const uint8_t future[] = {0x00, 0x70, 0x00, 0x01, 3, 0, 0, 0, 11, 22, 33};
    const uint32_t old_payload = Wxcf::detail::ReadU32LE(extended.data() + chunk + 4);
    const uint32_t doc_start = chunk + 8 + BankFile::kVoicePrefixBytes;
    extended.insert(
        extended.begin() + chunk + 8 + old_payload, std::begin(future), std::end(future));
    Wxcf::detail::WriteU32LE(extended.data() + chunk + 4, old_payload + sizeof(future));
    Wxcf::detail::WriteU32LE(extended.data() + doc_start + 8,
                             old_payload - BankFile::kVoicePrefixBytes + sizeof(future));
    const auto prepared = extended;
    ASSERT_TRUE(job.LoadIndex("Base"));
    ASSERT_EQ(Complete(), R::Indexed);
    ASSERT_TRUE(job.SaveCopy("Copied", 2, job.Index().name));
    ASSERT_EQ(Complete(), R::Saved);
    EXPECT_EQ(job.FileBytes(), fs.GetFile("0:/wavex/banks/Copied.wxb")->size());
    EXPECT_EQ(fs.GetFile("0:/wavex/banks/Copied.wxb")->size(), prepared.size());
    ASSERT_TRUE(job.LoadIndex("Copied"));
    ASSERT_EQ(Complete(), R::Indexed);
    EXPECT_EQ(job.Index().PresetCount(), 2u);
    EXPECT_EQ(job.Index().VoiceCount(), 2u);
    EXPECT_STREQ(job.Index().presets[2].name, "Stack");
    const auto& copy = *fs.GetFile("0:/wavex/banks/Copied.wxb");
    const uint32_t at = job.Index().voice_offsets[1];
    EXPECT_EQ(std::vector<uint8_t>(copy.begin() + at,
                                   copy.begin() + at + 8 + old_payload + sizeof(future)),
              std::vector<uint8_t>(prepared.begin() + chunk,
                                   prepared.begin() + chunk + 8 + old_payload + sizeof(future)));
    EXPECT_EQ(*fs.GetFile("0:/wavex/banks/Base.wxb"), prepared);
    EXPECT_NE(prepared, original);
}
TEST_F(BankFileJobTest, PortableCopyEmbedsPrivateWavPathsAndPreservesSource) {
    auto& fs = MockFatFS::Instance();
    doc->osc.zone_count = 2;
    doc->osc.zones[1].index = 1;
    std::strcpy(doc->osc.zones[1].path, "/snare.wav");
    const std::vector<uint8_t> kick{1, 2, 3, 4};
    const std::vector<uint8_t> snare{5, 6, 7};
    fs.AddFile("/keys.wav", kick);
    fs.AddFile("/snare.wav", snare);
    Save();
    const auto source = *fs.GetFile("0:/wavex/banks/Base.wxb");
    auto scratch = std::make_unique<Wxv::VoiceFile>();
    ASSERT_TRUE(job.SaveCopy("Road", 2, "Base", true, scratch.get()));
    ASSERT_EQ(Complete(), R::Saved);
    EXPECT_EQ(*fs.GetFile("0:/wavex/banks/Base.wxb"), source);
    // One WAV copy per Voice slot and zone.
    ASSERT_NE(fs.GetFile("0:/wavex/banks/Road/samples/000-00.wav"), nullptr);
    EXPECT_EQ(*fs.GetFile("0:/wavex/banks/Road/samples/000-00.wav"), kick);
    EXPECT_EQ(*fs.GetFile("0:/wavex/banks/Road/samples/000-01.wav"), snare);
    EXPECT_EQ(*fs.GetFile("0:/wavex/banks/Road/samples/001-00.wav"), kick);
    ASSERT_TRUE(job.ReadVoice("Road", 0, *scratch));
    ASSERT_EQ(Complete(), R::VoiceRead);
    EXPECT_STREQ(scratch->osc.zones[0].path, "0:/wavex/banks/Road/samples/000-00.wav");
    EXPECT_STREQ(scratch->osc.zones[1].path, "0:/wavex/banks/Road/samples/000-01.wav");
    ASSERT_TRUE(job.LoadIndex("Road"));
    ASSERT_EQ(Complete(), R::Indexed);
    EXPECT_EQ(job.Index().PresetCount(), 2u);
}
TEST_F(BankFileJobTest, PortableCopyChecksDependenciesBeforeCreatingFolder) {
    Save();
    auto& fs = MockFatFS::Instance();
    auto scratch = std::make_unique<Wxv::VoiceFile>();
    ASSERT_TRUE(job.SaveCopy("Missing", 2, "Base", true, scratch.get()));
    EXPECT_EQ(Complete(), R::MissingSample);
    EXPECT_EQ(fs.GetDirectory("0:/wavex/banks/Missing"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/banks/Missing.wxb"), nullptr);
}
TEST_F(BankFileJobTest, PortableCopyRemovesPartialWavAndUnpublishedBank) {
    auto& fs = MockFatFS::Instance();
    fs.AddFile("/keys.wav", {1, 2, 3, 4});
    Save();
    auto scratch = std::make_unique<Wxv::VoiceFile>();
    ASSERT_TRUE(job.SaveCopy("Failing", 2, "Base", true, scratch.get()));
    constexpr char copied[] = "0:/wavex/banks/Failing/samples/000-00.wav";
    for (unsigned i = 0; i < 70000 && job.Busy() && !fs.GetFile(copied); ++i)
        job.Pump();
    ASSERT_TRUE(job.Busy());
    fs.write_limit = 1;
    EXPECT_EQ(Complete(), R::NoSpace);
    EXPECT_EQ(fs.GetFile(copied), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/banks/Failing.wxb"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/banks/.Failing-00000002.tmp"), nullptr);
}
TEST_F(BankFileJobTest, PortableCopyRejectsInsufficientSpaceBeforeCreatingFolder) {
    auto& fs = MockFatFS::Instance();
    fs.AddFile("/keys.wav", {1, 2, 3, 4});
    Save();
    fs.free_clusters = 0;
    auto scratch = std::make_unique<Wxv::VoiceFile>();
    ASSERT_TRUE(job.SaveCopy("Full", 2, "Base", true, scratch.get()));
    EXPECT_EQ(Complete(), R::NoSpace);
    EXPECT_EQ(fs.GetDirectory("0:/wavex/banks/Full"), nullptr);
}
TEST_F(BankFileJobTest, SpaceAndSpaceQueryFailureCreateNothing) {
    auto& fs = MockFatFS::Instance();
    fs.free_clusters = 0;
    ASSERT_TRUE(job.Compose("Base", 1, 8, 8));
    EXPECT_EQ(Complete(), R::NoSpace);
    EXPECT_EQ(fs.GetDirectory("0:/wavex"), nullptr);
    fs.free_clusters = 100000;
    fs.free_result = FR_DISK_ERR;
    ASSERT_TRUE(job.SaveCopy("Base", 2));
    EXPECT_EQ(Complete(), R::IoError);
    EXPECT_EQ(fs.GetDirectory("0:/wavex"), nullptr);
}
TEST_F(BankFileJobTest, CreateYieldsAfterSpaceAdmissionBeforeFilesystemMutation) {
    auto& fs = MockFatFS::Instance();
    ASSERT_TRUE(job.SaveCopy("Yield", 1));
    while (job.Busy() && std::strcmp(job.StepName(), "free_space"))
        job.Pump();
    ASSERT_TRUE(job.Busy());
    job.Pump();
    EXPECT_EQ(fs.GetDirectory("0:/wavex"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/banks/.Yield-00000001.tmp"), nullptr);
    job.Cancel();
    EXPECT_EQ(job.Status(), R::Cancelled);
    EXPECT_EQ(fs.GetDirectory("0:/wavex"), nullptr);
}
TEST_F(BankFileJobTest, ExistingBankAndUnownedTemporaryArePreserved) {
    Save();
    auto& fs = MockFatFS::Instance();
    const auto original = *fs.GetFile("0:/wavex/banks/Base.wxb");
    ASSERT_TRUE(job.SaveCopy("Base", 2));
    EXPECT_EQ(Complete(), R::Exists);
    EXPECT_EQ(*fs.GetFile("0:/wavex/banks/Base.wxb"), original);
    fs.AddFile("0:/wavex/banks/.Other-00000002.tmp", {1, 2, 3});
    ASSERT_TRUE(job.SaveCopy("Other", 2));
    EXPECT_EQ(Complete(), R::Exists);
    ASSERT_NE(fs.GetFile("0:/wavex/banks/.Other-00000002.tmp"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/banks/.Other-00000002.tmp")->size(), 3u);
}
TEST_F(BankFileJobTest, ShortWriteCloseAndRenameFailuresDoNotPublish) {
    auto& fs = MockFatFS::Instance();
    for (int failure = 0; failure < 3; ++failure) {
        fs.Reset();
        if (failure == 0)
            fs.write_limit = 100;
        if (failure == 1)
            fs.close_result = FR_DISK_ERR;
        if (failure == 2)
            fs.rename_result = FR_DISK_ERR;
        EXPECT_EQ(ComposeBank("Failed", 1, true), R::IoError) << failure;
        EXPECT_EQ(fs.GetFile("0:/wavex/banks/Failed.wxb"), nullptr);
        EXPECT_EQ(fs.GetFile("0:/wavex/banks/.Failed-00000001.tmp"), nullptr);
    }
}
TEST_F(BankFileJobTest, BusyCannotReplaceJobAndCancelKeepsSource) {
    Save();
    auto& fs = MockFatFS::Instance();
    const auto original = *fs.GetFile("0:/wavex/banks/Base.wxb");
    ASSERT_TRUE(job.SaveCopy("Other", 2, "Base"));
    EXPECT_FALSE(job.LoadIndex("Elsewhere"));
    EXPECT_FALSE(job.SaveCopy("Wrong", 0));
    for (unsigned i = 0; i < 70000 && !fs.GetFile("0:/wavex/banks/.Other-00000002.tmp"); ++i)
        job.Pump();
    ASSERT_NE(fs.GetFile("0:/wavex/banks/.Other-00000002.tmp"), nullptr);
    job.Pump();
    job.Cancel();
    EXPECT_EQ(job.Status(), R::Cancelled);
    EXPECT_EQ(fs.GetFile("0:/wavex/banks/.Other-00000002.tmp"), nullptr);
    EXPECT_EQ(fs.GetFile("0:/wavex/banks/Other.wxb"), nullptr);
    EXPECT_EQ(*fs.GetFile("0:/wavex/banks/Base.wxb"), original);
    ASSERT_TRUE(job.SaveCopy("Other", 3, "Base"));
    EXPECT_EQ(Complete(), R::Saved);
}
TEST_F(BankFileJobTest, MissingTruncatedDiskAndCloseFailuresAreNotSuccessfulLoads) {
    ASSERT_TRUE(job.LoadIndex("Missing"));
    EXPECT_EQ(Complete(), R::NotFound);
    Save();
    auto& fs = MockFatFS::Instance();
    fs.read_close_result = FR_DISK_ERR;
    ASSERT_TRUE(job.LoadIndex("Base"));
    EXPECT_EQ(Complete(), R::IoError);
    ASSERT_TRUE(job.SaveCopy("Other", 2, "Base"));
    EXPECT_EQ(Complete(), R::IoError);
    EXPECT_EQ(fs.GetFile("0:/wavex/banks/Other.wxb"), nullptr);
    fs.read_close_result = FR_OK;
    fs.read_result = FR_DISK_ERR;
    ASSERT_TRUE(job.LoadIndex("Base"));
    EXPECT_EQ(Complete(), R::IoError);
    fs.read_result = FR_OK;
    fs.MutableFile("0:/wavex/banks/Base.wxb")->pop_back();
    ASSERT_TRUE(job.LoadIndex("Base"));
    EXPECT_EQ(Complete(), R::Invalid);
    ASSERT_TRUE(job.SaveCopy("Other", 3, "Base"));
    EXPECT_EQ(Complete(), R::Invalid);
    EXPECT_EQ(fs.GetFile("0:/wavex/banks/.Other-00000003.tmp"), nullptr);
}
// Decision 5: an older Bank is Invalid at the scan, never read or copied.
TEST_F(BankFileJobTest, ABankBelowThreeZeroIsRefusedByTheScanAndTheCopy) {
    Save();
    auto& fs = MockFatFS::Instance();
    for (const uint16_t old: {uint16_t{0x0100}, uint16_t{0x0200}}) {
        Wxcf::detail::WriteU16LE(fs.MutableFile("0:/wavex/banks/Base.wxb")->data() + 6, old);
        ASSERT_TRUE(job.LoadIndex("Base"));
        EXPECT_EQ(Complete(), R::Invalid) << old;
        ASSERT_TRUE(job.SaveCopy("Upgraded", 2, "Base"));
        EXPECT_EQ(Complete(), R::Invalid) << old;
        EXPECT_EQ(fs.GetFile("0:/wavex/banks/Upgraded.wxb"), nullptr);
        EXPECT_EQ(fs.GetFile("0:/wavex/banks/.Upgraded-00000002.tmp"), nullptr);
    }
}
TEST_F(BankFileJobTest, RejectsUnsafeNamesAndInvalidOperations) {
    EXPECT_FALSE(job.LoadIndex("../escape"));
    EXPECT_EQ(job.Status(), R::BadName);
    EXPECT_FALSE(job.SaveCopy("Good", 1, "../escape"));
    EXPECT_EQ(job.Status(), R::BadName);
    EXPECT_FALSE(job.SaveCopy("Good", 0));
    EXPECT_EQ(job.Status(), R::Invalid);
    EXPECT_FALSE(job.SaveCopy("Good", 1, "Base", true, nullptr));  // WAV copy needs scratch
    EXPECT_FALSE(job.ReadVoice("Good", 128, *doc));
    Preset preset;
    EXPECT_FALSE(job.ReadPreset("Good", 128, preset));
    EXPECT_FALSE(job.Compose("Good", 0, 8, 8));
    EXPECT_EQ(MockFatFS::Instance().GetDirectory("0:/wavex"), nullptr);
}
}  // namespace
