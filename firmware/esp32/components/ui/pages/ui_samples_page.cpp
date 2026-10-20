// WaveX Sample -> Samples: resident samples (Memory) and the card (Card) in one tab
#include "ui/ui_samples_page.h"

#include "debug/console_command.h"
#include "ui/ui_api.h"
#include "ui/ui_navigator.h"
#include "ui/ui_sample_browser.h"
#include "ui/ui_sample_manager_page.h"

#include <cstdio>
#include <cstring>

namespace wavex_ui {

UISamplesPage::UISamplesPage(std::shared_ptr<UIPage> memory, std::shared_ptr<UIPage> card)
    : memory_(std::move(memory)), card_(std::move(card)) {
    view_ = (s_view == View::Card && card_) ? View::Card : View::Memory;
}

UIPage* UISamplesPage::active() const {
    return view_ == View::Card ? card_.get() : memory_.get();
}

void UISamplesPage::onEnter(lv_obj_t* parent) {
    lv_obj_clean(parent);
    root_ = lv_obj_create(parent);
    lv_obj_remove_style_all(root_);
    lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
    entered_ = true;
    if (UIPage* page = active())
        page->onEnter(root_);
}

void UISamplesPage::onExit() {
    entered_ = false;
    if (UIPage* page = active())
        page->onExit();
    if (root_) {
        lv_obj_del(root_);
        root_ = nullptr;
    }
}

void UISamplesPage::setView(View view) {
    if (view == View::Card && !card_)
        return;
    s_view = view;
    if (view == view_)
        return;
    if (UIPage* page = active(); entered_ && page && !page->canLeave())
        return;
    UIPage* previous = active();
    view_ = view;
    if (entered_) {
        UINavigator::instance().softkeyBar()->cancelPending();
        if (previous)
            previous->onExit();
        lv_obj_clean(root_);
        if (UIPage* page = active())
            page->onEnter(root_);
        UINavigator::instance().refreshSoftkeys();
        UINavigator::instance().refreshContext();
    }
}

void UISamplesPage::toggle() {
    setView(view_ == View::Memory ? View::Card : View::Memory);
}

bool UISamplesPage::canLeave() {
    UIPage* page = active();
    return !page || page->canLeave();
}

void UISamplesPage::onInput(const InputEvent& evt) {
    if (UIPage* page = active())
        page->onInput(evt);
}

void UISamplesPage::onTrackChanged() {
    if (UIPage* page = active())
        page->onTrackChanged();
}

const char* UISamplesPage::contextLine() const {
    UIPage* page = active();
    const char* detail = page ? page->contextLine() : nullptr;
    std::snprintf(context_,
                  sizeof(context_),
                  "%s%s%s",
                  view_ == View::Card ? "Card" : "Memory",
                  detail && detail[0] ? " | " : "",
                  detail ? detail : "");
    return context_;
}

HeaderStatus UISamplesPage::headerStatus() const {
    UIPage* page = active();
    return page ? page->headerStatus() : HeaderStatus{};
}

EncoderBindings UISamplesPage::encoderBindings() {
    UIPage* page = active();
    return page ? page->encoderBindings() : EncoderBindings{};
}

void UISamplesPage::servicePanelControls() {
    if (UIPage* page = active())
        page->servicePanelControls();
}

PanelPageLeds UISamplesPage::panelLeds() const {
    UIPage* page = active();
    return page ? page->panelLeds() : PanelPageLeds{};
}

// Slot 0 on both rows names the destination. The header identifies the current source.
// A view whose row is owned by a prompt puts Cancel in slot 0 (ui-architecture.md "Back
// and softkeys"); the toggle yields to it for as long as the prompt lasts.
std::array<Softkey, NUM_SOFTKEYS> UISamplesPage::withToggle(
    std::array<Softkey, NUM_SOFTKEYS> keys) const {
    if (keys[0].label == "Cancel")
        return keys;
    keys[0] = {view_ == View::Card ? "Memory" : "Card",
               [this]() { const_cast<UISamplesPage*>(this)->toggle(); },
               card_ != nullptr,
               "No card browser without the Daisy link"};
    return keys;
}

std::array<Softkey, NUM_SOFTKEYS> UISamplesPage::getSoftkeys() {
    UIPage* page = active();
    return withToggle(page ? page->getSoftkeys() : std::array<Softkey, NUM_SOFTKEYS>{});
}

std::array<Softkey, NUM_SOFTKEYS> UISamplesPage::getShiftedSoftkeys() {
    UIPage* page = active();
    return withToggle(page ? page->getShiftedSoftkeys() : std::array<Softkey, NUM_SOFTKEYS>{});
}

bool UISamplesPage::canEdit() const {
    UIPage* page = active();
    return page && page->canEdit();
}

bool UISamplesPage::onEdit() {
    UIPage* page = active();
    return page && page->onEdit();
}

size_t UISamplesPage::consoleState(char* out, size_t cap, size_t len) {
    using namespace WaveX::Debug;
    len = AppendKvText(out, cap, len, "samples", view_ == View::Card ? "Card" : "Memory");
    UIPage* page = active();
    return page ? page->consoleState(out, cap, len) : len;
}

// PAGE VIEW Memory|Card switches the view; everything else is the view's.
bool UISamplesPage::consoleCommand(const char* args, char* reply, size_t cap) {
    using namespace WaveX::Debug;
    char verb[16];
    const char* p = args;
    NextWord(&p, verb, sizeof(verb));
    if (!std::strcmp(verb, "VIEW")) {
        p = detail::SkipSpaces(p);
        const View want = !std::strcmp(p, "Card") ? View::Card : View::Memory;
        if (std::strcmp(p, "Card") && std::strcmp(p, "Memory")) {
            std::snprintf(reply, cap, "noview");
            return false;
        }
        setView(want);
        reply[0] = '\0';
        return view_ == want;
    }
    UIPage* page = active();
    return page && page->consoleCommand(args, reply, cap);
}

std::shared_ptr<UIPage> createSamplesPage() {
    std::shared_ptr<UIPage> card;
    if (auto comm = uiContext().comm)
        card = createSampleBrowserPage(*comm);
    return std::make_shared<UISamplesPage>(createSampleManagerPage(), card);
}

}  // namespace wavex_ui
