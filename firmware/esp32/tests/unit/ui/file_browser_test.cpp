#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// Include mock headers to get type definitions
#include "../../mocks/esp32_mocks.h"
#include "comm/comm_interface_impl.h"
#include "comm/statistics.h"
#include "file_browser.h"
#include "lvgl.h"
#include "spi_protocol/protocol.h"
#include "ui_theme.h"

// wavex_ui_mark_content_changed and esp_timer_get_time are provided by
// ui_mocks.cpp / esp32_mocks.cpp; only the LVGL port lock has no other
// definition in the test build.
extern "C" {
void esp_lvgl_port_lock(void) {}
void esp_lvgl_port_unlock(void) {}
}

// Mock FreeRTOS
#include "freertos/FreeRTOS.h"

// Mock UI theme constants
#define UI_COLOR_CONTENT {0, 0, 0}
#define UI_PADDING_SMALL 4
#define UI_PADDING_MEDIUM 8
#define LV_ALIGN_TOP_LEFT 0
#define LV_PART_MAIN 0

class FileBrowserTest : public ::testing::Test {
   protected:
    void SetUp() override {
        // Reset any global state if needed
    }

    void TearDown() override {
        // Cleanup handled by test
    }

    // Helper to create a minimal browser structure for testing navigation logic
    wavex_file_browser_t* CreateMinimalBrowser(const char* path, uint32_t entry_count) {
        wavex_file_browser_t* browser = (wavex_file_browser_t*)malloc(sizeof(wavex_file_browser_t));
        if (!browser)
            return nullptr;

        memset(browser, 0, sizeof(wavex_file_browser_t));
        strncpy(browser->current_path, path, sizeof(browser->current_path) - 1);
        browser->current_path[sizeof(browser->current_path) - 1] = '\0';

        browser->entry_count = browser->loaded_entries = entry_count;
        browser->entries_per_page = 20;
        browser->selected_index = 0;
        browser->first_visible_index = 0;
        browser->visible_count = 8;

        // Allocate entries
        browser->entries = (wavex_file_entry_t*)malloc(entry_count * sizeof(wavex_file_entry_t));
        if (browser->entries) {
            for (uint32_t i = 0; i < entry_count; i++) {
                snprintf(
                    browser->entries[i].name, sizeof(browser->entries[i].name), "file%02u.wav", i);
                snprintf(browser->entries[i].path,
                         sizeof(browser->entries[i].path),
                         "%s/file%02u.wav",
                         path,
                         i);
                browser->entries[i].is_directory = false;
                browser->entries[i].size_bytes = 1000 + i;
            }
        }

        return browser;
    }

    void DestroyBrowser(wavex_file_browser_t* browser) {
        if (browser) {
            if (browser->entries) {
                free(browser->entries);
            }
            free(browser);
        }
    }
};

// Test: Navigate up from subdirectory
TEST_F(FileBrowserTest, NavigateUpFromSubdirectory) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/SOUNDS", 5);
    ASSERT_NE(browser, nullptr);

    // Navigation should update the path even if browse request fails
    wavex_file_browser_navigate_up(browser);

    // Check that path was updated correctly (browse request may fail in test environment)
    EXPECT_STREQ("/", browser->current_path);

    DestroyBrowser(browser);
}

// Test: Navigate up from root (should fail)
TEST_F(FileBrowserTest, NavigateUpFromRoot) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/", 5);
    ASSERT_NE(browser, nullptr);

    bool result = wavex_file_browser_navigate_up(browser);

    EXPECT_FALSE(result);
    EXPECT_STREQ("/", browser->current_path);  // Should remain at root

    DestroyBrowser(browser);
}

// Test: Navigate up from nested directory
TEST_F(FileBrowserTest, NavigateUpFromNestedDirectory) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/SOUNDS/DRUMS", 5);
    ASSERT_NE(browser, nullptr);

    // Navigation should update the path even if browse request fails
    wavex_file_browser_navigate_up(browser);

    // Check that path was updated correctly (browse request may fail in test environment)
    EXPECT_STREQ("/SOUNDS", browser->current_path);

    DestroyBrowser(browser);
}

// Test: Navigate down entry (move selection down)
TEST_F(FileBrowserTest, NavigateDownEntry) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/", 10);
    ASSERT_NE(browser, nullptr);
    browser->selected_index = 0;

    bool result = wavex_file_browser_navigate_down_entry(browser);

    EXPECT_TRUE(result);
    EXPECT_EQ(1u, browser->selected_index);

    DestroyBrowser(browser);
}

// Test: Navigate down entry at last position (should fail)
TEST_F(FileBrowserTest, NavigateDownEntryAtLast) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/", 10);
    ASSERT_NE(browser, nullptr);
    browser->selected_index = 9;  // Last entry

    bool result = wavex_file_browser_navigate_down_entry(browser);

    EXPECT_FALSE(result);
    EXPECT_EQ(9u, browser->selected_index);  // Should remain at last

    DestroyBrowser(browser);
}

