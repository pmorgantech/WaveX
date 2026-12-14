// WaveX UI Settings Page
#pragma once

#include <lvgl.h>

#include "components/ui_controls.h"
#include "input_event.h"
#include "ui_navigator.h"
#include "ui_page.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace wavex_ui {

/**
 * @brief What a settings row is, which decides how it draws and whether the
 *        encoder can land on it.
 *
 * `Unimplemented` exists because the alternative - a row that looks editable,
 * moves when you turn the encoder, and quietly logs the new value to a serial
 * port nobody is watching - is worse than no row at all. Anything the firmware
 * cannot actually do says so on the panel.
 *
 * `Section` is a caps-label divider ("INPUTS", "CLOCK") spanning both grid
 * columns - never selectable, never drawn as a card.
 */
enum class SettingKind {
    Value,          ///< Editable integer, adjusted with the encoder or its control
    Info,           ///< Read-only text in the control column (version, size, ...)
    Unimplemented,  ///< Read-only, dimmed, control column says it does nothing yet
    Section,        ///< Non-selectable caps-label header spanning both columns
};

struct Setting {
    std::string label;
    int value = 0;
    int minValue = 0;
    int maxValue = 0;
    std::function<void(int)> onChange;

    SettingKind kind = SettingKind::Value;

    /// Info: the text drawn in the control column (mono, or a short
    /// uppercase word as a chip - see UISettingsPage::rebuildList()).
    /// Unimplemented: the reason nothing happens, shown as the row's
    /// subtitle when no explicit setDesc() overrides it - the control
    /// column always reads "COMING SOON" instead.
    std::string text;

    /// The dim UI_FONT_SMALL line under the title - what the setting means,
    /// the range it accepts, or (for Unimplemented, when left unset) falls
    /// back to `text`. Empty means no subtitle at all.
    std::string desc;

    /// Value rows only: renders the number as something a person reads
    /// ("Omni", "C#3") instead of the raw integer. Null means "%d". Also
    /// supplies a Segmented control's labels, called once per option as
    /// format(minValue..maxValue).
    std::function<std::string(int)> format;

    /// Value rows only: a two-value row (minValue==0, maxValue==1) draws as
    /// a Toggle by default; set true for a row whose two values are named
    /// modes rather than an on/off flag (Device/Host, Internal/MIDI), which
    /// reads better as a Segmented control. See UISettingsPage::setSegmented().
    bool preferSegmented = false;

    /// Info rows only: makes the control column a small accent button
    /// (e.g. "Open Project ->") instead of plain text, calling this on
    /// press/click. Null means the row is not actionable. See
    /// UISettingsPage::setAction().
    std::function<void()> onActivate;

    bool editable() const { return kind == SettingKind::Value; }

    /// The encoder can come to rest here: a value to change, or an action to run.
    bool selectable() const { return editable() || (kind == SettingKind::Info && onActivate); }
};

/**
 * @brief Settings page: a two-column grid of row-cards, encoder- and
 *        touch-edited.
 *
 * Rows are `Setting`s. NAV_A walks the rows and NAV_B changes the focused row's
 * value (there is no edit mode); a push flips a two-value row or runs an action
 * row. Touch works on each row's own control. `Unimplemented` and `Section`
 * rows, and `Info` rows with no action, are skipped by the selection, so the
 * encoder cannot come to rest on something it cannot change.
 *
 * Layout is against the navigator's content area (1280x637, less a tab bar
 * when hosted in one that draws its own rather than header chips) - not a
 * fixed box - so a page with many rows scrolls rather than clipping.
 */
class UISettingsPage : public UIPage {
   public:
    explicit UISettingsPage(std::string title) : title_(std::move(title)) {}

    const char* name() const override { return title_.c_str(); }

    /// onChange fires on the UI task when the encoder or the row's control
    /// commits a new value.
    void addSetting(const std::string& label,
                    int value,
                    int minValue,
                    int maxValue,
                    std::function<void(int)> onChange,
                    std::function<std::string(int)> format = nullptr) {
        Setting s;
        s.label = label;
        s.value = value;
        s.minValue = minValue;
        s.maxValue = maxValue;
        s.onChange = std::move(onChange);
        s.kind = SettingKind::Value;
        s.format = std::move(format);
        settings_.push_back(std::move(s));
    }

    /// Attach the subtitle line to an already-added row (any kind). Separate
    /// from addSetting()/addInfo()/addUnimplemented() so their existing call
    /// sites do not all have to grow an argument. Live: updates the drawn
    /// subtitle in place if the row has already been built.
    void setDesc(const std::string& label, const std::string& desc) {
        for (Setting& s: settings_) {
            if (s.label == label) {
                if (s.desc == desc) {
                    return;
                }
                s.desc = desc;
                updateSubtitle(s.label);
                return;
            }
        }
    }

