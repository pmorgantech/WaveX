// WaveX UI Navigation Manager Implementation
#include "ui/ui_navigator.h"

#include <esp_log.h>

#include "../styles/ui_styles.h"
#include "../styles/ui_theme.h"
#include "esp_lvgl_port.h"
#include "inter_mcu.h"
#include "ui/parameter_lock_model.h"
#include "ui/ui_entry_profile.h"
#include "ui/ui_status_strip.h"

#include <cstring>

// LVGL locking macros
#define LV_LOCK() lvgl_port_lock(portMAX_DELAY)
#define LV_UNLOCK() lvgl_port_unlock()

// LVGL Lock Usage Guidelines:
//
// The port lock is a recursive mutex, so taking it again on a path that
// already holds it is free. Prefer taking it to reasoning about whether some
// caller already did.
//
// - UI task: InputDispatcher::processAll() locks around each event, so every
//   UIPage::onInput handler and anything it calls already runs locked.
// - UINavigator::push/pop: take the lock; they are also called outside dispatch.
// - UIPage::onEnter/onExit: NO lock - called from push/pop, which hold it.
// - lv_timer and lv_obj event callbacks: NO lock - LVGL context already.
// - UART RX task (comm callbacks): must NOT touch widgets at all, with or
//   without the lock. Stage the data behind an atomic flag and let the owning
//   page apply it from its lv_timer or processDeferredUpdates_(). Note that
//   lv_async_call is not an escape hatch: it links an lv_timer itself, so
//   calling it off-context races the list it is deferring onto.

static const char* TAG = "UI_NAVIGATOR";