// Test: Navigate up entry (move selection up)
TEST_F(FileBrowserTest, NavigateUpEntry) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/", 10);
    ASSERT_NE(browser, nullptr);
    browser->selected_index = 5;

    bool result = wavex_file_browser_navigate_up_entry(browser);

    EXPECT_TRUE(result);
    EXPECT_EQ(4u, browser->selected_index);

    DestroyBrowser(browser);
}

// Test: Navigate up entry at first position (should fail)
TEST_F(FileBrowserTest, NavigateUpEntryAtFirst) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/", 10);
    ASSERT_NE(browser, nullptr);
    browser->selected_index = 0;

    bool result = wavex_file_browser_navigate_up_entry(browser);

    EXPECT_FALSE(result);
    EXPECT_EQ(0u, browser->selected_index);  // Should remain at first

    DestroyBrowser(browser);
}

// Test: Navigate down entry with empty browser (should fail)
TEST_F(FileBrowserTest, NavigateDownEntryEmptyBrowser) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/", 0);
    ASSERT_NE(browser, nullptr);

    bool result = wavex_file_browser_navigate_down_entry(browser);

    EXPECT_FALSE(result);

    DestroyBrowser(browser);
}

// Test: Set selection with valid index
TEST_F(FileBrowserTest, SetSelectionValidIndex) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/", 10);
    ASSERT_NE(browser, nullptr);

    wavex_file_browser_set_selection(browser, 5);

    EXPECT_EQ(5u, browser->selected_index);

    DestroyBrowser(browser);
}

// Test: Set selection with invalid index (should be ignored)
TEST_F(FileBrowserTest, SetSelectionInvalidIndex) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/", 10);
    ASSERT_NE(browser, nullptr);
    browser->selected_index = 0;

    wavex_file_browser_set_selection(browser, 20);  // Invalid index

    EXPECT_EQ(0u, browser->selected_index);  // Should remain unchanged

    DestroyBrowser(browser);
}

// Test: Get selected entry
TEST_F(FileBrowserTest, GetSelectedEntry) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/", 10);
    ASSERT_NE(browser, nullptr);
    browser->selected_index = 3;

    const wavex_file_entry_t* entry = wavex_file_browser_get_selected(browser);

    ASSERT_NE(entry, nullptr);
    EXPECT_STREQ("file03.wav", entry->name);

    DestroyBrowser(browser);
}

// Test: Get selected index
TEST_F(FileBrowserTest, GetSelectedIndex) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/", 10);
    ASSERT_NE(browser, nullptr);
    browser->selected_index = 7;

    uint32_t index = wavex_file_browser_get_selected_index(browser);

    EXPECT_EQ(7u, index);

    DestroyBrowser(browser);
}

// Test: Viewport scrolling when selection moves above visible area
TEST_F(FileBrowserTest, ViewportScrollUp) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/", 20);
    ASSERT_NE(browser, nullptr);
    browser->selected_index = 10;
    browser->first_visible_index = 10;
    browser->visible_count = 8;

    // Move selection up above visible area
    browser->selected_index = 5;
    wavex_file_browser_set_selection(browser, 5);

    EXPECT_EQ(5u, browser->first_visible_index);  // Viewport should scroll up

    DestroyBrowser(browser);
}

// Test: Viewport scrolling when selection moves below visible area
TEST_F(FileBrowserTest, ViewportScrollDown) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/", 20);
    ASSERT_NE(browser, nullptr);
    browser->selected_index = 5;
    browser->first_visible_index = 5;
    browser->visible_count = 8;

    // Move selection down below visible area
    browser->selected_index = 15;
    wavex_file_browser_set_selection(browser, 15);

    // Viewport should scroll down to show selected entry
    uint32_t expected_first_visible = 15 - (browser->visible_count - 1);
    EXPECT_EQ(expected_first_visible, browser->first_visible_index);

    DestroyBrowser(browser);
}

// Test: Navigate to path
// The Card view of Sample -> Samples marks files already resident with a dot; the browser
// only keeps the hook (the row text itself is drawn through LVGL, which this stub build
// has no widgets for).
static bool markEven(const wavex_file_entry_t* entry, void* user) {
    ++*static_cast<int*>(user);
    return entry && (entry->size_bytes % 2) == 0;
}

TEST_F(FileBrowserTest, MarkedCallbackIsStoredAndAnswersPerEntry) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/samples", 4);
    ASSERT_NE(browser, nullptr);
    EXPECT_EQ(browser->marked_cb, nullptr);
    int asked = 0;
    wavex_file_browser_set_marked_callback(browser, markEven, &asked);
    ASSERT_NE(browser->marked_cb, nullptr);
    EXPECT_EQ(browser->marked_user_data, &asked);
    EXPECT_TRUE(browser->marked_cb(&browser->entries[0], &asked));   // 1000 bytes
    EXPECT_FALSE(browser->marked_cb(&browser->entries[1], &asked));  // 1001 bytes
    EXPECT_EQ(asked, 2);
    wavex_file_browser_set_marked_callback(browser, nullptr, nullptr);
    EXPECT_EQ(browser->marked_cb, nullptr);
    free(browser->entries);
    free(browser);
}

