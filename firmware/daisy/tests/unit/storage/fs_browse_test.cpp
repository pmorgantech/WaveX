#include <gtest/gtest.h>

#include <cstring>

// Include mock header first to get MockFileEntry and MockFatFS
#include "../../mocks/fatfs_mock.h"
// Include fs_browse.h - it will use our mock ff.h from the mocks directory
#include "fs_browse.h"

using namespace WaveX::Storage;

class FsBrowseTest : public ::testing::Test {
   protected:
    void SetUp() override { MockFatFS::Instance().Reset(); }

    void TearDown() override { MockFatFS::Instance().Reset(); }

    // Helper to create test directory structure
    void CreateTestDirectory(const std::string& path, const std::vector<MockFileEntry>& entries) {
        MockFatFS::Instance().AddDirectory(path, entries);
    }
};

// Test: ListDir with empty directory
TEST_F(FsBrowseTest, EmptyDirectory) {
    CreateTestDirectory("/", {});

    FileEntry entries[10];
    size_t total_count = 0;
    size_t entries_written = 0;

    bool result = ListDir("/", entries, 10, total_count, 0, entries_written);

    EXPECT_TRUE(result);
    EXPECT_EQ(0, total_count);
    EXPECT_EQ(0, entries_written);
}

// Test: ListDir with root directory containing files and directories
TEST_F(FsBrowseTest, RootDirectoryWithEntries) {
    CreateTestDirectory(
        "/",
        {
            MockFileEntry("SOUNDS", true),  // Directory
            MockFileEntry("test1.wav", false, 1024),
            MockFileEntry("test2.wav", false, 2048),
            MockFileEntry("readme.txt", false, 512),  // Should be filtered out (not .wav)
        });

    FileEntry entries[10];
    size_t total_count = 0;
    size_t entries_written = 0;

    bool result = ListDir("/", entries, 10, total_count, 0, entries_written);

    EXPECT_TRUE(result);
    EXPECT_EQ(3, total_count);  // SOUNDS, test1.wav, test2.wav (readme.txt filtered)
    EXPECT_EQ(3, entries_written);

    // Verify entries
    EXPECT_EQ(1, entries[0].is_dir);
    EXPECT_STREQ("SOUNDS", entries[0].name);

    EXPECT_EQ(0, entries[1].is_dir);
    EXPECT_STREQ("test1.wav", entries[1].name);
    EXPECT_EQ(1024u, entries[1].size_bytes);

    EXPECT_EQ(0, entries[2].is_dir);
    EXPECT_STREQ("test2.wav", entries[2].name);
    EXPECT_EQ(2048u, entries[2].size_bytes);
}

TEST_F(FsBrowseTest, ListsSfzVoicesCaseInsensitively) {
    CreateTestDirectory("/",
                        {MockFileEntry("piano.sfz", false, 900),
                         MockFileEntry("STRINGS.SFZ", false, 1200),
                         MockFileEntry("notes.txt", false, 20)});

    FileEntry entries[10];
    size_t total_count = 0;
    size_t entries_written = 0;
    ASSERT_TRUE(ListDir("/", entries, 10, total_count, 0, entries_written));

    ASSERT_EQ(total_count, 2u);
    ASSERT_EQ(entries_written, 2u);
    EXPECT_STREQ(entries[0].name, "piano.sfz");
    EXPECT_STREQ(entries[1].name, "STRINGS.SFZ");
}
TEST_F(FsBrowseTest, BankFilterKeepsPortableFoldersOutOfTheFileLimit) {
    std::vector<MockFileEntry> listing;
    for (unsigned i = 0; i < 500; ++i) {
        const auto name = "Bank" + std::to_string(i);
        listing.emplace_back(name, true);
        listing.emplace_back(name + ".wxb", false, 100);
    }
    CreateTestDirectory("/wavex/banks", listing);
    FileEntry entries[20]{};
    size_t total = 0, written = 0;
    ASSERT_TRUE(ListDir(
        "/wavex/banks", entries, 20, total, 480, written, WaveX::Protocol::BrowseFilter::Banks));
    EXPECT_EQ(total, 500u);
    EXPECT_EQ(written, 20u);
    EXPECT_STREQ(entries[0].name, "Bank480.wxb");
    EXPECT_STREQ(entries[19].name, "Bank499.wxb");
}

