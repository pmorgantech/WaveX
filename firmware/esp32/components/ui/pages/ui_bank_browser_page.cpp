#include "ui/ui_bank_browser_page.h"

#include "file_browser.h"
#include "ui/ui_api.h"
#include "ui/ui_navigator.h"
#include "ui_theme.h"

#include "wxcf/bank_file.hpp"
#include <cstdio>
#include <cstring>

namespace wavex_ui {
namespace {
class BankBrowserPage : public UIPage {
   public:
    BankBrowserPage(std::function<void(const char*)> selected, const char* name)
        : selected_(std::move(selected)) {
        std::snprintf(typed_, sizeof(typed_), "%s", name ? name : "");
    }
    const char* name() const override { return "Bank Files"; }
    const char* contextLine() const override {
        return "Choose a saved Bank; Tracks stay unchanged";
    }
    void onEnter(lv_obj_t* parent) override {
        root_ = lv_obj_create(parent);
        ui_theme_apply_container_style(root_, false);
        lv_obj_set_size(root_, UI_CONTENT_WIDTH, UI_CONTENT_HEIGHT);
        wavex_file_browser_config_t config{};
        config.root_path = "/wavex/banks";
        config.filter = WaveX::Protocol::BrowseFilter::Banks;
        config.max_entries = WaveX::Protocol::BROWSE_DIRECTORY_ENTRY_LIMIT;
        config.comm_interface = uiContext().comm;
        browser_ = wavex_file_browser_create(root_, &config);
        timer_ = lv_timer_create(
            [](lv_timer_t* t) {
                auto& self = *static_cast<BankBrowserPage*>(lv_timer_get_user_data(t));
                if (self.browser_)
                    wavex_file_browser_process_pending_updates(self.browser_);
                UINavigator::instance().refreshSoftkeys();
            },
            100,
            this);
    }
    void onExit() override {
        if (timer_)
            lv_timer_delete(timer_);
        timer_ = nullptr;
        wavex_file_browser_destroy(browser_);
        browser_ = nullptr;
        if (root_)
            lv_obj_delete(root_);
        root_ = nullptr;
    }
    void onInput(const InputEvent& event) override {
        if (event.steps() > 0)
            wavex_file_browser_navigate_down_entry(browser_);
        else if (event.steps() < 0)
            wavex_file_browser_navigate_up_entry(browser_);
        else if (event.type == InputType::EncoderClick)
            openSelected();
        UINavigator::instance().refreshSoftkeys();
    }
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        const bool ready = browser_ && !wavex_file_browser_loading(browser_);
        char name[24];
        keys[0] = {"Back", [] { UINavigator::instance().pop(); }};
        keys[1] = {"Open name",
                   [this] { finish(typed_); },
                   WaveX::BankFile::ValidName(typed_),
                   "Enter a Bank name in the Manager"};
        keys[2] = {"Previous 20",
                   [this] { wavex_file_browser_move_page(browser_, -1); },
                   ready && browser_->selected_index > 0,
                   "First page or reading directory"};
        keys[3] = {"Next 20",
                   [this] { wavex_file_browser_move_page(browser_, 1); },
                   ready && browser_->selected_index + 1 < browser_->entry_count,
                   "Last page or reading directory"};
        keys[4] = {browser_ && browser_->browse_failed ? "Retry" : "Saved",
                   [this] { wavex_file_browser_navigate_to(browser_, "/wavex/banks"); },
                   browser_ != nullptr,
                   "Browser unavailable"};
        keys[5] = {"Open",
                   [this] { openSelected(); },
                   selectedName(name),
                   "Select a Bank in /wavex/banks",
                   false,
                   SoftkeyRole::Primary};
        return keys;
    }

   private:
    bool selectedName(char (&name)[24]) const {
        const auto* entry = wavex_file_browser_get_selected(browser_);
        if (!entry || entry->is_directory ||
            std::strcmp(wavex_file_browser_get_current_path(browser_), "/wavex/banks") ||
            !WaveX::Protocol::BrowseExtensionEquals(entry->name, ".wxb"))
            return false;
        const size_t n = std::strlen(entry->name) - 4;
        if (!n || n >= sizeof(name))
            return false;
        std::memcpy(name, entry->name, n);
        name[n] = 0;
        return WaveX::BankFile::ValidName(name);
    }
    void openSelected() {
        const auto* entry = wavex_file_browser_get_selected(browser_);
        if (entry && entry->is_directory) {
            if (std::strcmp(entry->name, "..") == 0)
                wavex_file_browser_navigate_up(browser_);
            else
                wavex_file_browser_navigate_to(browser_, entry->path);
            return;
        }
        char name[24];
        if (selectedName(name))
            finish(name);
    }
    void finish(const char* name) {
        // Callback only stores the choice. Re-entry obtains fresh Bank revision
        // before the Manager submits its existing correlated open operation.
        selected_(name);
        UINavigator::instance().pop();
    }
    std::function<void(const char*)> selected_;
    char typed_[24]{};
    wavex_file_browser_t* browser_ = nullptr;
    lv_timer_t* timer_ = nullptr;
};
}  // namespace
std::shared_ptr<UIPage> createBankBrowserPage(std::function<void(const char*)> selected,
                                              const char* typed_name) {
    return std::make_shared<BankBrowserPage>(std::move(selected), typed_name);
}
}  // namespace wavex_ui