TEST_F(FileBrowserTest, NavigateToPath) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/", 5);
    ASSERT_NE(browser, nullptr);

    // The return value was previously computed and discarded, so the
    // function's contract in the mocked environment was untested and a change
    // to it could not fail anything. Pin it: the listing refresh needs
    // inter-MCU traffic that the mock does not answer, so the call reports
    // failure while still having updated the path.
    const bool result = wavex_file_browser_navigate_to(browser, "/SOUNDS");
    EXPECT_FALSE(result) << "navigate_to unexpectedly reported success without a browse response";
    EXPECT_STREQ("/SOUNDS", browser->current_path);

    DestroyBrowser(browser);
}

// Test: Multiple navigate down operations
TEST_F(FileBrowserTest, MultipleNavigateDown) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/", 10);
    ASSERT_NE(browser, nullptr);
    browser->selected_index = 0;

    // Navigate down 5 times
    for (int i = 0; i < 5; i++) {
        bool result = wavex_file_browser_navigate_down_entry(browser);
        EXPECT_TRUE(result);
        EXPECT_EQ((uint32_t)(i + 1), browser->selected_index);
    }

    EXPECT_EQ(5u, browser->selected_index);

    DestroyBrowser(browser);
}

// Test: Multiple navigate up operations
TEST_F(FileBrowserTest, MultipleNavigateUp) {
    wavex_file_browser_t* browser = CreateMinimalBrowser("/", 10);
    ASSERT_NE(browser, nullptr);
    browser->selected_index = 9;

    // Navigate up 5 times
    for (int i = 0; i < 5; i++) {
        bool result = wavex_file_browser_navigate_up_entry(browser);
        EXPECT_TRUE(result);
        EXPECT_EQ((uint32_t)(9 - i - 1), browser->selected_index);
    }

    EXPECT_EQ(4u, browser->selected_index);

    DestroyBrowser(browser);
}

// ===========================================================================
// Browse-response path: a browser created over a REAL CommInterfaceImpl and
// StatisticsManager, fed real wire payloads through the same listener slot
// production uses. This exercises file_browser.cpp's response parsing,
// pagination, ".." sorting, and truncation handling - the logic the
// navigation tests above cannot reach.
// ===========================================================================

using WaveX::Protocol::BrowseRespHeader;
using WaveX::Protocol::FileEntryWire;
using WaveX::Test::GetInterMcuCapture;
using WaveX::Test::ResetInterMcuCapture;

namespace {

std::vector<uint8_t> BuildBrowsePayload(uint32_t total_count,
                                        const std::vector<FileEntryWire>& entries) {
    BrowseRespHeader header(total_count, static_cast<uint8_t>(entries.size()));
    std::vector<uint8_t> payload(sizeof(header) + entries.size() * sizeof(FileEntryWire));
    memcpy(payload.data(), &header, sizeof(header));
    if (!entries.empty()) {
        memcpy(payload.data() + sizeof(header),
               entries.data(),
               entries.size() * sizeof(FileEntryWire));
    }
    return payload;
}

}  // namespace

static std::vector<uint8_t> Correlate(std::vector<uint8_t> payload) {
    const auto& capture = GetInterMcuCapture();
    WaveX::Protocol::BrowsePageHeader page;
    page.request_id = capture.browse_request_id;
    page.start_index = capture.browse_req_start_index;
    page.filter = capture.browse_req_filter;
    payload.insert(payload.begin(), sizeof(page), 0);
    memcpy(payload.data(), &page, sizeof(page));
    return payload;
}

class FileBrowserResponseTest : public ::testing::Test {
   protected:
    void SetUp() override {
        ResetInterMcuCapture();
        stats_ = new StatisticsManager();
        comm_ = new WaveX::Comm::CommInterfaceImpl(*stats_);

        config_ = wavex_file_browser_config_t{};
        config_.root_path = "/";
        config_.filter = WaveX::Protocol::BrowseFilter::Samples;
        config_.max_entries = WaveX::Protocol::BROWSE_DIRECTORY_ENTRY_LIMIT;
        config_.show_hidden = false;
        config_.comm_interface = comm_;

        browser_ = wavex_file_browser_create(reinterpret_cast<lv_obj_t*>(&parent_), &config_);
        ASSERT_NE(browser_, nullptr);
    }

    void TearDown() override {
        if (browser_) {
            wavex_file_browser_destroy(browser_);
        }
        delete comm_;
        comm_ = nullptr;
        delete stats_;
        stats_ = nullptr;
    }

