// WaveX UI Page Abstraction
#pragma once

#include <lvgl.h>

#include "encoder_binding.h"
#include "input_event.h"
#include "panel/panel_led_state.h"
#include "ui_softkey.h"

#include <memory>
#include <string>

namespace wavex_ui {

/// Fill colour of the header status pill, by what the status means.
enum class HeaderTone : uint8_t { Ok = 0, Warn, Err, Accent };

/**
 * @brief An optional status pill at the right of the header.
 *
 * A short caps word about the page's live state - PLAYING, LINK OK, APPLIED,
 * RECORDING - filled in the tone's colour. `text` null hides the pill. The
 * navigator copies the text, so it may point at a member buffer.
 */
struct HeaderStatus {
    const char* text = nullptr;
    HeaderTone tone = HeaderTone::Ok;
};

/// Base class for all UI pages/screens. Each page manages its own LVGL
/// objects, state, and input handling, and can be pushed/popped from a
/// navigation stack (see UINavigator).
class UIPage {
   public:
    virtual ~UIPage() = default;

    virtual const char* name() const = 0;
    virtual void onEnter(lv_obj_t* parent) = 0;
    virtual void onExit() {}
    // A page with an outgoing final edit can keep its delivery service alive.
    virtual bool canLeave() { return true; }
    virtual void onInput(const InputEvent& /*evt*/) {}

    /**
     * @brief The shared current Track (current_track.h) changed under the page.
     *
     * The panel's Track -/+ keys are global (panel-controls.md §4.3): the
     * InputDispatcher steps the Track and asks the Daisy for its binding, then
     * calls this so a page showing the Track can redraw. Default does
     * nothing; a page that shows the Track label or its binding overrides.
     */
    virtual void onTrackChanged() {}
    // Read under the UI lock. Backend-confirmed or held local presentation state.
    virtual EncoderBindings encoderBindings() { return {}; }
    virtual void servicePanelControls() {}
    virtual PanelPageLeds panelLeds() const { return {}; }

    /**
     * @brief Optional second line in the header, beside the page title.
     *
     * What the page is currently acting on - the Track, Voice or sample
     * whose state the softkeys will change. Returning nullptr (the default)
     * leaves the header showing only the title, which is right for pages that
     * act on nothing in particular.
     *
     * Read on entry and whenever the page calls
     * UINavigator::refreshContext(); the returned pointer is copied
     * immediately, so it may point at a member buffer the page rewrites.
     */
    virtual const char* contextLine() const { return nullptr; }

    /**
     * @brief Optional status pill in the header; see HeaderStatus.
     *
     * Read with contextLine(): on entry and on every
     * UINavigator::refreshContext(). Default is no pill.
     */
    virtual HeaderStatus headerStatus() const { return {}; }

    virtual std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() {
        return {};  // Default: no softkeys
    }

    /**
     * @brief Alternate softkey row, revealed while Shift is latched.
     *
     * Default is empty, which the navigator reads as "this page has no
     * alternates" - Shift then does nothing visible rather than blanking the
     * row, so pressing it on a page that does not use it is harmless.
     */
    virtual std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() { return {}; }

    /**
     * @brief Debug-harness hooks (docs/features/debug-harness-and-hil.md §4).
     *
     * consoleState() appends the page's own " key=value" pairs to a STATE
     * reply (WaveX::Debug::AppendKv*); consoleCommand() handles a "PAGE"
     * verb's arguments and writes a reply body, returning false when the
     * page does not know the command. Both run on the UI task under the
     * LVGL lock. Defaults do nothing; pages that carry test-relevant state
     * (a status line, a picker, a selected file) opt in.
     */
    virtual size_t consoleState(char* /*out*/, size_t /*cap*/, size_t len) { return len; }
    virtual bool consoleCommand(const char* /*args*/, char* /*reply*/, size_t /*cap*/) {
        return false;
    }

    /**
     * @brief Mode and tab navigation (Voice/Preset roadmap decisions 17-19).
     *
     * A mode's tab host overrides these; every other page leaves the defaults. The panel's
     * TAB_PREV / TAB_NEXT call stepTab() on the active page, the navigator calls
     * selectTab() to open a mode at a tab.
     */
    virtual bool stepTab(int /*delta*/) { return false; }
    virtual bool selectTab(uint8_t /*index*/) { return false; }

    /**
     * @brief The EDIT key: edit what this tab is looking at (decision 17).
     *
     * A list tab sets the global cursor from its focused item and jumps to the mode's
     * editor tab (UINavigator::openModeTab). canEdit() is what the EDIT LED shows:
     * true only when onEdit() would do something right now.
     */
    virtual bool canEdit() const { return false; }
    virtual bool onEdit() { return false; }

    lv_obj_t* root() const { return root_; }

   protected:
    lv_obj_t* root_ = nullptr;
};

}  // namespace wavex_ui
