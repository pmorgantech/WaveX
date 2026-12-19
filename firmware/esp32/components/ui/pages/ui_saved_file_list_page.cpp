#include "ui/ui_saved_file_list_page.h"

#include "debug/console_command.h"
#include "file_browser.h"
#include "ui/ui_api.h"
#include "ui/ui_navigator.h"
#include "ui_theme.h"

#include "wxcf/pattern_file.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace wavex_ui {
namespace {
class SavedFileListPage : public UIPage {
   public:
    SavedFileListPage(const SavedFileListConfig& config,
                      std::function<void(const char*)> selected,
                      uint32_t& index)
        : config_(config), selected_(std::move(selected)), saved_index_(index) {}
    const char* name() const override { return config_.title; }
    const char* contextLine() const override {
        if (!browser_ || wavex_file_browser_loading(browser_))
            return "Loading saved files...";
        if (browser_->browse_failed)
            return "Could not read the card. Push to retry.";
        return hasFiles() ? config_.context : config_.empty;
    }
    void onEnter(lv_obj_t* parent) override {
        root_ = lv_obj_create(parent);
        ui_theme_apply_container_style(root_, false);
        lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
        wavex_file_browser_config_t config{};
        config.root_path = config_.folder;
        config.filter = config_.filter;
        config.max_entries = WaveX::Protocol::BROWSE_DIRECTORY_ENTRY_LIMIT;
        config.comm_interface = uiContext().comm;
        browser_ = wavex_file_browser_create(root_, &config);
        timer_ = lv_timer_create(
            [](lv_timer_t* t) {
                auto& self = *static_cast<SavedFileListPage*>(lv_timer_get_user_data(t));
                if (self.browser_) {
                    wavex_file_browser_process_pending_updates(self.browser_);
                    if (!self.restored_ && !wavex_file_browser_loading(self.browser_) &&
                        !self.browser_->browse_failed) {
                        self.restored_ = true;
                        if (self.saved_index_ < self.browser_->entry_count)
                            wavex_file_browser_set_selection(self.browser_, self.saved_index_);
                    }
                }
                UINavigator::instance().refreshSoftkeys();
            },
            100,
            this);
    }
    void onExit() override {
        if (timer_)
            lv_timer_delete(timer_);
        timer_ = nullptr;
        if (browser_ && !wavex_file_browser_loading(browser_) && !browser_->browse_failed &&
            browser_->entry_count)
            saved_index_ = wavex_file_browser_get_selected_index(browser_);
        wavex_file_browser_destroy(browser_);
        browser_ = nullptr;
        if (root_)
            lv_obj_delete(root_);
        root_ = nullptr;
    }
    // NAV_A walks one file; NAV_B walks a page of 20. Either push loads the selection.
    void onInput(const InputEvent& event) override {
        const int steps = event.steps();
        if (steps && browser_ && !wavex_file_browser_loading(browser_)) {
            const int unit = event.isNavBTurn() ? static_cast<int>(browser_->entries_per_page) : 1;
            wavex_file_browser_move_selection(browser_, steps * unit);
        } else if (event.isPush() && browser_) {
            if (browser_->browse_failed)
                wavex_file_browser_refresh(browser_);
            else
                choose();
        }
        UINavigator::instance().refreshSoftkeys();
    }
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        char stem[24];
        keys[0] = {"Cancel", [] { UINavigator::instance().pop(); }};
        keys[5] = {"Load",
                   [this] { choose(); },
                   selectedStem(stem),
                   "Select a saved file",
                   false,
                   SoftkeyRole::Primary};
        return keys;
    }