    // Delivers a browse response exactly the way the UART RX task does: via
    // the statistics manager's listener slot.
    void Respond(uint32_t total_count, const std::vector<FileEntryWire>& entries) {
        std::vector<uint8_t> payload = Correlate(BuildBrowsePayload(total_count, entries));
        stats_->invoke_browse_resp_callback(payload.data(), payload.size());
        wavex_file_browser_process_pending_updates(browser_);
    }

    int parent_ = 0;  // opaque dummy for the LVGL mock
    StatisticsManager* stats_ = nullptr;
    WaveX::Comm::CommInterfaceImpl* comm_ = nullptr;
    wavex_file_browser_config_t config_{};
    wavex_file_browser_t* browser_ = nullptr;
};

TEST_F(FileBrowserResponseTest, CreateSendsInitialBrowseRequestForRoot) {
    const auto& cap = GetInterMcuCapture();
    EXPECT_EQ(cap.browse_req_calls, 1);
    EXPECT_STREQ(cap.browse_req_path, "/");
    EXPECT_EQ(cap.browse_req_start_index, 0);
    // Unknown storage state must present as mounted until told otherwise.
    EXPECT_TRUE(wavex_file_browser_is_storage_mounted(browser_));
}

TEST_F(FileBrowserResponseTest, SinglePageResponsePopulatesEntriesWithMetadata) {
    Respond(2,
            {FileEntryWire(1, 0, "DRUMS"), FileEntryWire(0, 88200, "kick.wav", 44100, 2, 16, 500)});

    ASSERT_EQ(wavex_file_browser_get_entry_count(browser_), 2u);

    const wavex_file_entry_t* dir = wavex_file_browser_get_entry(browser_, 0);
    ASSERT_NE(dir, nullptr);
    EXPECT_STREQ(dir->name, "DRUMS");
    EXPECT_TRUE(dir->is_directory);

    const wavex_file_entry_t* file = wavex_file_browser_get_entry(browser_, 1);
    ASSERT_NE(file, nullptr);
    EXPECT_STREQ(file->name, "kick.wav");
    EXPECT_FALSE(file->is_directory);
    EXPECT_EQ(file->size_bytes, 88200u);
    EXPECT_EQ(file->sample_rate, 44100u);
    EXPECT_EQ(file->channels, 2);
    EXPECT_EQ(file->bits_per_sample, 16);
    EXPECT_EQ(file->duration_ms, 500u);
}

// A leading slash in the wire name (the Daisy sometimes sends one) must be
// stripped, and paths under a subdirectory must join without double slashes.
TEST_F(FileBrowserResponseTest, SubdirectoryPathsAreJoinedCorrectly) {
    wavex_file_browser_navigate_to(browser_, "/SOUNDS");
    Respond(2, {FileEntryWire(0, 100, "/kick.wav"), FileEntryWire(0, 200, "snare.wav")});

    ASSERT_EQ(wavex_file_browser_get_entry_count(browser_), 2u);
    const wavex_file_entry_t* first = wavex_file_browser_get_entry(browser_, 0);
    ASSERT_NE(first, nullptr);
    EXPECT_STREQ(first->name, "kick.wav") << "leading slash was not stripped";
    EXPECT_STREQ(first->path, "/SOUNDS/kick.wav");
    const wavex_file_entry_t* second = wavex_file_browser_get_entry(browser_, 1);
    ASSERT_NE(second, nullptr);
    EXPECT_STREQ(second->path, "/SOUNDS/snare.wav");
}

// At root the join must produce "/name", not "//name" (the pre-fix behavior:
// the leading slash was stripped from the name, then "%s/%s" of "/" + name
// doubled it back).
TEST_F(FileBrowserResponseTest, RootPathsAreJoinedWithoutDoubleSlash) {
    Respond(2, {FileEntryWire(0, 100, "/kick.wav"), FileEntryWire(1, 0, "DRUMS")});

    ASSERT_EQ(wavex_file_browser_get_entry_count(browser_), 2u);
    const wavex_file_entry_t* file = wavex_file_browser_get_entry(browser_, 0);
    ASSERT_NE(file, nullptr);
    EXPECT_STREQ(file->path, "/kick.wav");
    const wavex_file_entry_t* dir = wavex_file_browser_get_entry(browser_, 1);
    ASSERT_NE(dir, nullptr);
    EXPECT_STREQ(dir->path, "/DRUMS");
}

// ".." must be hoisted to the top of the first page when not at root, so the
// user can always leave a directory without scrolling.
TEST_F(FileBrowserResponseTest, DirectoryIndicesPreserveBackendIdentity) {
    wavex_file_browser_navigate_to(browser_, "/SOUNDS");
    Respond(3,
            {FileEntryWire(0, 100, "a.wav"),
             FileEntryWire(1, 0, ".."),
             FileEntryWire(0, 200, "b.wav")});

    ASSERT_EQ(wavex_file_browser_get_entry_count(browser_), 3u);
    EXPECT_STREQ(wavex_file_browser_get_entry(browser_, 0)->name, "a.wav");
    EXPECT_STREQ(wavex_file_browser_get_entry(browser_, 1)->name, "..");
    EXPECT_STREQ(wavex_file_browser_get_entry(browser_, 2)->name, "b.wav");
}