    /// Draw an already-added two-value row as a Segmented control (named
    /// modes) rather than the default Toggle. No effect on rows outside
    /// minValue==0/maxValue==1; call before onEnter() rebuilds the grid.
    void setSegmented(const std::string& label) {
        for (Setting& s: settings_) {
            if (s.label == label) {
                s.preferSegmented = true;
                return;
            }
        }
    }

    /// Make an already-added Info row's control column a small accent
    /// button that calls `action` on press, instead of plain text.
    void setAction(const std::string& label, std::function<void()> action) {
        for (Setting& s: settings_) {
            if (s.label == label) {
                s.onActivate = std::move(action);
                return;
            }
        }
    }

    void addInfo(const std::string& label, const std::string& text) {
        Setting s;
        s.label = label;
        s.kind = SettingKind::Info;
        s.text = text;
        settings_.push_back(std::move(s));
    }

    /**
     * @brief Add a row that names something the firmware does not do yet.
     * @param reason Short, plain wording shown as the row's subtitle unless
     *               setDesc() overrides it. It is read on the panel by
     *               someone deciding whether the control is broken, so say
     *               what is missing, not "TODO".
     */
    void addUnimplemented(const std::string& label, const std::string& reason) {
        Setting s;
        s.label = label;
        s.kind = SettingKind::Unimplemented;
        s.text = reason;
        settings_.push_back(std::move(s));
    }

    /// A caps-label divider ("INPUTS", "CLOCK") spanning both grid columns.
    /// Never selectable; always starts a fresh row.
    void addSection(const std::string& label) {
        Setting s;
        s.label = label;
        s.kind = SettingKind::Section;
        settings_.push_back(std::move(s));
    }

    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    void onInput(const InputEvent& evt) override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;

   protected:
    // Protected (not private) so purpose-built settings pages - e.g. the CV
    // calibration page - can subclass, reuse the list/edit mechanics, and
    // provide their own softkeys and value refresh.
    std::string title_;
    std::vector<Setting> settings_;
    int selectedSetting_ = -1;  ///< -1 when the page has no editable row

    lv_obj_t* list_ = nullptr;
    /// One row-card per setting, indexed with settings_ (nullptr for a
    /// Section entry, which draws a caps label instead of a card).
    std::vector<lv_obj_t*> rows_;
    /// The control-column label for an Info row (plain text or a chip);
    /// nullptr for every other kind. Indexed with settings_, so a subclass
    /// updating a live fact (UISystemInfoPage::setRowText()) can keep
    /// writing this directly by index.
    std::vector<lv_obj_t*> valueLabels_;

    /// Row currently carrying the selected/editing accent border. Tracked so
    /// a selection change restyles two cards instead of invalidating every
    /// one.
    int styledRow_ = -1;

    /// True when at least one row can be edited.
    bool hasEditableRow() const;
    /// True when at least one row can be selected (changed or run).
    bool hasSelectableRow() const;

    /**
     * @brief Rebuild the settings grid display.
     *
     * Full teardown and rebuild - page-entry cost, so it uses shared styles
     * rather than per-object style properties. Selection changes go through
     * refreshSelection() instead, which touches only the two affected cards.
     */
    void rebuildList();

    /// Restyles cards to match selectedSetting_ via cardSetFocus().
    void refreshSelection();

    /// +1 down, -1 up; skips rows that cannot be edited.
    void moveSelection(int delta);

    void adjustValue(int delta);
    /// Push: flip a two-value row, or run an action row.
    void activateSelection();
    void updateSetting(int settingIndex, int newValue);

    /// Renders one row's value/control text into `out` (Value rows only need
    /// this - Info rows read straight from `text`).
    void formatValue(const Setting& s, char* out, size_t out_len) const;

   private:
    // Per-row control handles. At most one of the three is populated per
    // settings_ index, chosen by controlKindFor() in the .cpp from the
    // setting's kind/range/format; none of it is exposed to subclasses,
    // which only ever read/write `settings_` and call rebuildList().
    std::vector<Toggle> toggles_;
    std::vector<Segmented> segControls_;
    std::vector<Stepper> steppers_;
    std::vector<lv_obj_t*> subtitles_;  ///< dim UI_FONT_SMALL line under the title, or null
    lv_obj_t* hint_ = nullptr;          ///< the one hint line above the softkeys

    /// Writes settings_[label]'s current desc (or its Unimplemented-reason
    /// fallback) into the row's live subtitle label, if the row exists.
    void updateSubtitle(const std::string& label);
};

}  // namespace wavex_ui
