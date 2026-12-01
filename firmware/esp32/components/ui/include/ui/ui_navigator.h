// WaveX UI Navigation Manager (Stack-Based)
#pragma once

#include "sample_mem_warning_model.h"
#include "ui_cursor_chips.h"
#include "ui_header_tabs.h"
#include "ui_mode.h"
#include "ui_page.h"
#include "ui_softkey_bar.h"

#include <functional>
#include <memory>
#include <stack>

namespace wavex_ui {

/// Stack-based navigation manager: push/pop UI pages, driving page lifecycle
/// (onEnter/onExit) and softkey bar updates automatically.
class UINavigator {
   public:
    static UINavigator& instance() {
        static UINavigator inst;
        return inst;
    }

    /// Takes ownership of `page`.
    void push(std::shared_ptr<UIPage> page);

    /// Does nothing if only one page remains (root page).
    void pop();

    /**
     * @brief Unwind to the open mode's page in one step.
     *
     * Only the top page is live (each page below it was exited when its
     * child was pushed), so this exits the top, drops the rest and re-enters
     * the root - the intermediate pages are never rebuilt, which pop() in a
     * loop would do. No-op at the root.
     */
    void popToRoot();

    using PageFactory = std::function<std::shared_ptr<UIPage>()>;
    /// Registers what selectMode(mode) builds: the mode's tab host. Called once at
    /// start-up by initNavigationSystem(); the navigator owns no page constructors.
    /// The factory reads modeTab(mode) for the tab to open on.
    void setModeFactory(UiMode mode, PageFactory factory);
    bool hasMode(UiMode mode) const;

    /**
     * @brief A mode key press (Voice/Preset roadmap decision 17).
     *
     * Opens the mode at its remembered tab, replacing everything on the stack: a mode
     * is the navigation root, so pushed sub-pages are dropped. When `mode` is already
     * the open mode and `first_tab_if_open` is set, goes to the mode's first tab
     * instead. Returns false, changing nothing, for a mode with no factory or when the
     * active page refuses to leave (canLeave()).
     */
    bool selectMode(UiMode mode, bool first_tab_if_open = true);
    /// Opens `mode` on a named tab - the EDIT key's jumps and the debug console. Switches
    /// the live host's tab without rebuilding it when `mode` is open at its root.
    bool openModeTab(UiMode mode, uint8_t tab);
    /// The main menu (Home): the boot screen, the header's Home icon and the debug console's
    /// HOME verb. Replaces everything on the stack like a mode switch, so pushed sub-pages
    /// are dropped; no mode is open there (activeMode() is UiMode::None, so every mode LED
    /// is off). False, changing nothing, with no home page registered or when the active
    /// page refuses to leave.
    bool goHome();
    /// Registers what goHome() builds: the main menu. Called once at start-up.
    void setHomeFactory(PageFactory factory);
    /// Registers what openTrackPicker() pushes: the Track picker (Track setup's sixteen
    /// cards in pick mode, createTrackPickerPage()). Called once at start-up.
    void setTrackPickerFactory(PageFactory factory);
    /**
     * @brief Change the current Track by touch, from anywhere.
     *
     * Pushes the Track picker over the active page: the header's Track chip, the Samples
     * tab's destination cards and the debug console reach it. The picker names what every
     * Track holds, makes the tapped Track current (the cursor follows, as the panel's
     * TRACK_PREV / TRACK_NEXT keys do) and pops; Cancel/BACK leave the Track unchanged.
     * False, changing nothing, with no factory registered, with the picker already open
     * or when the active page refuses to leave (canLeave()).
     */
    bool openTrackPicker();
    /// True while the main menu is the open page.
    bool isHome() const { return home_; }
    /**
     * @brief BACK (the key and the header icon): pops a pushed sub-page; at a mode's root
     *        goes Home (decision 21). Does nothing on the main menu. False when nothing
     *        happened, including when the active page refuses to leave.
     */
    bool back();
    /// Whether back() would do anything - what the Back icon's dimming shows.
    bool backAvailable() const;
    /// The open mode - what the panel's mode LEDs show. UiMode::None until one opens.
    UiMode activeMode() const { return mode_; }
    /// The tab a mode last showed (or will open on). The mode's host records it.
    uint8_t modeTab(UiMode mode) const;
    void rememberModeTab(UiMode mode, uint8_t tab);
    /// TAB_PREV / TAB_NEXT: step the tabs of the active mode page, wrapping. False when
    /// the active page is a pushed sub-page with no tabs of its own.
    bool stepTab(int delta);
    /// The EDIT key: edits the focused item on the active tab. Whether it would do
    /// anything is canEdit() - the EDIT LED.
    bool pressEdit();
    bool editAvailable() const;

    std::shared_ptr<UIPage> active() const { return active_; }
    SoftkeyBar* softkeyBar() { return &softkeyBar_; }
    bool canPop() const { return stack_.size() > 1; }
    void refreshSoftkeys();

    /// Re-read the active page's contextLine() and headerStatus() into the
    /// header. Call from a page whose context or status changed without a
    /// push or pop (a Track switch, transport starting, say).
    void refreshContext();