TEST_F(FileBrowserResponseTest, FetchesOnlySelectedWindowAndPreservesDirectoryIdentity) {
    unsigned directory_notifications = 0;
    wavex_file_browser_set_directory_changed_callback(
        browser_,
        [](const char*, void* context) { ++*static_cast<unsigned*>(context); },
        &directory_notifications);
    const auto& cap = GetInterMcuCapture();
    auto page = [](unsigned first, unsigned last) {
        std::vector<FileEntryWire> entries;
        for (unsigned i = first; i < last; ++i) {
            char name[20];
            std::snprintf(name, sizeof(name), "f%02u.wav", i);
            entries.emplace_back(0, 100, name);
        }
        return entries;
    };
    Respond(25, page(0, 20));
    EXPECT_EQ(browser_->entry_count, 25u);
    EXPECT_EQ(browser_->loaded_entries, 20u);
    EXPECT_EQ(cap.browse_req_calls, 1);
    wavex_file_browser_set_selection(browser_, 24);
    EXPECT_EQ(cap.browse_req_start_index, 20);
    EXPECT_EQ(wavex_file_browser_get_selected(browser_), nullptr);
    Respond(25, page(20, 25));
    ASSERT_NE(wavex_file_browser_get_selected(browser_), nullptr);
    EXPECT_STREQ(wavex_file_browser_get_selected(browser_)->name, "f24.wav");
    EXPECT_EQ(wavex_file_browser_get_entry(browser_, 0), nullptr);
    EXPECT_EQ(browser_->loaded_entries, 5u);
    wavex_file_browser_set_selection(browser_, 1);
    EXPECT_EQ(cap.browse_req_start_index, 0);
    Respond(25, page(0, 20));
    EXPECT_EQ(directory_notifications, 1u);
    EXPECT_EQ(browser_->selected_index, 1u);
    EXPECT_STREQ(wavex_file_browser_get_selected(browser_)->name, "f01.wav");
}
TEST_F(FileBrowserResponseTest, DirectoryChangePublishesOnlyAfterAcceptedListing) {
    unsigned notifications = 0;
    wavex_file_browser_set_directory_changed_callback(
        browser_,
        [](const char*, void* context) { ++*static_cast<unsigned*>(context); },
        &notifications);
    Respond(1, {FileEntryWire(0, 100, "old.wav")});
    EXPECT_EQ(notifications, 1u);
    ASSERT_TRUE(wavex_file_browser_navigate_to(browser_, "/NEW"));
    EXPECT_EQ(notifications, 1u);
    Respond(1, {FileEntryWire(0, 100, "new.wav")});
    EXPECT_EQ(notifications, 2u);
    EXPECT_STREQ(wavex_file_browser_get_current_path(browser_), "/NEW");
}

// An empty listing is authoritative and can arrive UNSOLICITED (SD ejected):
// it must clear the stale listing and reset the selection.
TEST_F(FileBrowserResponseTest, StorageLossClearsStaleListing) {
    Respond(2, {FileEntryWire(0, 100, "a.wav"), FileEntryWire(0, 200, "b.wav")});
    ASSERT_EQ(wavex_file_browser_get_entry_count(browser_), 2u);
    wavex_file_browser_set_selection(browser_, 1);

    stats_->invoke_storage_status_callback(false);
    wavex_file_browser_process_pending_updates(browser_);

    EXPECT_EQ(wavex_file_browser_get_entry_count(browser_), 0u);
    EXPECT_EQ(wavex_file_browser_get_selected_index(browser_), 0u);
    EXPECT_EQ(wavex_file_browser_get_selected(browser_), nullptr);
}

// Truncated / malformed payloads must be rejected without touching memory
// past the buffer; the browser presents an empty (error) listing.
TEST_F(FileBrowserResponseTest, MalformedPayloadsAreRejected) {
    Respond(1, {FileEntryWire(0, 100, "a.wav")});
    ASSERT_EQ(wavex_file_browser_get_entry_count(browser_), 1u);

    // Shorter than the header.
    uint8_t junk[3] = {0x01, 0x02, 0x03};
    stats_->invoke_browse_resp_callback(junk, sizeof(junk));
    wavex_file_browser_process_pending_updates(browser_);
    EXPECT_EQ(wavex_file_browser_get_entry_count(browser_), 1u);

    // Header claims more entries than the payload carries. Refresh first so
    // the browser is in a clean listing cycle.
    wavex_file_browser_refresh(browser_);
    Respond(1, {FileEntryWire(0, 100, "a.wav")});
    ASSERT_EQ(wavex_file_browser_get_entry_count(browser_), 1u);
    std::vector<uint8_t> lying = BuildBrowsePayload(5, {FileEntryWire(0, 100, "a.wav")});
    BrowseRespHeader bad_header(5, 5);  // claims 5 entries, carries 1
    memcpy(lying.data(), &bad_header, sizeof(bad_header));
    lying = Correlate(lying);
    stats_->invoke_browse_resp_callback(lying.data(), lying.size());
    wavex_file_browser_process_pending_updates(browser_);
    EXPECT_EQ(wavex_file_browser_get_entry_count(browser_), 1u);
}