TEST_F(FsBrowseTest, ProjectFilterListsOnlyWxpFilesNotSoundsFolders) {
    CreateTestDirectory("/wavex/projects",
                        {
                            MockFileEntry("Alpha", true),
                            MockFileEntry("Alpha.wxp", false, 100),
                            MockFileEntry("beta.WXP", false, 100),
                            MockFileEntry("Alpha.wxp.old", false, 100),
                            MockFileEntry("pat.wxpat", false, 100),
                            MockFileEntry("kick.wav", false, 100),
                        });
    FileEntry entries[20]{};
    size_t total = 0, written = 0;
    ASSERT_TRUE(ListDir("/wavex/projects",
                        entries,
                        20,
                        total,
                        0,
                        written,
                        WaveX::Protocol::BrowseFilter::Projects));
    ASSERT_EQ(total, 2u);
    ASSERT_EQ(written, 2u);
    EXPECT_STREQ(entries[0].name, "Alpha.wxp");
    EXPECT_STREQ(entries[1].name, "beta.WXP");
}
TEST_F(FsBrowseTest, PatternFilterListsOnlyWxpatFiles) {
    CreateTestDirectory("/wavex/patterns",
                        {
                            MockFileEntry("one.wxpat", false, 100),
                            MockFileEntry("two.WXPAT", false, 100),
                            MockFileEntry("proj.wxp", false, 100),
                            MockFileEntry("sub", true),
                        });
    FileEntry entries[20]{};
    size_t total = 0, written = 0;
    ASSERT_TRUE(ListDir("/wavex/patterns",
                        entries,
                        20,
                        total,
                        0,
                        written,
                        WaveX::Protocol::BrowseFilter::Patterns));
    ASSERT_EQ(written, 2u);
    EXPECT_STREQ(entries[0].name, "one.wxpat");
    EXPECT_STREQ(entries[1].name, "two.WXPAT");
}

// Test: A subdirectory contains real files only.
TEST_F(FsBrowseTest, SubdirectoryWithParentEntry) {
    CreateTestDirectory("/SOUNDS",
                        {
                            MockFileEntry("sample1.wav", false, 4096),
                            MockFileEntry("sample2.wav", false, 8192),
                        });

    FileEntry entries[10];
    size_t total_count = 0;
    size_t entries_written = 0;

    bool result = ListDir("/SOUNDS", entries, 10, total_count, 0, entries_written);

    EXPECT_TRUE(result);
    EXPECT_EQ(2, total_count);
    EXPECT_EQ(2, entries_written);
    EXPECT_STREQ("sample1.wav", entries[0].name);
    EXPECT_STREQ("sample2.wav", entries[1].name);
}

// Test: ListDir pagination - first page
TEST_F(FsBrowseTest, PaginationFirstPage) {
    std::vector<MockFileEntry> entries;
    for (int i = 0; i < 20; i++) {
        char name[32];
        snprintf(name, sizeof(name), "file%02d.wav", i);
        entries.push_back(MockFileEntry(name, false, 1000 + i));
    }
    CreateTestDirectory("/", entries);

    FileEntry out_entries[5];
    size_t total_count = 0;
    size_t entries_written = 0;

    bool result = ListDir("/", out_entries, 5, total_count, 0, entries_written);

    EXPECT_TRUE(result);
    EXPECT_EQ(20, total_count);
    EXPECT_EQ(5, entries_written);

    // Verify first 5 entries
    EXPECT_STREQ("file00.wav", out_entries[0].name);
    EXPECT_STREQ("file04.wav", out_entries[4].name);
}

// Test: ListDir pagination - middle page
TEST_F(FsBrowseTest, PaginationMiddlePage) {
    std::vector<MockFileEntry> entries;
    for (int i = 0; i < 20; i++) {
        char name[32];
        snprintf(name, sizeof(name), "file%02d.wav", i);
        entries.push_back(MockFileEntry(name, false, 1000 + i));
    }
    CreateTestDirectory("/", entries);

    FileEntry out_entries[5];
    size_t total_count = 0;
    size_t entries_written = 0;

    bool result = ListDir("/", out_entries, 5, total_count, 5, entries_written);

    EXPECT_TRUE(result);
    EXPECT_EQ(20, total_count);
    EXPECT_EQ(5, entries_written);

    // Verify entries 5-9
    EXPECT_STREQ("file05.wav", out_entries[0].name);
    EXPECT_STREQ("file09.wav", out_entries[4].name);
}

