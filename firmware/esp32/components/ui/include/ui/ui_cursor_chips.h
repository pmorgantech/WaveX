// WaveX header cursor chips: Track · Preset · Voice, from every page
#pragma once

#include <lvgl.h>

#include <cstdint>

namespace wavex_ui {

/**
 * @brief The global cursor (ui/current_cursor.h) drawn as three small chips in the
 *        navigation header: "T3", "P7 Warm Pad", "V12 Kick".
 *
 * The chips sit between the title/context and the page's tab strip and are placed by
 * the navigator's layoutHeader() with whatever width is left. Layout priority when
 * the header is crowded: all three; then Track and Voice (the Preset chip hides);
 * then Track and a clipped Voice; then none. A none Preset or Voice shows no chip
 * (rather than a placeholder), so a Track with no Preset reads just "T3".
 *
 * Text is rewritten only when it changed, and refresh() reports a change so the
 * navigator re-places the header only then. UI task only.
 */
class CursorChips {
   public:
    /// Build the (hidden) chips into `header`.
    void create(lv_obj_t* header);
    /// Re-read the cursor into the chip texts. True when any text or visibility
    /// changed (the header needs a new layout).
    bool refresh();
    /// Place the chips so their right edge is at `right_x`. `preferred_width` leaves
    /// the page's context line a readable share; `hard_width` is all the room there
    /// is (the context line then yields). Hides what does not fit, as above.
    void place(int32_t right_x, int32_t preferred_width, int32_t hard_width);
    /// Left edge in header coordinates (valid after place()); right_x when empty.
    int32_t left() const { return left_; }
    bool empty() const { return !shown_[0]; }
    /// For tests: the chips' current text, and whether each is visible.
    const char* text(uint32_t chip) const;
    bool visible(uint32_t chip) const { return chip < 3 && shown_[chip]; }
    /// The Track chip: the one chip that takes touch. The navigator wires its click to
    /// openTrackPicker(), so the Track can be changed from every page the way the
    /// panel's TRACK_PREV / TRACK_NEXT keys change it. Null before create().
    lv_obj_t* trackChip() const { return chips_[0]; }

   private:
    static constexpr uint32_t kChips = 3;  // Track, Preset, Voice
    lv_obj_t* chips_[kChips]{};
    lv_obj_t* labels_[kChips]{};
    char text_[kChips][48]{};
    bool shown_[kChips]{};
    bool wanted_[kChips]{};
    int32_t left_ = 0;
};

}  // namespace wavex_ui