// A name at the wire-format maximum (47 chars + NUL) must survive intact,
// and a full path longer than the 96-byte path field must be truncated with
// termination, not overflowed.
TEST_F(FileBrowserResponseTest, NamesAtBufferLimitAreBoundedAndTerminated) {
    std::string long_name(43, 'n');
    long_name += ".wav";  // 47 chars: the longest name the wire can carry
    ASSERT_EQ(long_name.size(), 47u);

    std::string deep_path = "/";
    deep_path += std::string(70, 'd');  // 71-char directory path
    wavex_file_browser_navigate_to(browser_, deep_path.c_str());

    Respond(1, {FileEntryWire(0, 100, long_name.c_str())});

    ASSERT_EQ(wavex_file_browser_get_entry_count(browser_), 1u);
    const wavex_file_entry_t* entry = wavex_file_browser_get_entry(browser_, 0);
    ASSERT_NE(entry, nullptr);
    EXPECT_STREQ(entry->name, long_name.c_str());

    // 71 (dir) + 1 (slash) + 47 (name) = 119 > 95: must truncate in-bounds.
    EXPECT_EQ(strlen(entry->path), sizeof(entry->path) - 1);
    EXPECT_EQ(strncmp(entry->path, deep_path.c_str(), deep_path.size()), 0);
}

TEST_F(FileBrowserResponseTest, MaxEntriesCapIsRespected) {
    // Rebuild with a small cap.
    wavex_file_browser_destroy(browser_);
    config_.max_entries = 5;
    browser_ = wavex_file_browser_create(reinterpret_cast<lv_obj_t*>(&parent_), &config_);
    ASSERT_NE(browser_, nullptr);

    std::vector<FileEntryWire> page;
    for (int i = 0; i < 10; ++i) {
        char name[16];
        snprintf(name, sizeof(name), "f%02d.wav", i);
        page.push_back(FileEntryWire(0, 100, name));
    }
    Respond(10, page);

    EXPECT_EQ(wavex_file_browser_get_entry_count(browser_), 5u);
    // The cap also ends pagination: no follow-up request for entries that
    // could never be stored.
    EXPECT_EQ(GetInterMcuCapture().browse_req_calls, 2);  // create + rebuild only
}

// SD-eject then re-insert: the mounted flag must track the notifications, and
// a re-insert must re-list the current directory automatically.
TEST_F(FileBrowserResponseTest, StorageStatusUpdatesFlagAndRelistsOnMount) {
    const auto& cap = GetInterMcuCapture();
    ASSERT_EQ(cap.browse_req_calls, 1);

    stats_->invoke_storage_status_callback(false);
    wavex_file_browser_process_pending_updates(browser_);
    EXPECT_FALSE(wavex_file_browser_is_storage_mounted(browser_));
    EXPECT_EQ(cap.browse_req_calls, 1) << "loss must not trigger a re-list";

    stats_->invoke_storage_status_callback(true);
    wavex_file_browser_process_pending_updates(browser_);
    EXPECT_TRUE(wavex_file_browser_is_storage_mounted(browser_));
    EXPECT_EQ(cap.browse_req_calls, 2) << "re-insert must re-list";
    EXPECT_STREQ(cap.browse_req_path, "/");
}

// Destroy must deregister both listeners BEFORE freeing: a response arriving
// after destroy (reachable by pressing Back mid-pagination) must be a no-op,
// not a write through freed memory.
TEST_F(FileBrowserResponseTest, DestroyDeregistersListeners) {
    wavex_file_browser_destroy(browser_);
    browser_ = nullptr;

    Respond(1, {FileEntryWire(0, 100, "late.wav")});
    stats_->invoke_storage_status_callback(true);
    wavex_file_browser_process_pending_updates(browser_);
    // Reaching here without touching freed memory is the point; ASan/valgrind
    // turns a regression into a hard failure.
    SUCCEED();
}

// The callback allocates one 20-entry page. A fully-sized payload with a
// larger count must be rejected, not parsed partially and then copied using
// the original wire count (which reads beyond the temporary allocation).
TEST_F(FileBrowserResponseTest, OversizedPageIsRejectedBeforeCopyingTemporaryEntries) {
    std::vector<FileEntryWire> page(21, FileEntryWire(0, 100, "kick.wav"));
    Respond(21, page);
    EXPECT_EQ(wavex_file_browser_get_entry_count(browser_), 0u);
    EXPECT_EQ(browser_->loaded_entries, 0u);
    EXPECT_EQ(GetInterMcuCapture().browse_req_calls, 1);
}