// Test: ListDir pagination - last page (partial)
TEST_F(FsBrowseTest, PaginationLastPage) {
    std::vector<MockFileEntry> entries;
    for (int i = 0; i < 18; i++) {
        char name[32];
        snprintf(name, sizeof(name), "file%02d.wav", i);
        entries.push_back(MockFileEntry(name, false, 1000 + i));
    }
    CreateTestDirectory("/", entries);

    FileEntry out_entries[10];
    size_t total_count = 0;
    size_t entries_written = 0;

    bool result = ListDir("/", out_entries, 10, total_count, 15, entries_written);

    EXPECT_TRUE(result);
    EXPECT_EQ(18, total_count);
    EXPECT_EQ(3, entries_written);  // Only 3 entries left (15, 16, 17)

    EXPECT_STREQ("file15.wav", out_entries[0].name);
    EXPECT_STREQ("file17.wav", out_entries[2].name);
}

// Test: Subdirectory pagination starts with the first real entry.
TEST_F(FsBrowseTest, SubdirectoryPaginationExcludesDotEntries) {
    std::vector<MockFileEntry> entries;
    for (int i = 0; i < 10; i++) {
        char name[32];
        snprintf(name, sizeof(name), "file%02d.wav", i);
        entries.push_back(MockFileEntry(name, false, 1000 + i));
    }
    CreateTestDirectory("/SOUNDS", entries);

    FileEntry out_entries[5];
    size_t total_count = 0;
    size_t entries_written = 0;

    bool result = ListDir("/SOUNDS", out_entries, 5, total_count, 0, entries_written);

    EXPECT_TRUE(result);
    EXPECT_EQ(10, total_count);
    EXPECT_EQ(5, entries_written);

    EXPECT_STREQ("file00.wav", out_entries[0].name);
    EXPECT_STREQ("file04.wav", out_entries[4].name);
}

// Test: ListDir filters dot entries by NAME, not count alone (a count can't
// distinguish "filtered '.'" from "filtered the file"). A filesystem-returned
// Both dot entries are dropped in root and subdirectories (real FatFS
// never returns dot
// entries at the root of a FAT volume, but the contract shouldn't depend on
// that).
TEST_F(FsBrowseTest, FiltersDotEntriesByName) {
    CreateTestDirectory("/",
                        {
                            MockFileEntry(".", true),   // filtered
                            MockFileEntry("..", true),  // filtered: no parent at root
                            MockFileEntry("test.wav", false, 1024),
                        });

    FileEntry entries[10];
    size_t total_count = 0;
    size_t entries_written = 0;

    bool result = ListDir("/", entries, 10, total_count, 0, entries_written);

    EXPECT_TRUE(result);
    ASSERT_EQ(1, entries_written);
    EXPECT_EQ(1, total_count);
    EXPECT_STREQ("test.wav", entries[0].name);
    EXPECT_EQ(0, entries[0].is_dir);
}

// Test: ListDir with invalid path
TEST_F(FsBrowseTest, InvalidPath) {
    FileEntry entries[10];
    size_t total_count = 0;
    size_t entries_written = 0;

    bool result = ListDir("/nonexistent", entries, 10, total_count, 0, entries_written);

    EXPECT_FALSE(result);
    EXPECT_EQ(0, total_count);
    EXPECT_EQ(0, entries_written);
}

// Test: ListDir with null parameters. The outputs are seeded with sentinels
// so a rejected call that leaves them untouched is visible - pre-seeding
// them with the expected value would make the assertions vacuous.
TEST_F(FsBrowseTest, NullParameters) {
    CreateTestDirectory("/", {MockFileEntry("test.wav", false, 1024)});
    FileEntry entries[10];

    // Null path.
    size_t total_count = 999;
    size_t entries_written = 999;
    EXPECT_FALSE(ListDir(nullptr, entries, 10, total_count, 0, entries_written));
    EXPECT_EQ(0u, total_count) << "failure must zero total_count";
    EXPECT_EQ(0u, entries_written) << "failure must zero entries_written";

    // Null output array.
    total_count = 999;
    entries_written = 999;
    EXPECT_FALSE(ListDir("/", nullptr, 10, total_count, 0, entries_written));
    EXPECT_EQ(0u, total_count);
    EXPECT_EQ(0u, entries_written);

    // Zero max_entries.
    total_count = 999;
    entries_written = 999;
    EXPECT_FALSE(ListDir("/", entries, 0, total_count, 0, entries_written));
    EXPECT_EQ(0u, total_count);
    EXPECT_EQ(0u, entries_written);
}

