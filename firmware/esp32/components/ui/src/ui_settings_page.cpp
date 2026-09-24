// WaveX UI Settings Page Implementation
#include "ui/ui_settings_page.h"

#include <esp_log.h>

#include "../styles/ui_styles.h"
#include "../styles/ui_theme.h"
#include "esp_lvgl_port.h"
#include "ui/ui_palette.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

// LVGL locking macros. The port mutex is recursive (esp_lvgl_port uses
// xSemaphoreTakeRecursive), so taking it here is safe even though onEnter is
// called with it already held by the navigator.
#define LV_LOCK() lvgl_port_lock(portMAX_DELAY)
#define LV_UNLOCK() lvgl_port_unlock()

static const char* TAG = "UI_SETTINGS_PAGE";

namespace wavex_ui {

using namespace wavex_ui::palette;

namespace {

// Geometry: a two-column grid of 96 px row-cards (design turn 4b), replacing
// both the old 72 px single-column rows and the 2x2 tile mode - one shape
// scrolls when it has to, so there is no longer a settings tab whose row
// count decides which layout it gets.
constexpr int kRowH = 96;
constexpr int kGap = UI_GUTTER_WIDE;  // between cards, matching the mock's grid gap
constexpr int kControlPad = 20;       // inside a card: left/right inset
constexpr int kTitleGap = 16;         // gap between the text block and the control
constexpr int kSectionAdvance = 34;   // a Section header's own row height
constexpr int kMinTitleW = 140;       // floor so a control never crowds the title to nothing

// Toggle/Segmented/Stepper are real touch controls, so their width is fixed
// up front like the rest of this codebase's controls. Segmented is adaptive
// (segCount * segW, clamped so the title keeps kMinTitleW) because it is the
// only one of the three whose size depends on the setting.
constexpr int kStepperW = 220;
constexpr int kSegW = 110;

// Info/chip/"COMING SOON" controls are not touch targets with a fixed
// footprint - they are read-only text, so they get exactly the width their
// own content needs (LV_SIZE_CONTENT, measured once after creation) rather
// than a guess, so a short value like "Host" leaves the title the rest of
// the card. kInfoTextMaxW is only a backstop against a pathologically long
// sentence crowding the title past kMinTitleW; every string this page
// actually shows is well under it.
constexpr int kInfoTextMaxW = 340;

// What a row's control column actually is, decided once at rebuild from the
// setting's kind/range/format. Exactly one of {toggles_, segControls_,
// steppers_} is populated per Value row; Info/Unimplemented get a label.
enum class RowControlKind { None, Toggle, Segmented, Stepper, InfoText, InfoChip, ComingSoon };

// A chip reads as a status word, not a sentence: short, and every cased
// character upper-case. "UNAVAILABLE" and "COMING SOON" qualify; "Device",
// "Waiting for connection" and "-" (no letters) fall through to plain mono
// text. Evaluated once at rebuild from the row's current text - safe because
// every Info row that ever becomes an upper-case word on this page fixes
// that word at construction (DIN MIDI in's UNAVAILABLE, disabled-in-build
// notices); the rows whose text changes live (USB active mode, USB
// connection, ...) never become one.
bool looksLikeChip(const std::string& text) {
    if (text.empty() || text.size() > 14) {
        return false;
    }
    bool hasLetter = false;
    for (unsigned char c: text) {
        if (std::isalpha(c)) {
            hasLetter = true;
            if (!std::isupper(c)) {
                return false;
            }
        } else if (c != ' ') {
            return false;
        }
    }
    return hasLetter;
}

RowControlKind controlKindFor(const Setting& s) {
    switch (s.kind) {
        case SettingKind::Section:
            return RowControlKind::None;
        case SettingKind::Unimplemented:
            return RowControlKind::ComingSoon;
        case SettingKind::Info:
            return looksLikeChip(s.text) ? RowControlKind::InfoChip : RowControlKind::InfoText;
        case SettingKind::Value:
            break;
    }
    // Priority order matters: an explicit 0..1 boolean is a Toggle unless the
    // row asked to be a Segmented pair of named modes (setSegmented()); a
    // wider 2..5-value row with a format() is a Segmented control; anything
    // else steps through a Stepper.
    if (!s.preferSegmented && s.minValue == 0 && s.maxValue == 1) {
        return RowControlKind::Toggle;
    }
    const int count = s.maxValue - s.minValue + 1;
    if (s.format && count >= 2 && count <= static_cast<int>(kSegmentMax)) {
        return RowControlKind::Segmented;
    }
    return RowControlKind::Stepper;
}

// Toggle/Segmented/Stepper only: their width has to be known before they are
// built (the *Create() calls take w explicitly), unlike Info/chip controls,
// which are built first and measured - see the RowControlKind::InfoText/
// InfoChip/ComingSoon cases in rebuildList().
int controlWidthFor(RowControlKind kind, const Setting& s, int colW) {
    switch (kind) {
        case RowControlKind::Toggle:
            return UI_TOGGLE_WIDTH;
        case RowControlKind::Stepper:
            return kStepperW;
        case RowControlKind::Segmented: {
            const int count = std::max(1, s.maxValue - s.minValue + 1);
            const int maxTotal = colW - 2 * kControlPad - kTitleGap - kMinTitleW;
            const int perSeg = std::clamp(maxTotal / count, 60, kSegW);
            return perSeg * count + 2 * 4 + (count - 1) * 4;  // well pad_all=4, pad_gap=4
        }
        case RowControlKind::InfoText:
        case RowControlKind::InfoChip:
        case RowControlKind::ComingSoon:
        case RowControlKind::None:
            return 0;
    }
    return 0;
}

// The subtitle a row draws: an explicit setDesc() always wins; an
// Unimplemented row with none falls back to its reason, since the control
// column now always reads "COMING SOON" rather than the reason itself.
const std::string& effectiveDesc(const Setting& s) {
    return (s.desc.empty() && s.kind == SettingKind::Unimplemented) ? s.text : s.desc;
}

// These labels are LV_SIZE_CONTENT with no children. Ask LVGL for the
// intrinsic text width plus its own padding/border, without laying out the
// entire partially constructed screen once for every Info/chip row.
int labelContentWidth(lv_obj_t* label) {
    return static_cast<int>(lv_obj_get_self_width(label) +
                            lv_obj_get_style_space_left(label, LV_PART_MAIN) +
                            lv_obj_get_style_space_right(label, LV_PART_MAIN));
}

// Shared styles: one set for the whole component, referenced by every row.
//
// Every lv_obj_set_style_*() call stores a property in the object's own style
// list, which allocates. A settings page builds a dozen-plus cards of two or
// three objects each, and page entry is what this UI pays for
// (docs/roadmap.md), so the properties identical across rows live in one
// style each and the rows only add them.
//
// Function-local statics: initialised once, never destroyed, which is what an
// lv_style_t referenced by live objects requires. UI task only.
struct RowStyles {
    lv_style_t title;
    lv_style_t subtitle;
    lv_style_t info_text;
    lv_style_t dim_card, dim_title, dim_text, dim_chip;
};

const RowStyles& rowStyles() {
    static RowStyles s;
    static bool ready = false;
    if (ready) {
        return s;
    }

    lv_style_init(&s.title);
    lv_style_set_text_font(&s.title, UI_FONT_TITLE);
    lv_style_set_text_color(&s.title, UI_COLOR_FG);

    lv_style_init(&s.subtitle);
    lv_style_set_text_font(&s.subtitle, UI_FONT_SMALL);
    lv_style_set_text_color(&s.subtitle, UI_COLOR_DIM);

    lv_style_init(&s.info_text);
    lv_style_set_text_font(&s.info_text, UI_FONT_MONO_SMALL);
    lv_style_set_text_color(&s.info_text, UI_COLOR_DIM);
    lv_style_set_text_align(&s.info_text, LV_TEXT_ALIGN_RIGHT);

    // Unimplemented rows contain only a card, title, subtitle and chip,
    // always over this page's opaque background. Preblend their theme colours
    // once instead of allocating/compositing a 50%-opacity layer per card.
    const auto dim = [](lv_color_t color) { return lv_color_mix(color, UI_COLOR_BG, LV_OPA_50); };
    lv_style_init(&s.dim_card);
    lv_style_set_bg_color(&s.dim_card, dim(UI_COLOR_CARD));
    lv_style_set_border_color(&s.dim_card, dim(UI_COLOR_LINE));
    lv_style_init(&s.dim_title);
    lv_style_set_text_color(&s.dim_title, dim(UI_COLOR_FG));
    lv_style_init(&s.dim_text);
    lv_style_set_text_color(&s.dim_text, dim(UI_COLOR_DIM));
    lv_style_init(&s.dim_chip);
    lv_style_set_bg_color(&s.dim_chip, dim(UI_COLOR_LINE));
    lv_style_set_text_color(&s.dim_chip, dim(UI_COLOR_DIM));

    ready = true;
    return s;
}

}  // namespace

void UISettingsPage::formatValue(const Setting& s, char* out, size_t out_len) const {
    if (s.kind != SettingKind::Value) {
        snprintf(out, out_len, "%s", s.text.c_str());
        return;
    }
    if (s.format) {
        snprintf(out, out_len, "%s", s.format(s.value).c_str());
        return;
    }
    snprintf(out, out_len, "%d", s.value);
}

bool UISettingsPage::hasEditableRow() const {
    for (const auto& s: settings_) {
        if (s.editable()) {
            return true;
        }
    }
    return false;
}

void UISettingsPage::onEnter(lv_obj_t* parent) {
    // NOTE: onEnter is called from UINavigator::push/pop (or UITabHostPage)
    // which already holds the LVGL lock.
    root_ = lv_obj_create(parent);
    lv_obj_remove_style_all(root_);
    lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(root_, lv_color_hex(kColBg), LV_PART_MAIN);
    lv_obj_align(root_, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    // No title label: the navigator header names the page and, inside a tab
    // group, the tab bar names it again. A third copy only costs rows.
    list_ = lv_obj_create(root_);
    lv_obj_remove_style_all(list_);
    lv_obj_set_style_bg_opa(list_, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_pos(list_, 0, 0);
    lv_obj_set_scroll_dir(list_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list_, LV_SCROLLBAR_MODE_AUTO);

    // Reserve the bottom UI_HINT_HEIGHT strip for the hint line rather than
    // letting the grid scroll under it. Every Settings tab is hosted through
    // UITabHostPage/TabBar::Header now, which gives the page the full fixed
    // 1280x637 content area (the tab bar itself lives in the header), so this
    // is a known constant rather than something to measure - reading
    // root_'s own height back here used to return the pre-tabview-layout
    // size on real hardware (root_'s lv_pct(100) had not yet resolved
    // against its real hosted parent), which sized list_ too tall and let a
    // CLOCK row lay out past the true bottom of the content area, invisible
    // behind the hint line instead of being scrolled to.
    lv_obj_set_size(list_, lv_pct(100), UI_CONTENT_HEIGHT - UI_HINT_HEIGHT);

    hint_ = hintCreate(root_);
    lv_label_set_text(hint_, "Tap a control, or focus a row with the encoder and click.");

    // Land the selection on the first row that can actually be edited.
    if (selectedSetting_ < 0 || selectedSetting_ >= static_cast<int>(settings_.size()) ||
        !settings_[static_cast<size_t>(selectedSetting_)].editable()) {
        selectedSetting_ = -1;
        for (size_t i = 0; i < settings_.size(); ++i) {
            if (settings_[i].editable()) {
                selectedSetting_ = static_cast<int>(i);
                break;
            }
        }
    }
    editingValue_ = false;

    rebuildList();
}

void UISettingsPage::onExit() {
    // NOTE: onExit is called with the LVGL lock already held (see onEnter).
    if (root_) {
        lv_obj_del(root_);
        root_ = nullptr;
        list_ = nullptr;
        hint_ = nullptr;
        rows_.clear();
        valueLabels_.clear();
        subtitles_.clear();
        toggles_.clear();
        segControls_.clear();
        steppers_.clear();
        styledRow_ = -1;
    }
    editingValue_ = false;
}

void UISettingsPage::onInput(const InputEvent& evt) {
    switch (evt.type) {
        case InputType::EncoderLeft:
            if (editingValue_) {
                adjustValue(-1);
            } else {
                moveSelection(-1);
            }
            break;
        case InputType::EncoderRight:
            if (editingValue_) {
                adjustValue(+1);
            } else {
                moveSelection(+1);
            }
            break;
        case InputType::ButtonPress:
        case InputType::EncoderClick:
            toggleEditMode();
            break;
        default:
            break;
    }
}

std::array<Softkey, NUM_SOFTKEYS> UISettingsPage::getSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};

    keys[0] = {"Back", []() { UINavigator::instance().pop(); }};

    // A disabled key with a reason beats a key that toggles a mode nothing
    // responds to - read-only pages (System, Storage) have nothing to edit.
    if (hasEditableRow()) {
        keys[1] = {editingValue_ ? "Done" : "Edit", [this]() { toggleEditMode(); }};
    } else {
        keys[1] = {"Edit", nullptr, false, "nothing on this page is editable"};
    }

    return keys;
}

void UISettingsPage::rebuildList() {
    if (!list_) {
        return;
    }
    LV_LOCK();

    lv_obj_clean(list_);
    const size_t n = settings_.size();
    rows_.assign(n, nullptr);
    valueLabels_.assign(n, nullptr);
    subtitles_.assign(n, nullptr);
    toggles_.assign(n, Toggle{});
    segControls_.assign(n, Segmented{});
    steppers_.assign(n, Stepper{});
    styledRow_ = -1;

    const RowStyles& st = rowStyles();
    const int colW = (UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - kGap) / 2;
    const int cy = (kRowH - UI_CONTROL_HEIGHT) / 2;
    int col = 0;
    int y = UI_PAGE_PAD;

    for (size_t i = 0; i < n; ++i) {
        const Setting& s = settings_[i];

        if (s.kind == SettingKind::Section) {
            // Always starts a fresh row, even mid-grid, so it truly spans
            // both columns rather than overlapping whichever card is beside
            // it.
            if (col != 0) {
                y += kRowH + kGap;
                col = 0;
            }
            capsLabelCreate(list_, s.label.c_str(), UI_PAGE_PAD + 4, y + 6);
            y += kSectionAdvance;
            continue;
        }

        const int x = UI_PAGE_PAD + col * (colW + kGap);
        lv_obj_t* card = cardCreate(list_, x, y, colW, kRowH);
        rows_[i] = card;

        if (s.kind == SettingKind::Unimplemented) {
            lv_obj_add_style(card, &st.dim_card, LV_PART_MAIN);
        }

        const RowControlKind ck = controlKindFor(s);
        const std::string& desc = effectiveDesc(s);

        // Info/chip/"COMING SOON" controls are built and measured before the
        // title: their width is whatever their own text needs, not a fixed
        // guess, so a short value ("Host", "Connected") leaves the title
        // most of the card instead of always yielding a quarter of it to a
        // control that used the width of the widest thing that could ever
        // be there. Toggle/Segmented/Stepper stay fixed-width real touch
        // controls, built after the title like before.
        int controlW = 0;
        lv_obj_t* infoLabel = nullptr;
        if (ck == RowControlKind::InfoChip || ck == RowControlKind::ComingSoon) {
            infoLabel = lv_label_create(card);
            lv_obj_remove_style_all(infoLabel);
            lv_obj_add_style(infoLabel, &uiStyles().chip, LV_PART_MAIN);
            if (ck == RowControlKind::ComingSoon)
                lv_obj_add_style(infoLabel, &st.dim_chip, LV_PART_MAIN);
            lv_label_set_text(infoLabel,
                              ck == RowControlKind::ComingSoon ? "COMING SOON" : s.text.c_str());
            lv_obj_set_width(infoLabel, LV_SIZE_CONTENT);
            lv_obj_align(infoLabel, LV_ALIGN_RIGHT_MID, -kControlPad, 0);
            controlW = labelContentWidth(infoLabel);
            valueLabels_[i] = infoLabel;
        } else if (ck == RowControlKind::InfoText) {
            infoLabel = lv_label_create(card);
            lv_obj_remove_style_all(infoLabel);
            lv_obj_add_style(infoLabel, &st.info_text, LV_PART_MAIN);
            lv_label_set_text(infoLabel, s.text.c_str());
            lv_obj_set_width(infoLabel, LV_SIZE_CONTENT);
            lv_obj_align(infoLabel, LV_ALIGN_RIGHT_MID, -kControlPad, 0);
            controlW = std::min(labelContentWidth(infoLabel), kInfoTextMaxW);
            // The title reserves controlW, so the actual value must obey the
            // same bound. Otherwise a long status grows left over the title.
            lv_obj_set_style_max_width(infoLabel, kInfoTextMaxW, LV_PART_MAIN);
            lv_obj_set_height(infoLabel, lv_font_get_line_height(UI_FONT_MONO_SMALL));
            lv_label_set_long_mode(infoLabel, LV_LABEL_LONG_DOT);
            if (s.onActivate) {
                // A small accent "button": the plain-text style already set
                // stays, but the row now answers a tap.
                lv_obj_set_style_text_color(infoLabel, UI_COLOR_ACCENT, LV_PART_MAIN);
                lv_obj_add_flag(infoLabel, LV_OBJ_FLAG_CLICKABLE);
                auto* action = new std::function<void()>(s.onActivate);
                lv_obj_add_event_cb(
                    infoLabel,
                    [](lv_event_t* e) {
                        auto* fn = static_cast<std::function<void()>*>(lv_event_get_user_data(e));
                        if (fn && *fn) {
                            (*fn)();
                        }
                    },
                    LV_EVENT_CLICKED,
                    action);
                lv_obj_add_event_cb(
                    infoLabel,
                    [](lv_event_t* e) {
                        delete static_cast<std::function<void()>*>(lv_event_get_user_data(e));
                    },
                    LV_EVENT_DELETE,
                    action);
            }
            valueLabels_[i] = infoLabel;
        } else {
            controlW = controlWidthFor(ck, s, colW);
        }

        const int textW = std::max(kMinTitleW, colW - 2 * kControlPad - controlW - kTitleGap);
        const int titleH = lv_font_get_line_height(UI_FONT_TITLE);
        const int subH = lv_font_get_line_height(UI_FONT_SMALL);

        lv_obj_t* title = lv_label_create(card);
        lv_obj_remove_style_all(title);
        lv_obj_add_style(title, &st.title, LV_PART_MAIN);
        if (s.kind == SettingKind::Unimplemented)
            lv_obj_add_style(title, &st.dim_title, LV_PART_MAIN);
        lv_obj_set_width(title, textW);
        // A fixed single-line height, not just LV_LABEL_LONG_DOT on its own:
        // DOT truncates against the object's actual size, and a label left
        // to auto-size its height (the LVGL default) simply grows to fit
        // both wrapped lines instead of truncating - which is what let
        // "USB active mode" overprint its own subtitle.
        lv_obj_set_height(title, titleH);
        lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
        lv_label_set_text(title, s.label.c_str());
        lv_obj_align(title, LV_ALIGN_LEFT_MID, kControlPad, desc.empty() ? 0 : -15);

        if (!desc.empty()) {
            lv_obj_t* sub = lv_label_create(card);
            lv_obj_remove_style_all(sub);
            lv_obj_add_style(sub, &st.subtitle, LV_PART_MAIN);
            if (s.kind == SettingKind::Unimplemented)
                lv_obj_add_style(sub, &st.dim_text, LV_PART_MAIN);
            lv_obj_set_width(sub, textW);
            lv_obj_set_height(sub, subH);
            lv_label_set_long_mode(sub, LV_LABEL_LONG_DOT);
            lv_label_set_text(sub, desc.c_str());
            lv_obj_align(sub, LV_ALIGN_LEFT_MID, kControlPad, 16);
            subtitles_[i] = sub;
        }

        const int cx = colW - kControlPad - controlW;
        switch (ck) {
            case RowControlKind::Toggle: {
                toggles_[i] = toggleCreate(card, cx, (kRowH - UI_TOGGLE_HEIGHT) / 2);
                const int idx = static_cast<int>(i);
                toggleSetOnChange(toggles_[i], [this, idx](bool on) {
                    selectedSetting_ = idx;
                    updateSetting(idx, on ? 1 : 0);
                    refreshSelection();
                });
                toggleSet(toggles_[i], s.value != 0);
                break;
            }
            case RowControlKind::Segmented: {
                const int count = s.maxValue - s.minValue + 1;
                std::vector<std::string> labelStrs;
                std::vector<const char*> labelPtrs;
                labelStrs.reserve(static_cast<size_t>(count));
                for (int v = 0; v < count; ++v) {
                    labelStrs.push_back(s.format(s.minValue + v));
                }
                for (auto& ls: labelStrs) {
                    labelPtrs.push_back(ls.c_str());
                }
                segControls_[i] = segmentedCreate(card,
                                                  cx,
                                                  cy,
                                                  controlW,
                                                  UI_CONTROL_HEIGHT,
                                                  labelPtrs.data(),
                                                  static_cast<uint8_t>(count));
                const int idx = static_cast<int>(i);
                const int minV = s.minValue;
                segmentedSetOnSelect(segControls_[i], [this, idx, minV](int seg) {
                    selectedSetting_ = idx;
                    updateSetting(idx, minV + seg);
                    refreshSelection();
                });
                segmentedSetChecked(segControls_[i], s.value - s.minValue);
                break;
            }
            case RowControlKind::Stepper: {
                steppers_[i] = stepperCreate(card, cx, cy, controlW, UI_CONTROL_HEIGHT);
                const int idx = static_cast<int>(i);
                stepperSetOnStep(steppers_[i], [this, idx](int dir) {
                    selectedSetting_ = idx;
                    adjustValue(dir);
                    refreshSelection();
                });
                char valueText[64];
                formatValue(s, valueText, sizeof(valueText));
                stepperSetValue(steppers_[i], valueText);
                break;
            }
            case RowControlKind::InfoChip:
            case RowControlKind::ComingSoon:
            case RowControlKind::InfoText:
            case RowControlKind::None:
                break;  // already built and measured above
        }

        col = (col + 1) % 2;
        if (col == 0) {
            y += kRowH + kGap;
        }
    }

    refreshSelection();
    LV_UNLOCK();
}

void UISettingsPage::refreshSelection() {
    // Edit/Done and touches on the selected control do not change focus.
    // Preserve both its checked state and any user-driven scroll position.
    // onExit/rebuildList reset styledRow_, so re-entry still applies focus.
    if (rows_.empty() || styledRow_ == selectedSetting_) {
        return;
    }
    LV_LOCK();
    // Only the outgoing and incoming cards are touched: cardSetFocus() is a
    // single state flip that no-ops when already correct, so restyling every
    // card on every encoder detent would invalidate the whole grid for a
    // two-card change.
    if (styledRow_ >= 0 && styledRow_ < static_cast<int>(rows_.size()) && rows_[styledRow_]) {
        cardSetFocus(rows_[styledRow_], false);
    }
    styledRow_ = -1;

    if (selectedSetting_ >= 0 && selectedSetting_ < static_cast<int>(rows_.size()) &&
        rows_[selectedSetting_]) {
        lv_obj_t* card = rows_[selectedSetting_];
        cardSetFocus(card, true);
        styledRow_ = selectedSetting_;
        // Keep the selection on screen: these grids scroll now, and an
        // encoder that walks off the bottom into nothing is the bug the old
        // fixed-height list had.
        lv_obj_scroll_to_view(card, LV_ANIM_OFF);
    }
    LV_UNLOCK();
}

void UISettingsPage::moveSelection(int delta) {
    if (settings_.empty() || !hasEditableRow())
        return;

    const int n = static_cast<int>(settings_.size());
    int idx = selectedSetting_ < 0 ? (delta > 0 ? -1 : 0) : selectedSetting_;
    // Skip Info/Unimplemented/Section rows: the encoder should never come to
    // rest on something it cannot change. hasEditableRow() guarantees
    // termination.
    for (int step = 0; step < n; ++step) {
        idx = (idx + delta + n) % n;
        if (settings_[static_cast<size_t>(idx)].editable()) {
            break;
        }
    }
    selectedSetting_ = idx;
    editingValue_ = false;
    refreshSelection();

    ESP_LOGD(TAG,
             "Selection moved to %d: %s",
             selectedSetting_,
             settings_[static_cast<size_t>(selectedSetting_)].label.c_str());
}

void UISettingsPage::adjustValue(int delta) {
    if (selectedSetting_ < 0 || selectedSetting_ >= (int)settings_.size())
        return;

    auto& setting = settings_[selectedSetting_];
    if (!setting.editable())
        return;

    int newValue = setting.value + delta;

    if (newValue < setting.minValue)
        newValue = setting.minValue;
    if (newValue > setting.maxValue)
        newValue = setting.maxValue;

    if (newValue != setting.value) {
        updateSetting(selectedSetting_, newValue);
    }
}

void UISettingsPage::toggleEditMode() {
    if (selectedSetting_ < 0 || selectedSetting_ >= (int)settings_.size() ||
        !settings_[static_cast<size_t>(selectedSetting_)].editable()) {
        return;
    }
    editingValue_ = !editingValue_;
    refreshSelection();
    UINavigator::instance().refreshSoftkeys();

    ESP_LOGD(TAG,
             "Edit mode %s for setting: %s",
             editingValue_ ? "enabled" : "disabled",
             settings_[static_cast<size_t>(selectedSetting_)].label.c_str());
}

void UISettingsPage::updateSetting(int settingIndex, int newValue) {
    if (settingIndex < 0 || settingIndex >= (int)settings_.size())
        return;

    auto& setting = settings_[static_cast<size_t>(settingIndex)];
    setting.value = newValue;

    const size_t idx = static_cast<size_t>(settingIndex);
    LV_LOCK();
    char valueText[64];
    formatValue(setting, valueText, sizeof(valueText));
    // The setter draws the confirmed value - exactly what the encoder path
    // already did, so a control press and an encoder edit cannot draw
    // differently for the same commit.
    if (idx < toggles_.size() && toggles_[idx].sw) {
        toggleSet(toggles_[idx], newValue != 0);
    } else if (idx < segControls_.size() && segControls_[idx].matrix) {
        segmentedSetChecked(segControls_[idx], newValue - setting.minValue);
    } else if (idx < steppers_.size() && steppers_[idx].box) {
        stepperSetValue(steppers_[idx], valueText);
    } else if (idx < valueLabels_.size() && valueLabels_[idx]) {
        labelSet(valueLabels_[idx], valueText);
    }
    LV_UNLOCK();

    if (setting.onChange) {
        setting.onChange(newValue);
    }

    ESP_LOGI(TAG, "Setting '%s' changed to %d", setting.label.c_str(), newValue);
}

void UISettingsPage::updateSubtitle(const std::string& label) {
    for (size_t i = 0; i < settings_.size(); ++i) {
        if (settings_[i].label != label) {
            continue;
        }
        if (i < subtitles_.size() && subtitles_[i]) {
            labelSet(subtitles_[i], effectiveDesc(settings_[i]).c_str());
        }
        return;
    }
}

}  // namespace wavex_ui