TEST_F(FileBrowserResponseTest, FullSizePageRetainsEveryEntry) {
    std::vector<FileEntryWire> page(20, FileEntryWire(0, 100, "kick.wav"));
    Respond(20, page);
    EXPECT_EQ(wavex_file_browser_get_entry_count(browser_), 20u);
    EXPECT_EQ(browser_->loaded_entries, 20u);
    EXPECT_EQ(GetInterMcuCapture().browse_req_calls, 1);
}

TEST_F(FileBrowserResponseTest, UnterminatedWireNameIsBoundedEvenInDebugLogging) {
    auto payload = BuildBrowsePayload(1, {FileEntryWire()});
    std::fill(payload.begin() + sizeof(BrowseRespHeader), payload.end(), 'n');
    payload = Correlate(payload);
    stats_->invoke_browse_resp_callback(payload.data(), payload.size());
    wavex_file_browser_process_pending_updates(browser_);
    ASSERT_EQ(wavex_file_browser_get_entry_count(browser_), 1u);
    const auto* entry = wavex_file_browser_get_entry(browser_, 0);
    ASSERT_NE(entry, nullptr);
    EXPECT_EQ(strlen(entry->name), sizeof(entry->name) - 1);
    EXPECT_EQ(std::string(entry->name), std::string(47, 'n'));
}

// Every supported directory index remains selectable, including the final
// partial page. The next request must never wrap its one-byte wire index.
TEST_F(FileBrowserResponseTest, DirectoryBoundariesUseWideIndicesAndOneWindow) {
    const auto& capture = GetInterMcuCapture();
    for (unsigned count: {255u, 256u, 257u, 500u}) {
        wavex_file_browser_refresh(browser_);
        for (unsigned start = 0; start < count; start += 20) {
            if (start)
                wavex_file_browser_set_selection(browser_, start);
            ASSERT_EQ(capture.browse_req_start_index, start);
            std::vector<FileEntryWire> entries;
            for (unsigned index = start; index < start + 20 && index < count; ++index) {
                char name[20];
                std::snprintf(name, sizeof(name), "kit%03u.wxv", index);
                entries.emplace_back(0, 100, name);
            }
            Respond(count, entries);
            EXPECT_LE(browser_->loaded_entries, 20u);
        }
        wavex_file_browser_set_selection(browser_, count - 1);
        const auto* selected = wavex_file_browser_get_selected(browser_);
        ASSERT_NE(selected, nullptr);
        char expected[20];
        std::snprintf(expected, sizeof(expected), "kit%03u.wxv", count - 1);
        EXPECT_STREQ(selected->name, expected);
        EXPECT_EQ(browser_->entry_count, count);
    }
}

TEST_F(FileBrowserResponseTest, ReceiveDoesNotMutateUiStateUntilService) {
    const auto payload = Correlate(BuildBrowsePayload(1, {FileEntryWire(0, 100, "deferred.wav")}));
    stats_->invoke_browse_resp_callback(payload.data(), payload.size());
    EXPECT_EQ(browser_->entry_count, 0u);
    wavex_file_browser_process_pending_updates(browser_);
    ASSERT_EQ(browser_->entry_count, 1u);
    EXPECT_STREQ(browser_->entries[0].name, "deferred.wav");
    stats_->invoke_storage_status_callback(false);
    EXPECT_TRUE(browser_->storage_mounted);
    wavex_file_browser_process_pending_updates(browser_);
    EXPECT_FALSE(browser_->storage_mounted);
    EXPECT_EQ(browser_->entry_count, 0u);
}
TEST_F(FileBrowserResponseTest, ReplyOverflowClearsListingInsteadOfPublishingPartialState) {
    const auto payload = Correlate(BuildBrowsePayload(1, {FileEntryWire(0, 100, "queued.wav")}));
    for (int i = 0; i < 5; ++i)
        stats_->invoke_browse_resp_callback(payload.data(), payload.size());
    wavex_file_browser_process_pending_updates(browser_);
    EXPECT_EQ(browser_->entry_count, 0u);
    EXPECT_FALSE(wavex_file_browser_loading(browser_));
}

TEST_F(FileBrowserResponseTest, RejectsPreviousDirectoryPageAndDuplicateReply) {
    Respond(25, std::vector<FileEntryWire>(20, FileEntryWire(0, 100, "old.wav")));
    const auto old_tail =
        Correlate(BuildBrowsePayload(25, {FileEntryWire(0, 100, "old-tail.wav")}));
    ASSERT_TRUE(wavex_file_browser_navigate_to(browser_, "/NEW"));
    stats_->invoke_browse_resp_callback(old_tail.data(), old_tail.size());
    wavex_file_browser_process_pending_updates(browser_);
    EXPECT_EQ(browser_->entry_count, 0u);
    EXPECT_TRUE(wavex_file_browser_loading(browser_));
    const auto fresh = Correlate(BuildBrowsePayload(1, {FileEntryWire(0, 100, "new.wav")}));
    stats_->invoke_browse_resp_callback(fresh.data(), fresh.size());
    wavex_file_browser_process_pending_updates(browser_);
    ASSERT_EQ(browser_->entry_count, 1u);
    EXPECT_STREQ(browser_->entries[0].path, "/NEW/new.wav");
    stats_->invoke_browse_resp_callback(fresh.data(), fresh.size());
    wavex_file_browser_process_pending_updates(browser_);
    EXPECT_EQ(browser_->entry_count, 1u);
}

