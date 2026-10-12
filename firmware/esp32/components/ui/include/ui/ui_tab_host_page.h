// WaveX mode host - shows one tab's page at a time under the header tab strip
#pragma once

#include <lvgl.h>

#include "ui_mode.h"
#include "ui_page.h"

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace wavex_ui {

/**
 * @brief A mode's page: one flat row of tabs, drawn as the header's tab strip.
 *
 * Hosts existing `UIPage` implementations unchanged: each tab keeps its own
 * `onEnter`/`onExit`, softkeys and input handling, and this class forwards the page
 * contract to whichever tab is selected. The tab pages are substantial and working;
 * converting them into tab-body builders would be a large, risky rewrite for a
 * navigation change.
 *
 * Tabs are built LAZILY from a factory the first time they are shown, entered when
 * selected and exited when switched away from, so only the visible tab holds LVGL
 * objects or runs refresh timers. A page that polls the backend therefore stops
 * polling when its tab is hidden.
 *
 * The strip itself is the navigator's (HeaderTabs): this page publishes its titles on
 * entry, selects through a chip press, TAB_PREV/TAB_NEXT (stepTab) and the console, and
 * records the tab it is on with UINavigator::rememberModeTab() so the mode key reopens it
 * there. The hosted pages get the whole content area.
 *
 * Back inside a mode pops pushed sub-pages only: the host is the navigation root, so
 * UINavigator::pop() refuses at it and a mode is never left by Back.
 */
class UITabHostPage : public UIPage {
   public:
    using PageFactory = std::function<std::shared_ptr<UIPage>()>;

    /// `mode` is UiMode::None for a host that is not one of the six modes (tests).
    UITabHostPage(const char* name, UiMode mode = UiMode::None);

    /// Adds a tab. Call before the page is pushed; order is strip order.
    void addTab(const char* title, std::shared_ptr<UIPage> page);
    /// The page is built the first time the tab is shown.
    void addTab(const char* title, PageFactory factory);
    /// The tab shown on the next onEnter(). Defaults to the navigator's remembered tab.
    void setStartTab(int index) { start_ = index; }
    /// EDIT for a tab whose page has no EDIT of its own (the Play tabs): `available` is the
    /// LED, `edit` the action. A tab page that handles EDIT takes precedence.
    void setEditFallback(std::function<bool()> available, std::function<bool()> edit);

    int activeTab() const { return active_; }
    size_t tabCount() const { return tabs_.size(); }
    const char* tabTitle(size_t index) const {
        return index < tabs_.size() ? tabs_[index].title.c_str() : "";
    }
    /// The tab's page if it has been built, else null. For tests.
    UIPage* tabPage(size_t index) const {
        return index < tabs_.size() ? tabs_[index].page.get() : nullptr;
    }

    const char* name() const override { return name_.c_str(); }
    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    bool canLeave() override {
        auto* page = activePage();
        return !page || page->canLeave();
    }
    void onTrackChanged() override {
        if (auto* page = activePage())
            page->onTrackChanged();
    }
    const char* contextLine() const override {
        auto* page = activePage();
        return page ? page->contextLine() : nullptr;
    }
    HeaderStatus headerStatus() const override {
        auto* page = activePage();
        return page ? page->headerStatus() : HeaderStatus{};
    }
    EncoderBindings encoderBindings() override {
        auto* page = activePage();
        return page ? page->encoderBindings() : EncoderBindings{};
    }
    void servicePanelControls() override {
        if (auto* page = activePage())
            page->servicePanelControls();
    }
    PanelPageLeds panelLeds() const override {
        auto* page = activePage();
        return page ? page->panelLeds() : PanelPageLeds{};
    }
    void onInput(const InputEvent& evt) override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override;
    size_t consoleState(char* out, size_t cap, size_t len) override;
    bool consoleCommand(const char* args, char* reply, size_t cap) override;
    bool stepTab(int delta) override;
    bool selectTab(uint8_t index) override;
    bool canEdit() const override;
    bool onEdit() override;

   private:
    struct Tab {
        std::string title;
        PageFactory factory;
        std::shared_ptr<UIPage> page;
    };

    static void stripSelectCb(void* self, uint32_t index);
    void activate(int index);
    UIPage* activePage() const;

    std::string name_;
    UiMode mode_;
    std::vector<Tab> tabs_;
    int active_ = -1;
    int start_ = -1;
    std::function<bool()> edit_available_;
    std::function<bool()> edit_;
};

}  // namespace wavex_ui
