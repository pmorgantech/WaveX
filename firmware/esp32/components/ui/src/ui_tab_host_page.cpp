// WaveX mode host - shows one tab's page at a time under the header tab strip
#include "ui/ui_tab_host_page.h"

#include <esp_log.h>
#include <strings.h>

#include "../styles/ui_theme.h"
#include "debug/console_command.h"
#include "ui/ui_entry_profile.h"
#include "ui/ui_navigator.h"

#include <cstdio>
#include <cstring>

namespace wavex_ui {

namespace {
static const char* TAG = "UI_TAB_HOST";
}  // namespace

UITabHostPage::UITabHostPage(const char* name, UiMode mode) : name_(name), mode_(mode) {
    if (mode_ != UiMode::None)
        start_ = UINavigator::instance().modeTab(mode_);
}

void UITabHostPage::addTab(const char* title, std::shared_ptr<UIPage> page) {
    if (!page) {
        return;
    }
    Tab t;
    t.title = title ? title : "";
    t.page = std::move(page);
    tabs_.push_back(std::move(t));
}

void UITabHostPage::addTab(const char* title, PageFactory factory) {
    if (!factory) {
        return;
    }
    Tab t;
    t.title = title ? title : "";
    t.factory = std::move(factory);
    tabs_.push_back(std::move(t));
}

void UITabHostPage::setEditFallback(std::function<bool()> available, std::function<bool()> edit) {
    edit_available_ = std::move(available);
    edit_ = std::move(edit);
}

void UITabHostPage::onEnter(lv_obj_t* parent) {
    lv_obj_clean(parent);
    active_ = -1;

    // A plain full-size container the tab pages are entered into. The tabs themselves are
    // the navigator's header strip, so the hosted pages get the whole content area.
    root_ = lv_obj_create(parent);
    lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(root_, UI_COLOR_BG, 0);
    lv_obj_set_style_border_width(root_, 0, 0);
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_set_style_radius(root_, 0, 0);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    const char* titles[HeaderTabs::kMaxTabs];
    const size_t n = tabs_.size() < HeaderTabs::kMaxTabs ? tabs_.size() : HeaderTabs::kMaxTabs;
    for (size_t i = 0; i < n; ++i)
        titles[i] = tabs_[i].title.c_str();
    int first = start_ >= 0 && start_ < static_cast<int>(n) ? start_ : 0;
    UINavigator::instance().headerTabs().set(
        titles, static_cast<uint32_t>(n), static_cast<uint32_t>(first), &stripSelectCb, this);

    if (!tabs_.empty()) {
        activate(first);
    }
}

void UITabHostPage::onExit() {
    UINavigator::instance().softkeyBar()->cancelPending();
    // Exit the live child first: it must tear down its own timers and widgets
    // before the container holding them is deleted, or an lv_timer left
    // running would fire against freed objects.
    if (UIPage* p = activePage()) {
        p->onExit();
    }
    // Come back to the same tab after a pushed sub-page pops.
    start_ = active_;
    active_ = -1;

    if (root_) {
        lv_obj_del(root_);
        root_ = nullptr;
    }
}

void UITabHostPage::stripSelectCb(void* self, uint32_t index) {
    if (auto* host = static_cast<UITabHostPage*>(self))
        host->activate(static_cast<int>(index));
}

void UITabHostPage::activate(int index) {
    if (index < 0 || index >= static_cast<int>(tabs_.size()) || index == active_ || !root_) {
        return;
    }
    auto& nav = UINavigator::instance();
    if (UIPage* prev = activePage(); prev && !prev->canLeave()) {
        // The strip already moved on a chip press; put its selection back.
        nav.headerTabs().setActive(static_cast<uint32_t>(active_));
        return;
    }
    beginPageTransitionProfile();
    // Tear the outgoing child down before building the incoming one. Both at
    // once would briefly double this page's LVGL memory, and a page that polls
    // would keep polling from behind a tab nobody is looking at.
    if (UIPage* prev = activePage()) {
        nav.softkeyBar()->cancelPending();
        prev->onExit();
        lv_obj_clean(root_);
    }

    active_ = index;
    Tab& t = tabs_[static_cast<size_t>(index)];
    if (!t.page && t.factory) {
        t.page = t.factory();
    }
    nav.headerTabs().setActive(static_cast<uint32_t>(index));
    if (mode_ != UiMode::None)
        nav.rememberModeTab(mode_, static_cast<uint8_t>(index));
    if (t.page) {
        enterPageProfiled(*t.page, root_, "tab");
    }

    // The child owns the softkey row and the header context while it is visible, so
    // both have to be rebuilt from the new child rather than left showing the old one's.
    nav.refreshSoftkeys();
    nav.refreshContext();
    ESP_LOGI(TAG, "%s -> %s", name_.c_str(), t.title.c_str());
}

UIPage* UITabHostPage::activePage() const {
    if (active_ < 0 || active_ >= static_cast<int>(tabs_.size())) {
        return nullptr;
    }
    return tabs_[static_cast<size_t>(active_)].page.get();
}

bool UITabHostPage::stepTab(int delta) {
    const int n = static_cast<int>(tabs_.size());
    if (n == 0 || active_ < 0)
        return false;
    const int target = ((active_ + delta) % n + n) % n;
    activate(target);
    return active_ == target;
}

bool UITabHostPage::selectTab(uint8_t index) {
    if (index >= tabs_.size() || active_ < 0)
        return false;
    activate(index);
    return active_ == index;
}

bool UITabHostPage::canEdit() const {
    if (const UIPage* p = activePage(); p && p->canEdit())
        return true;
    return edit_available_ && edit_available_();
}

bool UITabHostPage::onEdit() {
    if (UIPage* p = activePage(); p && p->canEdit())
        return p->onEdit();
    return edit_ && edit_available_ && edit_available_() && edit_();
}

void UITabHostPage::onInput(const InputEvent& evt) {
    if (UIPage* p = activePage()) {
        p->onInput(evt);
    }
}

std::array<Softkey, NUM_SOFTKEYS> UITabHostPage::getSoftkeys() {
    if (UIPage* p = activePage()) {
        return p->getSoftkeys();
    }
    return {};
}

std::array<Softkey, NUM_SOFTKEYS> UITabHostPage::getShiftedSoftkeys() {
    if (UIPage* p = activePage()) {
        return p->getShiftedSoftkeys();
    }
    return {};
}

// Debug harness: which tab is live plus each tab chip's centre (so a host can TAP it
// through the real header strip), then the live child's own state. "PAGE TAB <title>"
// switches tabs; anything else is the child's to answer.
size_t UITabHostPage::consoleState(char* out, size_t cap, size_t len) {
    using namespace WaveX::Debug;
    UIPage* p = activePage();
    len = AppendKvText(
        out, cap, len, "tab", p ? tabs_[static_cast<size_t>(active_)].title.c_str() : "-");
    for (size_t i = 0; i < tabs_.size(); ++i) {
        char key[16];
        snprintf(key, sizeof(key), "tab%u", static_cast<unsigned>(i & 0xFF));
        len = AppendKvText(out, cap, len, key, tabs_[i].title.c_str());
        int32_t x = 0, y = 0;
        if (UINavigator::instance().headerTabs().chipCenter(static_cast<uint32_t>(i), &x, &y)) {
            char xy[16], v[24];
            snprintf(xy, sizeof(xy), "tab%uxy", static_cast<unsigned>(i & 0xFF));
            snprintf(v, sizeof(v), "%ld,%ld", static_cast<long>(x), static_cast<long>(y));
            len = AppendKv(out, cap, len, xy, v);
        }
    }
    return p ? p->consoleState(out, cap, len) : len;
}

bool UITabHostPage::consoleCommand(const char* args, char* reply, size_t cap) {
    using namespace WaveX::Debug;
    char verb[16];
    const char* p = args;
    NextWord(&p, verb, sizeof(verb));
    if (strcmp(verb, "TAB") == 0) {
        p = detail::SkipSpaces(p);
        for (size_t i = 0; i < tabs_.size(); ++i) {
            if (strcasecmp(tabs_[i].title.c_str(), p) == 0) {
                activate(static_cast<int>(i));
                reply[0] = '\0';
                return active_ == static_cast<int>(i);
            }
        }
        snprintf(reply, cap, "notab");
        return false;
    }
    UIPage* child = activePage();
    if (child) {
        return child->consoleCommand(args, reply, cap);
    }
    snprintf(reply, cap, "unknown");
    return false;
}

}  // namespace wavex_ui
