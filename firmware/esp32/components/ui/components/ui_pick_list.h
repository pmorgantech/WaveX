// WaveX scrolling pick list: grouped rows, one selected, shared by Sample > Process and
// the playback picker. Lists stop at their ends; they never wrap.
#pragma once

#include <lvgl.h>

#include <cstdint>
#include <functional>
#include <vector>

namespace wavex_ui {

struct PickListEntry {
    const char* group;  ///< non-null starts a section with this header
    const char* label;  ///< the row text
};

/**
 * @brief A vertically scrolling list of 64 px rows under optional section headers.
 *
 * The selection never lands on a header. Taps select (and call `on_tap`); the owner
 * decides what a push does. The object must not move or be copied after create(): the
 * rows keep a pointer to it.
 */
class PickList {
   public:
    /// Builds inside `parent` at x,y,w,h. `entry(i)` is called during create only, and
    /// its strings are copied by LVGL.
    void create(lv_obj_t* parent,
                int32_t x,
                int32_t y,
                int32_t w,
                int32_t h,
                int count,
                const std::function<PickListEntry(int)>& entry,
                std::function<void(int)> on_tap = {});
    /// Clamps to [0, count), repaints and scrolls the row into view.
    void select(int index);
    int selected() const { return selected_; }
    int count() const { return static_cast<int>(rows_.size()); }
    /// Drops the LVGL pointers after the parent has been deleted.
    void forget();

   private:
    void paint(int index, bool selected);
    lv_obj_t* list_ = nullptr;
    std::vector<lv_obj_t*> rows_;
    std::function<void(int)> on_tap_;
    int selected_ = 0;
};

}  // namespace wavex_ui
