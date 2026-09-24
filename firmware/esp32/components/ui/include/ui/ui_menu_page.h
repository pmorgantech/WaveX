// WaveX UI Menu Page Class
#pragma once

#include <lvgl.h>

#include "input_event.h"
#include "ui_menu_item.h"
#include "ui_navigator.h"
#include "ui_page.h"

#include <memory>
#include <vector>

namespace wavex_ui {

/// Menu page for hierarchical navigation: a list of items with encoder/button
/// navigation, each opening a submenu, a page, or triggering an action.
class UIMenuPage : public UIPage {
   public:
    explicit UIMenuPage(std::string title) : title_(std::move(title)) {}

    const char* name() const override { return title_.c_str(); }

    /// "Track N" - the one root-level fact honest without opening anything
    /// else (current_track.h). Kept current across the global Track -/+ keys
    /// by onTrackChanged().
    const char* contextLine() const override { return context_line_; }

    void addItem(const std::string& label, std::function<void()> onSelect) {
        items_.push_back({label, {}, {}, {}, std::move(onSelect), {}});
    }

    void addItem(const std::string& label,
                 const std::string& purpose,
                 std::function<std::string()> context,
                 std::function<bool()> ok,
                 std::function<void()> onSelect,
                 std::string hint = {}) {
        items_.push_back({label,
                          purpose,
                          std::move(context),
                          std::move(ok),
                          std::move(onSelect),
                          std::move(hint)});
    }

    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    void onInput(const InputEvent& evt) override;
    void onTrackChanged() override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    size_t consoleState(char* out, size_t cap, size_t len) override;

   protected:
    std::string title_;
    std::vector<MenuItem> items_;
    int selected_ = 0;
    lv_timer_t* context_timer_ = nullptr;
    char context_line_[16] = "";

    /// The widgets of one card that outlive its construction. Keeping them
    /// means selection and live context are one style write and one label
    /// write, rather than tearing the whole grid down and rebuilding it.
    struct Row {
        lv_obj_t* card = nullptr;
        lv_obj_t* chip = nullptr;        ///< 48x48 number chip, top-left
        lv_obj_t* chip_label = nullptr;  ///< "01".."08" inside the chip
        lv_obj_t* context = nullptr;
        lv_obj_t* dot = nullptr;
        int last_ok = -1;  // tri-state: unknown / false / true
    };
    std::vector<Row> rows_;

    void rebuildGrid();
    void applyRowState(size_t index);
    void refreshContext();
    void updateContextLine();
    void moveSelection(int delta);
    void activateSelection();
};

}  // namespace wavex_ui