// Test: an injected f_opendir hard failure (dead card, not merely a missing
// directory) fails the listing cleanly.
TEST_F(FsBrowseTest, OpendirDiskErrorReturnsFalse) {
    CreateTestDirectory("/", {MockFileEntry("test.wav", false, 1024)});
    MockFatFS::Instance().SetOpendirResult(FR_DISK_ERR);

    FileEntry entries[10];
    size_t total_count = 999;
    size_t entries_written = 999;
    EXPECT_FALSE(ListDir("/", entries, 10, total_count, 0, entries_written));
    EXPECT_EQ(0u, total_count);
    EXPECT_EQ(0u, entries_written);
}

// Test: an f_readdir error PART-WAY through the directory is a FAILURE, not
// end-of-directory - a partial listing presented as complete would show the
// browser a silently truncated directory.
TEST_F(FsBrowseTest, MidListingReaddirErrorFailsTheListing) {
    CreateTestDirectory("/",
                        {
                            MockFileEntry("a.wav", false, 1),
                            MockFileEntry("b.wav", false, 2),
                            MockFileEntry("c.wav", false, 3),
                            MockFileEntry("d.wav", false, 4),
                        });
    MockFatFS::Instance().FailReaddirAfter(2, FR_DISK_ERR);

    FileEntry entries[10];
    size_t total_count = 999;
    size_t entries_written = 999;
    bool result = ListDir("/", entries, 10, total_count, 0, entries_written);

    EXPECT_FALSE(result);
    EXPECT_EQ(0u, total_count);
    EXPECT_EQ(0u, entries_written);
}

// Test: the internal scratch array caps a listing at 256 entries (documented
// in fs_browse.cpp; the roadmap's 500-entry browse target needs a redesign).
// total_count must report the CAP, not the real directory size, and the call
// still succeeds.
TEST_F(FsBrowseTest, ListingIsCappedAt500Entries) {
    std::vector<MockFileEntry> big;
    for (int i = 0; i < 550; i++) {
        char name[32];
        snprintf(name, sizeof(name), "f%03d.wav", i);
        big.push_back(MockFileEntry(name, false, 100 + i));
    }
    CreateTestDirectory("/", big);

    FileEntry entries[8];
    size_t total_count = 0;
    size_t entries_written = 0;
    bool result = ListDir("/", entries, 8, total_count, 500 - 4, entries_written);

    EXPECT_TRUE(result);
    EXPECT_EQ(500u, total_count) << "entries beyond the 500-entry bound are dropped";
    // Only 4 entries remain past start_index 496, and they are the LAST ones
    // the scan admitted (f252..f255).
    ASSERT_EQ(4u, entries_written);
    EXPECT_STREQ("f496.wav", entries[0].name);
    EXPECT_STREQ("f499.wav", entries[3].name);
}

// Test: a name longer than FileEntry::name (48 bytes) is truncated to 47
// characters plus NUL - not overflowed, and not dropped.
TEST_F(FsBrowseTest, OverlongNameIsTruncatedTo47Chars) {
    // 58 characters - well past the 48-byte field. Extension filtering runs
    // on the FULL name (so it still qualifies as .wav); only the stored copy
    // is cut, at 47 characters.
    const char* long_name = "abcdefghij_abcdefghij_abcdefghij_abcdefghij_abcdefghij.wav";  // 58 ch
    CreateTestDirectory("/", {MockFileEntry(long_name, false, 2048, true)});

    FileEntry entries[4];
    size_t total_count = 0;
    size_t entries_written = 0;
    ASSERT_TRUE(ListDir("/", entries, 4, total_count, 0, entries_written));
    ASSERT_EQ(1u, entries_written);

    char expected[48];
    std::memcpy(expected, long_name, 47);
    expected[47] = '\0';
    EXPECT_STREQ(expected, entries[0].name);
    EXPECT_EQ(47u, std::strlen(entries[0].name));
}