    /// The header's tab strip: the mode's tabs, published by its tab host and
    /// cleared on every page change.
    HeaderTabs& headerTabs() { return header_tabs_; }
    /// The Back and Home icons in the header, for tests and the console.
    lv_obj_t* backChip() const { return back_chip_; }
    lv_obj_t* homeChip() const { return home_chip_; }
    void serviceNotices();
    /// The header's cursor chips (Track · Preset · Voice), for tests and the console.
    const CursorChips& cursorChips() const { return cursor_chips_; }
    uint32_t lockEvictions() const { return lock_evictions_; }
    /// Sample memory is low (SampleMemWarning): the header shows MEM LOW on
    /// any page without a status pill of its own.
    bool sampleMemoryLow() const { return mem_warning_.Low(); }
    size_t depth() const { return stack_.size(); }

    /**
     * @brief Shift modifier: reveals the active page's alternate softkey row.
     *
     * Sticky: touch-down toggles the alternate row immediately, allowing a
     * second finger to press an action while Shift is held. A tap still
     * latches it; one shifted action or navigation clears it.
     */
    void toggleShift();
    void setShift(bool on);
    bool isShifted() const { return shifted_; }

    /** True if the active page actually defines an alternate row. */
    bool activePageHasShiftedKeys() const;

    /** Called by the softkey bar after a shifted key fires, to unstick Shift. */
    void notifySoftkeyUsed();

   private:
    char notice_[128]{};
    uint32_t notice_at_ = 0, lock_evictions_ = 0;
    uint64_t notice_boot_ = 0;
    UINavigator() = default;
    ~UINavigator() = default;

    // Exits the top page and discards everything above the root without
    // re-entering anything. The caller decides what shows next.
    void unwindToRoot();
    // Builds the screen, header chrome and content area on the first page.
    void ensureScreen();
    // Replaces the whole stack with the page `mode`'s factory builds. UiMode::None is the
    // main menu (the home factory).
    bool rebuildMode(UiMode mode);
    // Enters `page` on top of the stack. `exit_current` is false when the
    // page below has already been exited (after unwindToRoot()).
    void enter(std::shared_ptr<UIPage> page, bool exit_current);
    void layoutContent();

    UiMode mode_ = UiMode::None;
    bool home_ = false;  // the main menu is open (mode_ is None then, and before the first page)
    PageFactory factories_[static_cast<size_t>(UiMode::Count)]{};
    uint8_t mode_tab_[static_cast<size_t>(UiMode::Count)]{};
    PageFactory track_picker_factory_;
    std::weak_ptr<UIPage> track_picker_;  // the pushed picker, so a second tap is a no-op

    lv_obj_t* screen_ = nullptr;
    lv_obj_t* header_ = nullptr;
    lv_obj_t* title_label_ = nullptr;
    lv_obj_t* context_label_ = nullptr;
    // DOT mode rewrites the label text. Retain the bounded presentation input
    // so identical backend refreshes cannot invalidate the header repeatedly.
    char header_context_[256]{};
    lv_obj_t* shift_rule_ = nullptr;
    lv_obj_t* rail_ = nullptr;  // accent rail left of the title
    // Status pill: text and tone cached so an identical refresh writes nothing.
    lv_obj_t* pill_ = nullptr;
    char pill_text_[32]{};
    uint8_t pill_tone_ = 0xff;
    bool pill_shown_ = false;
    SampleMemWarning mem_warning_;
    HeaderTabs header_tabs_;
    // Track · Preset · Voice from the global cursor, left of the tabs.
    CursorChips cursor_chips_;
    lv_obj_t* content_ = nullptr;
    lv_obj_t* shift_chip_ = nullptr;
    lv_obj_t* shift_label_ = nullptr;
    // Back icon, left of the SHIFT chip: touch = BACK (decision 18).
    lv_obj_t* back_chip_ = nullptr;
    lv_obj_t* back_label_ = nullptr;
    // Home icon, left of the Back icon: touch = HOME. Dimmed on the main menu itself.
    lv_obj_t* home_chip_ = nullptr;
    lv_obj_t* home_label_ = nullptr;
    uint8_t drawn_home_ = 0xff;
    uint8_t drawn_back_ = 0xff;
    uint8_t drawn_shift_ = 0xff;
    lv_obj_t* drawn_shift_rule_ = nullptr;
    bool shifted_ = false;

    void buildShiftChip();
    void refreshShiftChip();
    void buildBackChip();
    void refreshBackChip();
    static void backChipEventCb(lv_event_t* e);
    void buildHomeChip();
    void refreshHomeChip();
    static void homeChipEventCb(lv_event_t* e);
    static void trackChipEventCb(lv_event_t* e);
    void setHeaderFor(UIPage* page);
    // Places the pill, the tab strip and the context line against each
    // other. Runs only when one of them changed.
    void layoutHeader();
    static void headerLayoutCb(void* self);
    static void shiftChipEventCb(lv_event_t* e);
    std::stack<std::shared_ptr<UIPage>> stack_;
    std::shared_ptr<UIPage> active_;
    SoftkeyBar softkeyBar_;
};

}  // namespace wavex_ui