namespace wavex_ui {

void UINavigator::push(std::shared_ptr<UIPage> page) {
    if (active_ && !active_->canLeave())
        return;
    if (!page) {
        ESP_LOGE(TAG, "Cannot push null page");
        return;
    }

    ensureScreen();
    enter(std::move(page), true);
}

// Initialize screen and static regions if first page
void UINavigator::ensureScreen() {
    if (!screen_) {
        LV_LOCK();
        screen_ = lv_obj_create(nullptr);
        lv_scr_load(screen_);
        ESP_LOGI(TAG, "Created navigation screen");

        lv_obj_set_size(screen_, lv_pct(100), lv_pct(100));
        lv_obj_set_style_bg_color(screen_, UI_COLOR_BACKGROUND, LV_PART_MAIN);
        lv_obj_set_style_border_width(screen_, 0, LV_PART_MAIN);

        header_ = lv_obj_create(screen_);
        lv_obj_remove_style_all(header_);
        lv_obj_add_style(header_, &uiStyles().chrome, 0);
        lv_obj_set_size(header_, lv_pct(100), UI_HEADER_HEIGHT);
        lv_obj_align(header_, LV_ALIGN_TOP_MID, 0, 0);

        // Title reads left, with the page's context line beside it. Centring
        // the title wasted the whole right half of a 64px strip on nothing,
        // and left no room to say which Track or Voice you are editing.
        // Child order matters to the host tests: title first, context second.
        title_label_ = lv_label_create(header_);
        lv_obj_set_style_text_color(title_label_, UI_COLOR_FG, LV_PART_MAIN);
        lv_obj_set_style_text_font(title_label_, UI_FONT_HEADING, LV_PART_MAIN);
        lv_obj_align(title_label_, LV_ALIGN_LEFT_MID, UI_HEADER_TITLE_X, 0);

        context_label_ = lv_label_create(header_);
        lv_obj_set_style_text_color(context_label_, UI_COLOR_DIM, LV_PART_MAIN);
        lv_obj_set_style_text_font(context_label_, UI_FONT_BODY, LV_PART_MAIN);
        header_context_[0] = '\0';
        lv_label_set_long_mode(context_label_, LV_LABEL_LONG_DOT);
        lv_obj_set_height(context_label_, lv_font_get_line_height(UI_FONT_BODY));
        lv_label_set_text(context_label_, "");

        // The accent rail: the one accent mark every page shares, so the
        // title reads as the page's name rather than as more chrome text.
        rail_ = lv_obj_create(header_);
        lv_obj_remove_style_all(rail_);
        lv_obj_set_size(rail_, UI_HEADER_RAIL_W, UI_HEADER_RAIL_H);
        lv_obj_set_pos(rail_, UI_PAGE_PAD, (UI_HEADER_HEIGHT - UI_HEADER_RAIL_H) / 2);
        lv_obj_set_style_bg_color(rail_, UI_COLOR_ACCENT, 0);
        lv_obj_set_style_bg_opa(rail_, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(rail_, UI_HEADER_RAIL_W / 2, 0);

        // Status pill (PLAYING, LINK OK, APPLIED): built once, hidden until a
        // page supplies one. Placed by layoutHeader().
        pill_ = lv_label_create(header_);
        lv_obj_remove_style_all(pill_);
        lv_obj_add_style(pill_, &uiStyles().pill, 0);
        lv_label_set_text(pill_, "");
        lv_obj_add_flag(pill_, LV_OBJ_FLAG_HIDDEN);
        pill_text_[0] = '\0';
        pill_tone_ = 0xff;
        pill_shown_ = false;

        header_tabs_.create(header_, headerLayoutCb, this);
        cursor_chips_.create(header_);
        // Touch on the Track chip = the Track picker, like touch on Back and Home below.
        if (auto* chip = cursor_chips_.trackChip())
            lv_obj_add_event_cb(chip, trackChipEventCb, LV_EVENT_CLICKED, this);

        // Output meters and engine CPU live in the header so they are visible
        // from every page, not just diagnostics.
        statusStripCreate(header_);
        buildShiftChip();
        buildBackChip();
        buildHomeChip();

        // A 3px rule under the header, always present so the content area
        // never moves, and shift-coloured while Shift is latched. Recolouring
        // a rule that is already there is a cheap, whole-width signal; the
        // chip alone is easy to miss with your eyes on the softkeys.
        shift_rule_ = lv_obj_create(screen_);
        lv_obj_remove_style_all(shift_rule_);
        lv_obj_set_size(shift_rule_, lv_pct(100), UI_SHIFT_RULE_HEIGHT);
        lv_obj_set_pos(shift_rule_, 0, UI_HEADER_HEIGHT);
        lv_obj_set_style_bg_opa(shift_rule_, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(shift_rule_, UI_COLOR_LINE, 0);

        // Content area fills between header and softkeys (we create softkeys later)
        content_ = lv_obj_create(screen_);
        lv_obj_set_size(
            content_, lv_pct(100), lv_pct(100));  // temporary; corrected after softkey create
        lv_obj_set_style_bg_color(content_, UI_COLOR_BG, LV_PART_MAIN);
        lv_obj_set_style_border_width(content_, 0, LV_PART_MAIN);
        // Zeroed explicitly: lv_obj's default theme padding is DPI-derived and
        // non-zero, so every page was being inset by it and any page that laid
        // out against UI_SCREEN_WIDTH overflowed the right edge by that much.
        lv_obj_set_style_pad_all(content_, 0, LV_PART_MAIN);
        lv_obj_align(content_, LV_ALIGN_TOP_LEFT, 0, UI_CONTENT_TOP);
        LV_UNLOCK();
    }
}

void UINavigator::enter(std::shared_ptr<UIPage> page, bool exit_current) {
    LV_LOCK();
    beginPageTransitionProfile();
    LV_UNLOCK();
    if (exit_current && !stack_.empty()) {
        auto current = stack_.top();
        ESP_LOGI(TAG, "Exiting page: %s", current->name());
        LV_LOCK();
        softkeyBar_.cancelPending();
        current->onExit();
        LV_UNLOCK();
    }

    stack_.push(page);
    active_ = page;
    // Shift does not survive navigation - the next page's alternate row is a
    // different set of actions, and arriving already shifted is surprising.
    shifted_ = false;

    LV_LOCK();
    lv_obj_clean(content_);
    // The strip belongs to the page on top; the new one repopulates it in
    // onEnter if it has tabs.
    header_tabs_.clear();
    setHeaderFor(page.get());
    LV_UNLOCK();

    ESP_LOGI(TAG, "Entering page: %s", page->name());
    LV_LOCK();
    enterPageProfiled(*page, content_, "navigation");
    LV_UNLOCK();

    LV_LOCK();
    softkeyBar_.create(screen_);
    softkeyBar_.setSoftkeys(page->getSoftkeys());
    refreshShiftChip();
    refreshBackChip();
    refreshHomeChip();
    layoutContent();
    LV_UNLOCK();

    ESP_LOGI(TAG, "Navigation stack depth: %zu", stack_.size());
}

// Title, context and pill are one unit: the context is aligned to the title's
// right edge and yields to the pill and tab strip, so any of them changing
// re-places the others. Nothing is written when nothing changed.
void UINavigator::setHeaderFor(UIPage* page) {
    if (!title_label_ || !page) {
        return;
    }
    const bool title_changed = std::strcmp(lv_label_get_text(title_label_), page->name()) != 0;
    if (title_changed) {
        lv_label_set_text(title_label_, page->name());
    }
    if (!context_label_) {
        return;
    }
    const char* ctx = notice_[0] ? notice_ : page->contextLine();
    if (!ctx) {
        ctx = "";
    }
    const bool context_changed =
        std::strncmp(header_context_, ctx, sizeof(header_context_) - 1) != 0;
    if (context_changed) {
        std::strncpy(header_context_, ctx, sizeof(header_context_) - 1);
        header_context_[sizeof(header_context_) - 1] = '\0';
        lv_label_set_text(context_label_, header_context_);
    }

    bool pill_changed = false;
    if (pill_) {
        HeaderStatus status = page->headerStatus();
        // A page's own status wins; otherwise the global sample memory warning.
        if (!status.text && mem_warning_.Low())
            status = {"MEM LOW", HeaderTone::Warn};
        const char* text = status.text ? status.text : "";
        const auto tone = static_cast<uint8_t>(status.tone);
        pill_changed = std::strncmp(pill_text_, text, sizeof(pill_text_) - 1) != 0 ||
                       (text[0] && tone != pill_tone_);
        if (pill_changed) {
            std::strncpy(pill_text_, text, sizeof(pill_text_) - 1);
            pill_text_[sizeof(pill_text_) - 1] = '\0';
            pill_tone_ = tone;
            pill_shown_ = pill_text_[0] != '\0';
            if (pill_shown_) {
                lv_label_set_text(pill_, pill_text_);
                lv_color_t fill = UI_COLOR_OK;
                switch (status.tone) {
                    case HeaderTone::Warn:
                        fill = UI_COLOR_WARN;
                        break;
                    case HeaderTone::Err:
                        fill = UI_COLOR_ERR;
                        break;
                    case HeaderTone::Accent:
                        fill = UI_COLOR_ACCENT;
                        break;
                    case HeaderTone::Ok:
                    default:
                        break;
                }
                if (!lv_color_eq(lv_obj_get_style_bg_color(pill_, LV_PART_MAIN), fill))
                    lv_obj_set_style_bg_color(pill_, fill, 0);
                lv_obj_remove_flag(pill_, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(pill_, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }
    if (title_changed || context_changed || pill_changed) {
        layoutHeader();
    }
}

void UINavigator::headerLayoutCb(void* self) {
    static_cast<UINavigator*>(self)->layoutHeader();
}

void UINavigator::layoutHeader() {
    if (!title_label_ || !context_label_) {
        return;
    }
    // Right to left: the meters are fixed, then the pill, then the tab strip, then
    // the cursor chips. Whatever is left between the title and the first of those is
    // the context line's; below a readable width it hides rather than showing
    // three dots and nothing else.
    int32_t right = UI_HEADER_STATUS_X - UI_HEADER_GAP;
    if (pill_shown_ && pill_) {
        lv_obj_update_layout(pill_);
        const int32_t w = lv_obj_get_width(pill_);
        lv_obj_set_pos(pill_, right - w, (UI_HEADER_HEIGHT - lv_obj_get_height(pill_)) / 2);
        right -= w + UI_HEADER_GAP;
    }
    lv_obj_update_layout(title_label_);
    const int32_t x = lv_obj_get_x(title_label_) + lv_obj_get_width(title_label_) + UI_HEADER_GAP;
    if (!header_tabs_.empty()) {
        // The strip scrolls rather than crowding out the Track and Voice chips: it never
        // takes the room those two need.
        header_tabs_.place(right, right - x - UI_HEADER_CHIPS_MIN_W - UI_HEADER_GAP);
        right = header_tabs_.left() - UI_HEADER_GAP;
    }
    // Cursor chips: all three while the context line keeps a readable share; with less
    // room only Track and Voice, taking the context line's space if that is all there is.
    {
        const bool has_context = header_context_[0] != '\0';
        const int32_t room = right - x;
        const int32_t reserve = has_context ? UI_HEADER_CRUMB_MIN_W + UI_HEADER_GAP : 0;
        cursor_chips_.place(right, room - reserve, room);
        if (!cursor_chips_.empty())
            right = cursor_chips_.left() - UI_HEADER_GAP;
    }
    const int32_t width = right - x;
    const bool show = header_context_[0] != '\0' && width >= UI_HEADER_CRUMB_MIN_W;
    const bool hidden = lv_obj_has_flag(context_label_, LV_OBJ_FLAG_HIDDEN);
    if (show) {
        if (hidden)
            lv_obj_remove_flag(context_label_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align_to(context_label_, title_label_, LV_ALIGN_OUT_RIGHT_MID, UI_HEADER_GAP, 0);
        lv_obj_set_width(context_label_, width);
    } else if (!hidden) {
        lv_obj_add_flag(context_label_, LV_OBJ_FLAG_HIDDEN);
    }
}

void UINavigator::serviceNotices() {
    // Counts belong to one Daisy boot; a UI that survives its reboot must
    // retire both the old count and any old header notice.
    const auto boot = inter_mcu_sample_session().boot;
    if (notice_boot_ != boot) {
        notice_boot_ = boot;
        lock_evictions_ = 0;
        notice_[0] = 0;
        refreshContext();
    }
    wavex_sample_mem_summary_t mem{};
    const bool mem_valid = inter_mcu_get_sample_mem_summary(&mem);
    if (mem_warning_.Observe(mem_valid, mem.total_bytes, mem.free_bytes, mem.largest_free_bytes))
        refreshContext();
    // The global cursor moves from input handlers, bindings arriving and sessions
    // changing; re-place the header only when a chip's text or presence changed.
    if (cursor_chips_.refresh())
        layoutHeader();
    WaveX::Protocol::SeqLockNoticeMessage notice;
    if (inter_mcu_take_lock_notice(&notice, boot)) {
        lock_evictions_ = notice.count;
        std::snprintf(notice_,
                      sizeof(notice_),
                      "Lock replaced: T%u S%u %s > %s",
                      notice.track + 1,
                      notice.step + 1,
                      ParameterLocks::Name(notice.removed),
                      ParameterLocks::Name(notice.added));
        notice_at_ = lv_tick_get();
        refreshContext();
    } else if (notice_[0] && lv_tick_get() - notice_at_ >= 3000) {
        notice_[0] = 0;
        refreshContext();
    }
}
void UINavigator::refreshContext() {
    if (active_) {
        setHeaderFor(active_.get());
    }
}

void UINavigator::layoutContent() {
    // Measured rather than assumed to be UI_CONTENT_HEIGHT: the shift rule is
    // part of the chrome above the content, so the subtraction has to use
    // UI_CONTENT_TOP or the content overlaps the softkey bar by 3px.
    const int32_t total_h = lv_obj_get_height(lv_screen_active());
    const int32_t content_h = total_h - UI_CONTENT_TOP - UI_HOTKEY_HEIGHT;
    lv_obj_set_size(content_, lv_pct(100), content_h > 0 ? content_h : 0);
    lv_obj_align(content_, LV_ALIGN_TOP_LEFT, 0, UI_CONTENT_TOP);
}

void UINavigator::pop() {
    if (active_ && !active_->canLeave())
        return;
    if (stack_.size() <= 1) {
        ESP_LOGW(TAG, "Cannot pop root page");
        return;
    }

    if (!stack_.empty()) {
        auto current = stack_.top();
        ESP_LOGI(TAG, "Exiting page: %s", current->name());
        LV_LOCK();
        beginPageTransitionProfile();
        softkeyBar_.cancelPending();
        current->onExit();
        LV_UNLOCK();
        stack_.pop();
    }

    if (!stack_.empty()) {
        auto prev = stack_.top();
        active_ = prev;

        LV_LOCK();
        lv_obj_clean(content_);
        header_tabs_.clear();  // see enter()
        setHeaderFor(prev.get());
        LV_UNLOCK();

        ESP_LOGI(TAG, "Returning to page: %s", prev->name());
        LV_LOCK();
        enterPageProfiled(*prev, content_, "navigation");
        LV_UNLOCK();

        LV_LOCK();
        softkeyBar_.create(screen_);
        shifted_ = false;  // see push(): Shift does not survive navigation
        softkeyBar_.setSoftkeys(prev->getSoftkeys());
        refreshShiftChip();
        refreshBackChip();
        refreshHomeChip();
        layoutContent();
        LV_UNLOCK();
    }

    ESP_LOGI(TAG, "Navigation stack depth: %zu", stack_.size());
}

void UINavigator::unwindToRoot() {
    if (stack_.size() <= 1) {
        return;
    }
    auto current = stack_.top();
    ESP_LOGI(TAG, "Exiting page: %s", current->name());
    LV_LOCK();
    beginPageTransitionProfile();
    softkeyBar_.cancelPending();
    current->onExit();
    LV_UNLOCK();
    // Every page below the top was exited when its child was pushed; there
    // is nothing to tear down, only references to drop.
    while (stack_.size() > 1) {
        stack_.pop();
    }
}

void UINavigator::popToRoot() {
    if (active_ && !active_->canLeave())
        return;
    if (stack_.size() <= 1) {
        return;
    }
    unwindToRoot();
    // Re-enter the root as pop() would.
    auto root = stack_.top();
    stack_.pop();
    enter(root, false);
}

void UINavigator::setModeFactory(UiMode mode, PageFactory factory) {
    const auto i = static_cast<size_t>(mode);
    if (i < static_cast<size_t>(UiMode::Count)) {
        factories_[i] = std::move(factory);
    }
}

bool UINavigator::hasMode(UiMode mode) const {
    const auto i = static_cast<size_t>(mode);
    return i > 0 && i < static_cast<size_t>(UiMode::Count) && static_cast<bool>(factories_[i]);
}

uint8_t UINavigator::modeTab(UiMode mode) const {
    const auto i = static_cast<size_t>(mode);
    return i < static_cast<size_t>(UiMode::Count) ? mode_tab_[i] : 0;
}

void UINavigator::rememberModeTab(UiMode mode, uint8_t tab) {
    const auto i = static_cast<size_t>(mode);
    if (i > 0 && i < static_cast<size_t>(UiMode::Count))
        mode_tab_[i] = tab;
}

// A mode is the navigation root: everything above it is a pushed sub-page, and a mode
// switch drops them all. Only the top page is live, so one exit is all the teardown
// there is.
bool UINavigator::rebuildMode(UiMode mode) {
    ensureScreen();
    auto page = factories_[static_cast<size_t>(mode)]();
    if (!page) {
        ESP_LOGE(TAG, "UiMode %s produced no page", modeName(mode));
        return false;
    }
    ESP_LOGI(TAG, "%s", mode == UiMode::None ? "Home" : modeName(mode));
    if (!stack_.empty()) {
        auto current = stack_.top();
        ESP_LOGI(TAG, "Exiting page: %s", current->name());
        LV_LOCK();
        beginPageTransitionProfile();
        softkeyBar_.cancelPending();
        current->onExit();
        LV_UNLOCK();
        while (!stack_.empty()) {
            stack_.pop();
        }
    }
    mode_ = mode;
    home_ = mode == UiMode::None;
    enter(std::move(page), false);
    return true;
}

bool UINavigator::selectMode(UiMode mode, bool first_tab_if_open) {
    if (!hasMode(mode)) {
        ESP_LOGW(TAG, "No page for mode %s", modeName(mode));
        return false;
    }
    if (active_ && !active_->canLeave())
        return false;
    if (mode == mode_ && first_tab_if_open) {
        // Pressing the lit key again: first tab, sub-pages dropped.
        if (stack_.size() == 1 && active_ && active_->selectTab(0))
            return true;
        mode_tab_[static_cast<size_t>(mode)] = 0;
    }
    return rebuildMode(mode);
}

bool UINavigator::openModeTab(UiMode mode, uint8_t tab) {
    if (!hasMode(mode)) {
        ESP_LOGW(TAG, "No page for mode %s", modeName(mode));
        return false;
    }
    if (active_ && !active_->canLeave())
        return false;
    if (mode == mode_ && stack_.size() == 1 && active_ && active_->selectTab(tab))
        return true;
    mode_tab_[static_cast<size_t>(mode)] = tab;
    return rebuildMode(mode);
}

void UINavigator::setHomeFactory(PageFactory factory) {
    factories_[static_cast<size_t>(UiMode::None)] = std::move(factory);
}

void UINavigator::setTrackPickerFactory(PageFactory factory) {
    track_picker_factory_ = std::move(factory);
}

bool UINavigator::openTrackPicker() {
    if (!track_picker_factory_)
        return false;
    if (auto open = track_picker_.lock(); open && open == active_)
        return false;  // already showing: a second tap on the chip is a no-op
    if (active_ && !active_->canLeave())
        return false;
    auto page = track_picker_factory_();
    if (!page)
        return false;
    track_picker_ = page;
    push(page);
    return active_ == page;
}

bool UINavigator::goHome() {
    if (!factories_[static_cast<size_t>(UiMode::None)]) {
        ESP_LOGW(TAG, "No home page registered");
        return false;
    }
    if (active_ && !active_->canLeave())
        return false;
    // Already home: rebuilding would only flash the screen.
    if (home_ && stack_.size() == 1)
        return true;
    return rebuildMode(UiMode::None);
}

bool UINavigator::backAvailable() const {
    return canPop() || (!home_ && static_cast<bool>(factories_[static_cast<size_t>(UiMode::None)]));
}

bool UINavigator::back() {
    if (active_ && !active_->canLeave())
        return false;
    if (canPop()) {
        pop();
        return true;
    }
    return !home_ && goHome();
}

bool UINavigator::stepTab(int delta) {
    return active_ && active_->stepTab(delta);
}

bool UINavigator::pressEdit() {
    return active_ && active_->onEdit();
}

bool UINavigator::editAvailable() const {
    return active_ && active_->canEdit();
}

void UINavigator::refreshSoftkeys() {
    if (!screen_ || !active_ || !softkeyBar_.created()) {
        return;
    }

    // Updates widgets, so LVGL context only: an lv_obj/lv_timer callback, or
    // the UI task, which holds the port lock across input dispatch. Callers
    // reached from the UART task must queue instead (see UISampleBrowser).
    const bool shifted = shifted_ && activePageHasShiftedKeys();
    softkeyBar_.setSoftkeys(shifted ? active_->getShiftedSoftkeys() : active_->getSoftkeys(),
                            shifted);
    refreshShiftChip();
}

bool UINavigator::activePageHasShiftedKeys() const {
    if (!active_) {
        return false;
    }
    // A page opts in by returning at least one labelled key. Anything else is
    // "no alternates", and Shift then leaves the row alone instead of blanking
    // it - pressing Shift on a page that does not use it should do nothing,
    // not strand the user with six empty buttons.
    for (const auto& k: active_->getShiftedSoftkeys()) {
        if (!k.label.empty()) {
            return true;
        }
    }
    return false;
}

void UINavigator::setShift(bool on) {
    if (shifted_ == on) {
        return;
    }
    shifted_ = on;
    refreshSoftkeys();
}

void UINavigator::toggleShift() {
    setShift(!shifted_);
}

void UINavigator::notifySoftkeyUsed() {
    // Sticky: one shifted action, then back to the normal row. A plain toggle
    // gets left on and the next press does the wrong thing.
    if (shifted_) {
        setShift(false);
    }
}

void UINavigator::buildShiftChip() {
    if (!header_) {
        return;
    }
    // Far right of the header, outboard of the meter and CPU readout, at the
    // end the eye reaches last. Its geometry is UI_SHIFT_CHIP_* so the status
    // strip can anchor to the same edge without the two drifting apart.
    drawn_shift_ = 0xff;
    shift_chip_ = lv_btn_create(header_);
    lv_obj_set_size(shift_chip_, UI_SHIFT_CHIP_W, UI_SHIFT_CHIP_H);
    lv_obj_set_pos(shift_chip_, UI_SHIFT_CHIP_X, UI_SHIFT_CHIP_Y);
    lv_obj_set_style_radius(shift_chip_, UI_RADIUS_CHIP, 0);
    lv_obj_set_style_border_width(shift_chip_, UI_BORDER_WIDTH, 0);
    lv_obj_set_style_shadow_width(shift_chip_, 0, 0);  // see ui_softkey_bar.cpp

    shift_label_ = lv_label_create(shift_chip_);
    lv_label_set_text(shift_label_, "SHIFT");
    lv_obj_set_style_text_font(shift_label_, UI_FONT_SMALL, 0);
    lv_obj_set_style_text_letter_space(shift_label_, 1, 0);
    lv_obj_center(shift_label_);

    // Activate before release so another finger can use the shifted row.
    lv_obj_add_event_cb(shift_chip_, shiftChipEventCb, LV_EVENT_PRESSED, this);
    refreshShiftChip();
}

void UINavigator::refreshShiftChip() {
    if (!shift_chip_ || !lv_obj_is_valid(shift_chip_)) {
        return;
    }
    const bool available = activePageHasShiftedKeys();
    const bool on = shifted_ && available;
    const uint8_t flags = (available ? 1u : 0u) | (on ? 2u : 0u);
    if (drawn_shift_ == flags && drawn_shift_rule_ == shift_rule_)
        return;
    drawn_shift_ = flags;
    drawn_shift_rule_ = shift_rule_;

    lv_obj_set_style_bg_color(shift_chip_, on ? UI_COLOR_SHIFT : UI_COLOR_CARD_ALT, LV_PART_MAIN);
    lv_obj_set_style_border_color(shift_chip_, on ? UI_COLOR_SHIFT : UI_COLOR_LINE, LV_PART_MAIN);
    // The rule carries the same state at full width. Guarded because the chip
    // is built before the rule exists on the very first entry.
    if (shift_rule_ && lv_obj_is_valid(shift_rule_)) {
        lv_obj_set_style_bg_color(shift_rule_, on ? UI_COLOR_SHIFT : UI_COLOR_LINE, 0);
    }
    // Dimmed rather than hidden on pages with no alternates: a control that
    // disappears and reappears as you navigate is harder to learn than one
    // that is always there and sometimes inert.
    lv_obj_set_style_text_color(
        shift_label_,
        on ? UI_COLOR_ACCENT_FG : (available ? UI_COLOR_FG : UI_COLOR_DIMMER),
        LV_PART_MAIN);
    lv_obj_set_style_opa(shift_chip_, available ? LV_OPA_COVER : LV_OPA_60, LV_PART_MAIN);
}

void UINavigator::buildBackChip() {
    if (!header_) {
        return;
    }
    // Left of the SHIFT chip. A touch route only: the BACK key is the panel's.
    drawn_back_ = 0xff;
    back_chip_ = lv_btn_create(header_);
    lv_obj_set_size(back_chip_, UI_BACK_CHIP_W, UI_BACK_CHIP_H);
    lv_obj_set_pos(back_chip_, UI_BACK_CHIP_X, UI_BACK_CHIP_Y);
    lv_obj_set_style_radius(back_chip_, UI_RADIUS_CHIP, 0);
    lv_obj_set_style_border_width(back_chip_, UI_BORDER_WIDTH, 0);
    lv_obj_set_style_shadow_width(back_chip_, 0, 0);
    lv_obj_set_style_bg_color(back_chip_, UI_COLOR_CARD_ALT, LV_PART_MAIN);
    lv_obj_set_style_border_color(back_chip_, UI_COLOR_LINE, LV_PART_MAIN);

    back_label_ = lv_label_create(back_chip_);
    lv_label_set_text(back_label_, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_font(back_label_, UI_FONT_BODY, 0);
    lv_obj_center(back_label_);

    lv_obj_add_event_cb(back_chip_, backChipEventCb, LV_EVENT_CLICKED, this);
    refreshBackChip();
}

void UINavigator::refreshBackChip() {
    if (!back_chip_ || !lv_obj_is_valid(back_chip_)) {
        return;
    }
    // Dimmed, not hidden, only on the main menu where Back has nowhere to go (the same
    // always-there-sometimes-inert rule the SHIFT chip follows). At a mode's root it goes
    // Home (decision 21).
    const uint8_t flags = backAvailable() ? 1 : 0;
    if (drawn_back_ == flags)
        return;
    drawn_back_ = flags;
    lv_obj_set_style_text_color(back_label_, flags ? UI_COLOR_FG : UI_COLOR_DIMMER, LV_PART_MAIN);
    lv_obj_set_style_opa(back_chip_, flags ? LV_OPA_COVER : LV_OPA_60, LV_PART_MAIN);
}

void UINavigator::backChipEventCb(lv_event_t* e) {
    auto* self = static_cast<UINavigator*>(lv_event_get_user_data(e));
    if (self) {
        self->back();
    }
}

void UINavigator::buildHomeChip() {
    if (!header_) {
        return;
    }
    // Left of the Back icon, in the same style. A touch route only.
    drawn_home_ = 0xff;
    home_chip_ = lv_btn_create(header_);
    lv_obj_set_size(home_chip_, UI_HOME_CHIP_W, UI_HOME_CHIP_H);
    lv_obj_set_pos(home_chip_, UI_HOME_CHIP_X, UI_HOME_CHIP_Y);
    lv_obj_set_style_radius(home_chip_, UI_RADIUS_CHIP, 0);
    lv_obj_set_style_border_width(home_chip_, UI_BORDER_WIDTH, 0);
    lv_obj_set_style_shadow_width(home_chip_, 0, 0);
    lv_obj_set_style_bg_color(home_chip_, UI_COLOR_CARD_ALT, LV_PART_MAIN);
    lv_obj_set_style_border_color(home_chip_, UI_COLOR_LINE, LV_PART_MAIN);

    home_label_ = lv_label_create(home_chip_);
    lv_label_set_text(home_label_, LV_SYMBOL_HOME);
    lv_obj_set_style_text_font(home_label_, UI_FONT_BODY, 0);
    lv_obj_center(home_label_);

    lv_obj_add_event_cb(home_chip_, homeChipEventCb, LV_EVENT_CLICKED, this);
    refreshHomeChip();
}

void UINavigator::refreshHomeChip() {
    if (!home_chip_ || !lv_obj_is_valid(home_chip_)) {
        return;
    }
    // Dimmed on the main menu itself, where it would do nothing.
    const uint8_t flags = home_ ? 0 : 1;
    if (drawn_home_ == flags)
        return;
    drawn_home_ = flags;
    lv_obj_set_style_text_color(home_label_, flags ? UI_COLOR_FG : UI_COLOR_DIMMER, LV_PART_MAIN);
    lv_obj_set_style_opa(home_chip_, flags ? LV_OPA_COVER : LV_OPA_60, LV_PART_MAIN);
}

void UINavigator::trackChipEventCb(lv_event_t* e) {
    // The chip lives in the header, which push() leaves alone, so the picker can open
    // from inside the chip's own event (Back and Home do the same).
    auto* self = static_cast<UINavigator*>(lv_event_get_user_data(e));
    if (self) {
        self->openTrackPicker();
    }
}

void UINavigator::homeChipEventCb(lv_event_t* e) {
    auto* self = static_cast<UINavigator*>(lv_event_get_user_data(e));
    if (self) {
        self->goHome();
    }
}

void UINavigator::shiftChipEventCb(lv_event_t* e) {
    auto* self = static_cast<UINavigator*>(lv_event_get_user_data(e));
    if (self && self->activePageHasShiftedKeys()) {
        self->toggleShift();
    }
}

}  // namespace wavex_ui