// Test: start_index at/past the end of the listing writes nothing but is
// still a successful (empty) page, so a paging UI can probe past the end.
TEST_F(FsBrowseTest, StartIndexBeyondEndYieldsEmptySuccessfulPage) {
    CreateTestDirectory("/",
                        {
                            MockFileEntry("a.wav", false, 1),
                            MockFileEntry("b.wav", false, 2),
                        });

    FileEntry entries[4];
    size_t total_count = 0;
    size_t entries_written = 999;
    EXPECT_TRUE(ListDir("/", entries, 4, total_count, 10, entries_written));
    EXPECT_EQ(2u, total_count);
    EXPECT_EQ(0u, entries_written);
}

// Test: page 2 of a subdirectory listing continues where page 1 (which
// forced ".." first) left off - names checked so an off-by-one in the ".."
// special-casing shows up as a duplicated or skipped file.
TEST_F(FsBrowseTest, SubdirectorySecondPageContinuesWithoutGapOrOverlap) {
    std::vector<MockFileEntry> files;
    for (int i = 0; i < 9; i++) {
        char name[32];
        snprintf(name, sizeof(name), "file%02d.wav", i);
        files.push_back(MockFileEntry(name, false, 1000 + i));
    }
    files.push_back(MockFileEntry(".", true));
    files.push_back(MockFileEntry("..", true));
    CreateTestDirectory("/SOUNDS", files);

    FileEntry page[5];
    size_t total_count = 0;
    size_t written = 0;

    // Page 1: file00..file04.
    ASSERT_TRUE(ListDir("/SOUNDS", page, 5, total_count, 0, written));
    ASSERT_EQ(5u, written);
    EXPECT_EQ(9u, total_count);
    EXPECT_STREQ("file00.wav", page[0].name);
    EXPECT_STREQ("file04.wav", page[4].name);

    // Page 2: file05..file08, no repeated or skipped entries.
    ASSERT_TRUE(ListDir("/SOUNDS", page, 5, total_count, 5, written));
    ASSERT_EQ(4u, written);
    EXPECT_STREQ("file05.wav", page[0].name);
    EXPECT_STREQ("file08.wav", page[3].name);
}

// Test: ListDir with long filenames (LFN support)
TEST_F(FsBrowseTest, LongFilenames) {
    CreateTestDirectory(
        "/",
        {
            MockFileEntry("very_long_filename_that_exceeds_8_3_format.wav", false, 2048, true),
            MockFileEntry("short.wav", false, 1024),
        });

    FileEntry entries[10];
    size_t total_count = 0;
    size_t entries_written = 0;

    bool result = ListDir("/", entries, 10, total_count, 0, entries_written);

    EXPECT_TRUE(result);
    EXPECT_EQ(2, total_count);
    EXPECT_EQ(2, entries_written);

    // Verify long filename is handled
    EXPECT_STREQ("very_long_filename_that_exceeds_8_3_format.wav", entries[0].name);
    EXPECT_STREQ("short.wav", entries[1].name);
}

// Test: ListDir case-insensitive WAV extension
TEST_F(FsBrowseTest, CaseInsensitiveWavExtension) {
    CreateTestDirectory("/",
                        {
                            MockFileEntry("test.WAV", false, 1024),
                            MockFileEntry("test.WaV", false, 2048),
                            MockFileEntry("test.wav", false, 4096),
                            MockFileEntry("test.txt", false, 512),  // Should be filtered
                        });

    FileEntry entries[10];
    size_t total_count = 0;
    size_t entries_written = 0;

    bool result = ListDir("/", entries, 10, total_count, 0, entries_written);

    EXPECT_TRUE(result);
    EXPECT_EQ(3, total_count);  // All .wav variants, .txt filtered
    EXPECT_EQ(3, entries_written);
}

TEST_F(FsBrowseTest, FiltersBeforePaginationAndKeepsDirectories) {
    CreateTestDirectory("/",
                        {MockFileEntry("Folder", true),
                         MockFileEntry("a.wav", false),
                         MockFileEntry("b.WXV", false),
                         MockFileEntry("c.sfz", false),
                         MockFileEntry("d.wav", false)});
    FileEntry entries[2]{};
    size_t total = 0, written = 0;
    ASSERT_TRUE(ListDir("/", entries, 2, total, 1, written, WaveX::Protocol::BrowseFilter::Voices));
    EXPECT_EQ(total, 3u);
    ASSERT_EQ(written, 2u);
    EXPECT_STREQ(entries[0].name, "b.WXV");
    EXPECT_STREQ(entries[1].name, "c.sfz");
    ASSERT_TRUE(
        ListDir("/", entries, 2, total, 0, written, WaveX::Protocol::BrowseFilter::Samples));
    EXPECT_EQ(total, 3u);
    ASSERT_EQ(written, 2u);
    EXPECT_STREQ(entries[0].name, "Folder");
    EXPECT_STREQ(entries[1].name, "a.wav");
}