    size_t consoleState(char* out, size_t cap, size_t len) override {
        using namespace WaveX::Debug;
        char stem[24];
        const bool ready =
            browser_ && !wavex_file_browser_loading(browser_) && !browser_->browse_failed;
        len = AppendKvInt(out, cap, len, "listready", ready);
        len = AppendKvInt(out, cap, len, "listfailed", browser_ && browser_->browse_failed);
        len = AppendKvInt(out, cap, len, "listcount", ready ? fileCount() : 0);
        len = AppendKvInt(out, cap, len, "listwindow", browser_ ? browser_->entries_per_page : 0);
        return AppendKvText(out, cap, len, "listsel", selectedStem(stem) ? stem : "");
    }
    // SELECT <name> moves the selection to that file (spaces and underscores match) when it
    // is in the loaded window; SEEK <index> selects an entry, fetching its window.
    bool consoleCommand(const char* args, char* reply, size_t cap) override {
        if (!args || !browser_ || wavex_file_browser_loading(browser_) || browser_->browse_failed)
            return false;
        if (!std::strncmp(args, "SEEK ", 5)) {
            const long index = std::strtol(args + 5, nullptr, 10);
            if (index < 0 || static_cast<uint32_t>(index) >= browser_->entry_count)
                return false;
            wavex_file_browser_set_selection(browser_, static_cast<uint32_t>(index));
            UINavigator::instance().refreshSoftkeys();
            std::snprintf(reply, cap, "ok");
            return true;
        }
        if (std::strncmp(args, "SELECT ", 7))
            return false;
        // Only the current window is resident: entries[] holds one page, not entry_count.
        const uint32_t first = browser_->current_page * browser_->entries_per_page;
        for (uint32_t i = first; i < first + browser_->loaded_entries; ++i) {
            char stem[24];
            const auto* entry = wavex_file_browser_get_entry(browser_, i);
            if (entry && !entry->is_directory &&
                WaveX::Protocol::BrowseStemOf(entry->name, config_.extension, stem, sizeof(stem)) &&
                sameName(stem, args + 7)) {
                wavex_file_browser_set_selection(browser_, i);
                UINavigator::instance().refreshSoftkeys();
                std::snprintf(reply, cap, "ok");
                return true;
            }
        }
        return false;
    }

   private:
    static bool sameName(const char* a, const char* b) {
        for (; *a && *b; ++a, ++b) {
            const char x = *a == ' ' ? '_' : *a;
            const char y = *b == ' ' ? '_' : *b;
            if ((x | 0x20) != (y | 0x20))
                return false;
        }
        return !*a && !*b;
    }
    // The Projects / Patterns filters list files only (BrowseFilterListsFilesOnly), so the
    // listing's total is the file count. entries[] holds one window, never index it by total.
    uint32_t fileCount() const { return browser_ ? browser_->entry_count : 0; }
    bool hasFiles() const {
        return browser_ && fileCount() &&
               std::strcmp(wavex_file_browser_get_current_path(browser_), config_.folder) == 0;
    }
    bool selectedStem(char (&stem)[24]) const {
        const auto* entry = browser_ ? wavex_file_browser_get_selected(browser_) : nullptr;
        return entry && !entry->is_directory && !wavex_file_browser_loading(browser_) &&
               !browser_->browse_failed &&
               std::strcmp(wavex_file_browser_get_current_path(browser_), config_.folder) == 0 &&
               WaveX::Protocol::BrowseStemOf(entry->name, config_.extension, stem, sizeof(stem)) &&
               WaveX::PatternFile::ValidName(stem);
    }
    void choose() {
        char stem[24];
        if (!selectedStem(stem))
            return;
        // The callback only stores the choice; the page that asked re-reads its
        // status on re-entry before it sends anything.
        selected_(stem);
        UINavigator::instance().pop();
    }
    SavedFileListConfig config_;
    std::function<void(const char*)> selected_;
    uint32_t& saved_index_;
    bool restored_ = false;
    wavex_file_browser_t* browser_ = nullptr;
    lv_timer_t* timer_ = nullptr;
};
}  // namespace
std::shared_ptr<UIPage> createSavedFileListPage(const SavedFileListConfig& config,
                                                std::function<void(const char*)> selected,
                                                uint32_t& selected_index) {
    return std::make_shared<SavedFileListPage>(config, std::move(selected), selected_index);
}
}  // namespace wavex_ui