TEST_F(FileBrowserResponseTest, MissingPageRetriesWithFreshIdsAndEventuallyFailsClosed) {
    const auto old = Correlate(BuildBrowsePayload(1, {FileEntryWire(0, 100, "old.wav")}));
    const auto first_id = browser_->request_id;
    browser_->request_started_ms -= 1500;
    wavex_file_browser_process_pending_updates(browser_);
    EXPECT_NE(browser_->request_id, first_id);
    EXPECT_EQ(browser_->request_attempts, 2);
    stats_->invoke_browse_resp_callback(old.data(), old.size());
    wavex_file_browser_process_pending_updates(browser_);
    EXPECT_EQ(browser_->entry_count, 0u);
    browser_->request_started_ms -= 1500;
    wavex_file_browser_process_pending_updates(browser_);
    EXPECT_EQ(browser_->request_attempts, 3);
    browser_->request_started_ms -= 1500;
    wavex_file_browser_process_pending_updates(browser_);
    EXPECT_TRUE(browser_->browse_failed);
    EXPECT_FALSE(wavex_file_browser_loading(browser_));
    EXPECT_EQ(wavex_file_browser_get_selected(browser_), nullptr);
    EXPECT_TRUE(wavex_file_browser_refresh(browser_));
    Respond(1, {FileEntryWire(0, 100, "new.wav")});
    EXPECT_FALSE(browser_->browse_failed);
    ASSERT_EQ(browser_->entry_count, 1u);
    EXPECT_STREQ(browser_->entries[0].name, "new.wav");
}
TEST_F(FileBrowserResponseTest, LaterPageLossClearsPartialSelectionAndCardRemovalStopsRetry) {
    std::vector<FileEntryWire> page;
    for (unsigned i = 0; i < browser_->entries_per_page; ++i)
        page.push_back(FileEntryWire(0, 100, "a.wav"));
    Respond(40, page);
    wavex_file_browser_set_selection(browser_, 20);
    ASSERT_GT(browser_->entry_count, 0u);
    for (unsigned i = 0; i < 3; ++i) {
        browser_->request_started_ms -= 1500;
        wavex_file_browser_process_pending_updates(browser_);
    }
    EXPECT_TRUE(browser_->browse_failed);
    EXPECT_EQ(wavex_file_browser_get_selected(browser_), nullptr);
    wavex_file_browser_refresh(browser_);
    stats_->invoke_storage_status_callback(false);
    wavex_file_browser_process_pending_updates(browser_);
    const auto calls = GetInterMcuCapture().browse_req_calls;
    browser_->request_started_ms -= 1500;
    wavex_file_browser_process_pending_updates(browser_);
    EXPECT_EQ(GetInterMcuCapture().browse_req_calls, calls);
}

TEST_F(FileBrowserResponseTest, QueueRejectionIsPacedAndRecoversWithoutAcceptingOldReply) {
    GetInterMcuCapture().send_result = ESP_FAIL;
    EXPECT_TRUE(wavex_file_browser_refresh(browser_));
    EXPECT_EQ(browser_->request_id, 0u);
    EXPECT_TRUE(wavex_file_browser_loading(browser_));
    const auto calls = GetInterMcuCapture().browse_req_calls;
    wavex_file_browser_process_pending_updates(browser_);
    EXPECT_EQ(GetInterMcuCapture().browse_req_calls, calls);
    GetInterMcuCapture().send_result = ESP_OK;
    browser_->request_started_ms -= 1500;
    wavex_file_browser_process_pending_updates(browser_);
    EXPECT_NE(browser_->request_id, 0u);
    Respond(1, {FileEntryWire(0, 100, "recovered.wav")});
    EXPECT_EQ(browser_->entry_count, 1u);
    EXPECT_FALSE(wavex_file_browser_loading(browser_));
}

TEST_F(FileBrowserTest, AccumulatedEncoderMovementPreservesAllDetents) {
    auto* browser = CreateMinimalBrowser("/", 20);
    ASSERT_NE(browser, nullptr);
    wavex_file_browser_move_selection(browser, 15);
    EXPECT_EQ(browser->selected_index, 15u);
    wavex_file_browser_move_selection(browser, -12);
    EXPECT_EQ(browser->selected_index, 3u);
    wavex_file_browser_move_selection(browser, 100);
    EXPECT_EQ(browser->selected_index, 19u);
    wavex_file_browser_move_selection(browser, -100);
    EXPECT_EQ(browser->selected_index, 0u);
    DestroyBrowser(browser);
}
