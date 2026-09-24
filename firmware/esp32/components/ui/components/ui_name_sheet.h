// WaveX name-entry sheet: one keyboard, used on every naming screen
#pragma once

#include <lvgl.h>

#include <cstdint>
#include <functional>

namespace wavex_ui {

/**
 * @brief A bottom sheet with a name field, a counter and the WaveX keyboard.
 *
 * Every naming screen (take names, Pattern slots, Project files, Banks, kit
 * copies) opens this rather than its own keyboard, so the layout, key map,
 * character filtering and confirm/cancel path are one thing. The sheet
 * slides over the lower part of the page and dims the rest, so the context
 * being named (the slot list, the pad) stays visible above it.
 *
 * The keyboard's ✓ key and the page's Confirm softkey both end in
 * `on_confirm(text)`; its ⌫/mode keys and the Cancel softkey in
 * `on_cancel()`. Key presses are delivered through lv_async_call, so a
 * callback may close the sheet (which deletes the keyboard that raised the
 * event) without deleting an object mid-event. nameSheetConfirm() and
 * nameSheetCancel() are for softkeys and the console, which already run
 * outside widget events, and call back directly.
 *
 * Owns nothing a page must free: nameSheetClose() deletes the widgets and
 * cancels any callback still queued. Page exit must call it before the
 * root is deleted only if the page wants the cancel callback; deleting the
 * root deletes the sheet with it either way.
 */
struct NameSheet {
    lv_obj_t* dim = nullptr;       ///< scrim over the page; owns everything below
    lv_obj_t* sheet = nullptr;     ///< the bottom sheet
    lv_obj_t* input = nullptr;     ///< lv_textarea, one line
    lv_obj_t* counter = nullptr;   ///< "9 / 23"
    lv_obj_t* keyboard = nullptr;  ///< lv_keyboard with the WaveX maps
    bool open() const { return dim != nullptr; }
};

struct NameSheetConfig {
    const char* initial = "";      ///< starting text, cursor at its end
    const char* placeholder = "";  ///< shown while empty
    /// lv_textarea accepted-character set; nullptr accepts anything.
    /// File names pass the FAT-safe set; anything else is dropped at the key.
    const char* accepted = nullptr;
    uint16_t max_len = 23;
};

/// Opens the sheet over `page_root` (the page's UI_CONTENT_HEIGHT root).
NameSheet nameSheetOpen(lv_obj_t* page_root,
                        const NameSheetConfig& config,
                        std::function<void(const char*)> on_confirm,
                        std::function<void()> on_cancel);

/// Deletes the sheet and forgets its callbacks. Safe on a closed handle.
void nameSheetClose(NameSheet& sheet);

/// Current field text; "" when closed.
const char* nameSheetText(const NameSheet& sheet);

/// The Confirm / Cancel softkey actions. Call outside the sheet's own
/// widget events; both may close the sheet from the callback.
void nameSheetConfirm(NameSheet& sheet);
void nameSheetCancel(NameSheet& sheet);

/// The FAT-safe name characters every file-naming page accepts.
extern const char* const kNameSheetFileChars;

}  // namespace wavex_ui