// A scan stepped a few entries at a time ends with the same window and count
// as one ListDir call, keeps the directory open only while it runs, and
// spends at most the given number of reads per step.
TEST_F(FsBrowseTest, SteppedScanMatchesListDir) {
    std::vector<MockFileEntry> files;
    for (int i = 0; i < 40; i++) {
        char name[32];
        snprintf(name, sizeof(name), i % 3 ? "n%02d.txt" : "w%02d.wav", i);
        files.push_back(MockFileEntry(name, false, 100 + i));
    }
    files.push_back(MockFileEntry("Folder", true));
    CreateTestDirectory("/", files);

    FileEntry expected[5]{};
    size_t total = 0, written = 0;
    ASSERT_TRUE(
        ListDir("/", expected, 5, total, 3, written, WaveX::Protocol::BrowseFilter::Samples));

    FileEntry entries[5]{};
    DirScan scan;
    ASSERT_TRUE(scan.Begin("/", entries, 5, 3, WaveX::Protocol::BrowseFilter::Samples));
    EXPECT_TRUE(scan.Active());
    EXPECT_EQ(1u, MockFatFS::Instance().OpenDirectories());
    int steps = 0;
    while (!scan.Step(4))
        ++steps;
    EXPECT_GE(steps, 41 / 4 - 1) << "each step reads at most its budget";
    EXPECT_FALSE(scan.Active());
    EXPECT_EQ(0u, MockFatFS::Instance().OpenDirectories());
    EXPECT_TRUE(scan.Ok());
    EXPECT_EQ(total, scan.Total());
    ASSERT_EQ(written, scan.Written());
    for (size_t i = 0; i < written; ++i)
        EXPECT_STREQ(expected[i].name, entries[i].name);
    EXPECT_TRUE(scan.Step(4)) << "a finished scan stays finished";
}

TEST_F(FsBrowseTest, SteppedScanFailsOnAMidDirectoryError) {
    CreateTestDirectory("/",
                        {MockFileEntry("a.wav", false, 1),
                         MockFileEntry("b.wav", false, 2),
                         MockFileEntry("c.wav", false, 3),
                         MockFileEntry("d.wav", false, 4)});
    MockFatFS::Instance().FailReaddirAfter(3, FR_DISK_ERR);
    FileEntry entries[10]{};
    DirScan scan;
    ASSERT_TRUE(scan.Begin("/", entries, 10, 0, WaveX::Protocol::BrowseFilter::All));
    EXPECT_FALSE(scan.Step(2));
    EXPECT_TRUE(scan.Step(2));
    EXPECT_FALSE(scan.Ok());
    EXPECT_EQ(0u, scan.Total());
    EXPECT_EQ(0u, scan.Written());
    EXPECT_EQ(0u, MockFatFS::Instance().OpenDirectories());
}

TEST_F(FsBrowseTest, RestartingOrCancellingAScanClosesItsDirectory) {
    CreateTestDirectory("/", {MockFileEntry("a.wav", false, 1), MockFileEntry("b.wav", false, 2)});
    CreateTestDirectory("/Sub", {MockFileEntry("c.wav", false, 3)});
    FileEntry entries[10]{};
    DirScan scan;
    ASSERT_TRUE(scan.Begin("/", entries, 10, 0, WaveX::Protocol::BrowseFilter::All));
    EXPECT_FALSE(scan.Step(1));
    ASSERT_TRUE(scan.Begin("/Sub", entries, 10, 0, WaveX::Protocol::BrowseFilter::All));
    EXPECT_EQ(1u, MockFatFS::Instance().OpenDirectories());
    scan.Cancel();
    EXPECT_FALSE(scan.Active());
    EXPECT_EQ(0u, MockFatFS::Instance().OpenDirectories());
    EXPECT_TRUE(scan.Step(1)) << "a cancelled scan reads nothing more";

    MockFatFS::Instance().SetOpendirResult(FR_NOT_READY);
    EXPECT_FALSE(scan.Begin("/", entries, 10, 0, WaveX::Protocol::BrowseFilter::All));
    EXPECT_FALSE(scan.Active());
}
