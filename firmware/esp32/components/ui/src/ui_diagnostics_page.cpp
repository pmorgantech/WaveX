#include "ui/panel/panel_led_service.h"
// WaveX UI Diagnostics Page Implementation
#include <esp_log.h>
#include <esp_lvgl_port.h>
#include <string.h>

#include "components/ui_controls.h"
#include "config/hardware_config.h"
#include "config/link_config.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "inter_mcu.h"
#include "ui/input_dispatcher.h"
#include "ui/panel_key.h"
#include "ui/tca8418_keypad.h"
#include "ui/ui_api.h"
#include "ui/ui_diagnostics_page.h"
#include "ui/ui_navigator.h"
#include "ui/ui_palette.h"
#include "ui/ui_tab_group.h"
#include "ui_styles.h"
#include "ui_theme.h"

#include <memory>

static const char* TAG = "UI_DIAGNOSTICS_PAGE";

namespace wavex_ui {

UIDiagnosticsPage::UIDiagnosticsPage()
    : cpu_usage_percent(0.0f),
      cpu_usage_core0(0.0f),
      cpu_usage_core1(0.0f),
      cpu_measurement_count(0),
      last_total_runtime(0),
      last_idle_runtime_core0(0),
      last_idle_runtime_core1(0),
      last_check_time_ms(0),
      diagnostics_timer_handle(nullptr),
      lvgl_update_timer(nullptr),
      tabview(nullptr),
      active_tab(TAB_ESP32),
      frozen(false),
      link_alive_(false),
      midi_note(nullptr),
      msg_table(nullptr),
      sample_table(nullptr),
      sample_req_ms(0),
      frames_ref_ms(0),
      frames_ref_pkts(0),
      frames_per_s(0),
      ui_update_pending(false) {
    resetUiState();
    memset(cpu_usage_history, 0, sizeof(cpu_usage_history));
}

// Everything that points at an LVGL object, in one place. onEnter() rebuilds
// the whole page from a cleaned parent, so every one of these is dangling by
// then; forgetting one is how a refresh writes through a freed pointer.
void UIDiagnosticsPage::resetUiState() {
    memset(tab_body, 0, sizeof(tab_body));
    memset(tab_built, 0, sizeof(tab_built));
    memset(esp32_cards, 0, sizeof(esp32_cards));
    memset(daisy_cards, 0, sizeof(daisy_cards));
    memset(link_cards, 0, sizeof(link_cards));
    memset(audio_cards, 0, sizeof(audio_cards));
    memset(storage_cards, 0, sizeof(storage_cards));
    memset(midi_cards, 0, sizeof(midi_cards));
    memset(panel_cards, 0, sizeof(panel_cards));
    tabview = nullptr;
    page_strip_ = Segmented{};
    midi_note = nullptr;
    msg_table = nullptr;
    sample_table = nullptr;
}

UIDiagnosticsPage::~UIDiagnosticsPage() {
    // Cleanup is done in onExit()
}

const char* UIDiagnosticsPage::name() const {
    return "Diagnostics";
}

namespace {

// Design palette (WaveX Wireframes v2) now lives in ui/ui_palette.h so tab
// groups and cards on other pages match by construction rather than by copy.
using namespace wavex_ui::palette;

// 4 x 2 metric grid, computed to fill the whole 1280x637 content area - the
// tab bar lives in the header (buildTabs() below), so there is no in-content
// bar to leave room for. UI_PAGE_PAD (12) insets every edge; kGridGap (10) is
// the brief's explicit grid gap, distinct from UI_GUTTER (8), which other
// pages' grids use. The /4 and /2 divisions do not land on a whole pixel, so
// a couple of pixels go unused at the grid's right/bottom edge rather than
// growing one column or row unevenly - the same tradeoff ui_notes_page.cpp
// and ui_allocation_page.cpp make with UI_MARGIN_X/UI_GUTTER. This replaces
// the legacy fixed 305x226 card / 273x14 gauge constants.
constexpr int kGridGap = 10;
constexpr int kCardW = (UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD - 3 * kGridGap) / 4;  // 306
// The numbered page strip under the grid is the touch route to the seven pages.
constexpr int kStripH = 40;
constexpr int kGridH = UI_CONTENT_HEIGHT - kStripH - kGridGap;
constexpr int kCardH = (kGridH - 2 * UI_PAGE_PAD - kGridGap) / 2;
constexpr int kColX[4] = {
    UI_PAGE_PAD,
    UI_PAGE_PAD + (kCardW + kGridGap),
    UI_PAGE_PAD + 2 * (kCardW + kGridGap),
    UI_PAGE_PAD + 3 * (kCardW + kGridGap),
};
constexpr int kRowY[2] = {UI_PAGE_PAD, UI_PAGE_PAD + (kCardH + kGridGap)};

// A table panel spanning two grid columns (Daisy's resident-sample list,
// Link's per-message counts) - the same 622 px the fixed grid used to give
// it, but derived from the computed card width so it keeps lining up with
// the grid beside it.
constexpr int kTableW = 2 * kCardW + kGridGap;
constexpr int kTableFullH = 2 * kCardH + kGridGap;  // spans both grid rows

// Card interior. kCardPad matches the mock's card padding. The value sits in
// UI_FONT_MONO_HERO, taller than the legacy card's mono-large value, so the
// sub line moves down to clear it; the gauge bar is pinned to the bottom and
// the sparkline fills the band above it.
constexpr int kCardPad = 16;
constexpr int kTitleY = 14;
constexpr int kValueY = 64;
constexpr int kSubY = 140;
constexpr int kBarH = 10;  // brief: 10 px gauge, radius 5
constexpr int kBarRadius = 5;
constexpr int kBarBottomMargin = 16;
constexpr int kBarY = kCardH - kBarBottomMargin - kBarH;  // 275
constexpr int kSparkY = 174;
constexpr int kSparkGap = 10;                         // above the gauge bar
constexpr int kSparkH = kBarY - kSparkGap - kSparkY;  // 91
constexpr int kGaugeW = kCardW - 2 * kCardPad;        // replaces the old fixed 273

lv_obj_t* mkLabel(
    lv_obj_t* parent, int x, int y, const char* txt, const lv_font_t* font, uint32_t colour) {
    lv_obj_t* l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(colour), 0);
    lv_obj_set_pos(l, x, y);
    return l;
}

// Page-local extensions to the shared uiStyles() set: this file draws the
// card itself from uiStyles().card (radius UI_RADIUS_PANEL) and the value
// from uiStyles().value_mono via wavex_ui::cardCreate()/direct
// lv_obj_add_style(), but still owns a few roles no other page needs - the
// source tag, the dim unit/context-line pair, the warning-state deltas and
// the gauge/sparkline geometry. One lv_style_t per role, added by reference,
// so a tab building up to eight cards (~56 across all seven tabs) costs
// lv_obj_add_style() calls rather than property stores. Same reasoning, and
// the same lv_obj_remove_style_all() step to drop the theme defaults first,
// as ui_play_page.cpp makeKey().
//
// Statics: initialised once, never reset, which is what an lv_style_t
// referenced by live objects requires. Built and read only on the UI task, so
// the one-time init needs no locking.
lv_style_t s_tag;         // source tag, top-right: mono micro, dimmer
lv_style_t s_dim_small;   // unit and context line: UI_FONT_SMALL, dim
lv_style_t s_card_warn;   // delta at LV_STATE_USER_1: border turns UI_COLOR_WARN
lv_style_t s_value_warn;  // delta at LV_STATE_USER_1: text turns UI_COLOR_WARN
lv_style_t s_bar_track;
lv_style_t s_bar_ind;
lv_style_t s_bar_ind_warn;  // delta at LV_STATE_USER_1: fill turns UI_COLOR_WARN
lv_style_t s_spark;         // transparent background, no border/padding
bool s_styles_ready = false;

void initCardStyles() {
    if (s_styles_ready) {
        return;
    }
    lv_style_init(&s_tag);
    lv_style_set_text_font(&s_tag, UI_FONT_MONO_MICRO);
    lv_style_set_text_color(&s_tag, UI_COLOR_DIMMER);

    lv_style_init(&s_dim_small);
    lv_style_set_text_font(&s_dim_small, UI_FONT_SMALL);
    lv_style_set_text_color(&s_dim_small, UI_COLOR_DIM);

    // Delta styles: only the property that changes on warning, layered over
    // the base card/value styles - the same pattern as uiStyles().card_focus
    // over uiStyles().card. A single LV_STATE_USER_1 flip (setCardWarn())
    // applies all three at once.
    lv_style_init(&s_card_warn);
    lv_style_set_border_color(&s_card_warn, UI_COLOR_WARN);

    lv_style_init(&s_value_warn);
    lv_style_set_text_color(&s_value_warn, UI_COLOR_WARN);

    lv_style_init(&s_bar_track);
    lv_style_set_bg_opa(&s_bar_track, LV_OPA_COVER);
    lv_style_set_bg_color(&s_bar_track, UI_COLOR_LINE);
    lv_style_set_radius(&s_bar_track, kBarRadius);

    lv_style_init(&s_bar_ind);
    lv_style_set_bg_opa(&s_bar_ind, LV_OPA_COVER);
    lv_style_set_bg_color(&s_bar_ind, UI_COLOR_OK);
    lv_style_set_radius(&s_bar_ind, kBarRadius);

    lv_style_init(&s_bar_ind_warn);
    lv_style_set_bg_color(&s_bar_ind_warn, UI_COLOR_WARN);

    lv_style_init(&s_spark);
    lv_style_set_bg_opa(&s_spark, LV_OPA_TRANSP);
    lv_style_set_border_width(&s_spark, 0);
    lv_style_set_pad_all(&s_spark, 0);
    lv_style_set_radius(&s_spark, 0);

    s_styles_ready = true;
}

}  // namespace

void UIDiagnosticsPage::onEnter(lv_obj_t* parent) {
    ESP_LOGI(TAG, "Diagnostics page entering");

    lv_obj_clean(parent);
    frozen = false;
    resetUiState();
    // Windowed measurements start fresh: a reference point left over from the
    // last visit would produce one absurd first reading spanning the gap.
    sample_req_ms = 0;
    frames_ref_ms = 0;
    frames_ref_pkts = 0;
    frames_per_s = 0;
    // The navigator reads headerStatus() itself on entry, so the header pill
    // starts correct; this only seeds the change-detector applyUiUpdates()
    // uses so a link that has not moved since entry does not immediately
    // trigger a spurious refreshContext().
    link_alive_ = inter_mcu_backend_link_alive();

    buildTabs(parent);
    startDiagnosticsMonitoring();
    // Subscribe only while this page is open. 2 Hz is ~188 B/s against a
    // 200 KB/s link; closed, the backend sends nothing at all.
    inter_mcu_send_diag_subscribe(true, 2);
}

void UIDiagnosticsPage::buildTabs(lv_obj_t* parent) {
    // Chrome comes from ui_tab_group so every tabbed page in the UI matches by
    // construction. This page was where the styling was written; it now
    // consumes the shared helper rather than owning a private copy of it.
    // No bar of its own: the System mode's header strip carries the mode's tabs, so these
    // seven pages are chosen with the Page < / Page > softkeys or the encoder, and the
    // header context line names the one showing. The card grid gets the whole content area.
    tabview = tabGroupCreate(parent, TabBar::Hidden);
    lv_obj_set_height(tabview, kGridH);
    page_strip_ = pageStripCreate(parent,
                                  UI_PAGE_PAD,
                                  kGridH + kGridGap / 2,
                                  UI_CONTENT_WIDTH - 2 * UI_PAGE_PAD,
                                  kStripH,
                                  static_cast<uint8_t>(TAB_COUNT));
    segmentedSetOnSelect(page_strip_, [this](int index) {
        if (index >= 0)
            setActiveTab(static_cast<uint8_t>(index));
    });

    // Order is the one docs/ui-information-architecture.md §1 pins: the two
    // machines first, then the four subsystem views.
    static const char* kTitles[TAB_COUNT] = {
        "ESP32", "Daisy", "Audio", "Link", "Storage", "MIDI", "Panel"};
    for (uint8_t i = 0; i < TAB_COUNT; i++) {
        tab_body[i] = tabGroupAddTab(tabview, kTitles[i]);
    }

    // Tab CONTENT is built on first show, not here.
    //
    // Six tabs of eight cards is ~250 LVGL objects, and page entry is this
    // page's entire cost (docs/roadmap.md: 30-47 ms, the worst in the UI)
    // because every object is laid out and drawn in the frame the user is
    // waiting on. Five of the six tabs are, at that moment, invisible. Building
    // one tab instead of six is a straight ~6x cut to that frame, and the
    // deferred cost is paid only for tabs somebody actually opens - the common
    // case being that they open Diagnostics to look at exactly one.
    //
    // Built tabs are kept, not torn down on switch away: the sparklines hold
    // 30 s of history that a rebuild would discard, and re-entering a tab must
    // not cost what entering the page costs. Worst case (visit all six) is what
    // page entry cost before; best case is a sixth of it.
    //
    // The tab bar needs the tab objects themselves to exist for its labels, so
    // those are created up front - six empty containers, which is free.

    // The tab bar switches pages by itself. Without this, touching a tab
    // changed the view but left active_tab where it was, so the refresh timer
    // kept updating a tab nobody was looking at and the visible one stayed
    // blank - which is exactly how Audio, Link and Storage read as broken.
    lv_obj_add_event_cb(tabview, &UIDiagnosticsPage::onTabChanged, LV_EVENT_VALUE_CHANGED, this);
    ensureTabBuilt(active_tab);
    tabGroupSetActive(tabview, active_tab, false);
    segmentedSetChecked(page_strip_, active_tab);
    refreshContextLine();
}

void UIDiagnosticsPage::refreshContextLine() {
    static const char* kTitles[TAB_COUNT] = {
        "ESP32", "Daisy", "Audio", "Link", "Storage", "MIDI", "Panel"};
    std::snprintf(context_line_,
                  sizeof(context_line_),
                  "%s %u/%u - turn an encoder or tap the strip",
                  kTitles[active_tab < TAB_COUNT ? active_tab : 0],
                  static_cast<unsigned>(active_tab) + 1u,
                  static_cast<unsigned>(TAB_COUNT));
    UINavigator::instance().refreshContext();
}

void UIDiagnosticsPage::ensureTabBuilt(uint8_t tab) {
    if (tab >= TAB_COUNT || tab_built[tab] || !tab_body[tab]) {
        return;
    }
    // Set first: the build functions are pure LVGL construction, but marking
    // afterwards would let a re-entrant tab event build the same tab twice.
    tab_built[tab] = true;
    switch (tab) {
        case TAB_ESP32:
            buildEsp32Tab(tab_body[tab]);
            break;
        case TAB_DAISY:
            buildDaisyTab(tab_body[tab]);
            break;
        case TAB_AUDIO:
            buildAudioTab(tab_body[tab]);
            break;
        case TAB_LINK:
            buildLinkTab(tab_body[tab]);
            break;
        case TAB_STORAGE:
            buildStorageTab(tab_body[tab]);
            break;
        case TAB_MIDI:
            buildMidiTab(tab_body[tab]);
            break;
        case TAB_PANEL:
            buildPanelTab(tab_body[tab]);
            break;
        default:
            break;
    }
}

void UIDiagnosticsPage::onTabChanged(lv_event_t* e) {
    auto* self = static_cast<UIDiagnosticsPage*>(lv_event_get_user_data(e));
    if (!self || !self->tabview) {
        return;
    }
    self->setActiveTab(static_cast<uint8_t>(lv_tabview_get_tab_active(self->tabview)));
}

void UIDiagnosticsPage::setActiveTab(uint8_t tab) {
    if (tab >= TAB_COUNT) {
        return;
    }
    if (tab != TAB_PANEL)
        PanelLedTestOff();
    active_tab = tab;
    // First visit to this tab pays for its content here rather than at page
    // entry. This runs on the UI task, from a touch event or a softkey.
    ensureTabBuilt(tab);
    // Already reacting to the change here, so no event.
    tabGroupSetActive(tabview, tab, false);
    segmentedSetChecked(page_strip_, tab);
    refreshContextLine();
    // Refresh now rather than waiting for the next timer tick: otherwise a
    // freshly-opened tab shows whatever it was built with for up to a second,
    // which reads as "this tab has no data".
    ui_update_pending = true;
    applyUiUpdates();
    UINavigator::instance().refreshSoftkeys();
}

UIDiagnosticsPage::Card UIDiagnosticsPage::makeCard(lv_obj_t* parent,
                                                    int x,
                                                    int y,
                                                    int w,
                                                    const char* title,
                                                    const char* tag,
                                                    bool gauge,
                                                    int warn_pct) {
    Card c = {};
    c.warn_pct = warn_pct;
    c.warn_drawn = false;

    initCardStyles();

    // uiStyles().card already carries UI_RADIUS_PANEL, UI_COLOR_CARD and the
    // UI_COLOR_LINE hairline border; card_focus (LV_STATE_CHECKED) rides
    // along unused, same as any other cardCreate() caller that has no focus
    // concept. The warning-state border is a second delta, at LV_STATE_USER_1.
    lv_obj_t* card = cardCreate(parent, x, y, w, kCardH);
    lv_obj_add_style(card, &s_card_warn, LV_STATE_USER_1);

    capsLabelCreate(card, title, kCardPad, kTitleY);
    if (tag) {
        // Which tab's telemetry this card belongs to ("esp32", "daisy",
        // "audio", ...) - always the same dim mono tag, per the mock; the
        // source-owner colour coding (wire/new) the legacy card used is gone.
        lv_obj_t* l = lv_label_create(card);
        lv_obj_remove_style_all(l);
        lv_obj_add_style(l, &s_tag, LV_PART_MAIN);
        lv_label_set_text(l, tag);
        lv_obj_align(l, LV_ALIGN_TOP_RIGHT, -kCardPad, kTitleY);
    }

    c.value = lv_label_create(card);
    lv_obj_remove_style_all(c.value);
    lv_obj_add_style(c.value, &uiStyles().value_mono, LV_PART_MAIN);
    lv_obj_add_style(c.value, &s_value_warn, LV_STATE_USER_1);
    lv_label_set_text(c.value, "-");
    lv_obj_set_pos(c.value, kCardPad, kValueY);

    c.unit = lv_label_create(card);
    lv_obj_remove_style_all(c.unit);
    lv_obj_add_style(c.unit, &s_dim_small, LV_PART_MAIN);
    lv_label_set_text(c.unit, "");
    lv_obj_align_to(c.unit, c.value, LV_ALIGN_OUT_RIGHT_BOTTOM, 10, -6);

    c.sub = lv_label_create(card);
    lv_obj_remove_style_all(c.sub);
    lv_obj_add_style(c.sub, &s_dim_small, LV_PART_MAIN);
    lv_label_set_text(c.sub, "");
    lv_obj_set_pos(c.sub, kCardPad, kSubY);
    lv_obj_set_width(c.sub, w - 2 * kCardPad);
    lv_label_set_long_mode(c.sub, LV_LABEL_LONG_WRAP);

    if (gauge) {
        c.bar = lv_bar_create(card);
        lv_obj_remove_style_all(c.bar);
        lv_obj_add_style(c.bar, &s_bar_track, LV_PART_MAIN);
        lv_obj_add_style(c.bar, &s_bar_ind, LV_PART_INDICATOR);
        lv_obj_add_style(c.bar,
                         &s_bar_ind_warn,
                         LV_PART_INDICATOR | static_cast<lv_style_selector_t>(LV_STATE_USER_1));
        lv_obj_set_size(c.bar, kGaugeW, kBarH);
        lv_obj_set_pos(c.bar, kCardPad, kBarY);
        lv_bar_set_range(c.bar, 0, 100);
        lv_bar_set_value(c.bar, 0, LV_ANIM_OFF);
    }
    return c;
}

// Sparkline: an lv_chart line series across the card's mid band. Cheap, and
// per docs/ui-diagnostics-spec.md a trend beats a number - it turns "CPU is
// 40%" into "CPU has been climbing for half a minute". Restyled transparent
// (it sits directly on the card, not its own dark panel) with the line in
// the one accent colour rather than a colour borrowed from the old per-tag
// scheme.
void UIDiagnosticsPage::addSpark(Card& c, lv_color_t colour) {
    if (!c.value) {
        return;
    }
    lv_obj_t* card = lv_obj_get_parent(c.value);
    c.spark = lv_chart_create(card);
    lv_obj_add_style(c.spark, &s_spark, LV_PART_MAIN);
    lv_obj_set_size(c.spark, kGaugeW, kSparkH);
    lv_obj_set_pos(c.spark, kCardPad, kSparkY);
    lv_chart_set_type(c.spark, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(c.spark, kSparkPoints);
    lv_chart_set_range(c.spark, LV_CHART_AXIS_PRIMARY_Y, 0, 100);
    lv_chart_set_div_line_count(c.spark, 0, 0);
    lv_chart_set_update_mode(c.spark, LV_CHART_UPDATE_MODE_SHIFT);
    lv_obj_set_style_size(c.spark, 0, 0, LV_PART_INDICATOR);  // line only, no dots
    lv_obj_set_style_line_width(c.spark, 2, LV_PART_ITEMS);
    c.series = lv_chart_add_series(c.spark, colour, LV_CHART_AXIS_PRIMARY_Y);
    // Start flat at zero rather than at LV_CHART_POINT_NONE, so the trace
    // reads as "no load yet" instead of leaving a blank panel that looks
    // like the tile is broken.
    for (uint16_t i = 0; i < kSparkPoints; i++) {
        lv_chart_set_next_value(c.spark, c.series, 0);
    }
}

void UIDiagnosticsPage::pushSpark(Card& c, int value) {
    if (!c.spark || !c.series) {
        return;
    }
    if (value < 0)
        value = 0;
    if (value > 100)
        value = 100;
    lv_chart_set_next_value(c.spark, c.series, static_cast<int32_t>(value));
}

namespace {
// LVGL objects own the last rendered values. Diagnostics samples keep their
// existing cadence and authority; unchanged presentation needs no redraw.
bool setLabel(lv_obj_t* label, const char* text) {
    if (strcmp(lv_label_get_text(label), text) == 0) {
        return false;
    }
    lv_label_set_text(label, text);
    return true;
}

void setTableCell(lv_obj_t* table, uint32_t row, uint32_t col, const char* text) {
    // Callers size the complete table first, including its empty-state row.
    if (strcmp(lv_table_get_cell_value(table, row, col), text) != 0) {
        lv_table_set_cell_value(table, row, col, text);
    }
}

void setObjState(lv_obj_t* obj, lv_state_t state, bool on) {
    if (!obj || lv_obj_has_state(obj, state) == on) {
        return;
    }
    if (on) {
        lv_obj_add_state(obj, state);
    } else {
        lv_obj_remove_state(obj, state);
    }
}
}  // namespace

void UIDiagnosticsPage::setCard(
    Card& c, const char* value, const char* unit, const char* sub, int pct) {
    if (!c.value)
        return;
    const bool value_changed = setLabel(c.value, value);
    const bool unit_changed = setLabel(c.unit, unit ? unit : "");
    if (value_changed || unit_changed) {
        lv_obj_align_to(c.unit, c.value, LV_ALIGN_OUT_RIGHT_BOTTOM, 10, -6);
    }
    setLabel(c.sub, sub ? sub : "");
    if (c.bar) {
        if (pct < 0)
            pct = 0;
        if (pct > 100)
            pct = 100;
        lv_bar_set_value(c.bar, pct, LV_ANIM_OFF);
        // A card whose warning condition is not "pct >= warn_pct" (Audio's
        // inverted RING LOW WATER gauge) overrides this with its own
        // setCardWarn() call right after; here it always evaluates false
        // because that card's warn_pct is 0.
        setCardWarn(c, c.warn_pct > 0 && pct >= c.warn_pct);
    }
}

// Card border, value colour and gauge fill together mark a value that has
// crossed its threshold - UI_COLOR_WARN on all three, UI_COLOR_LINE/
// UI_COLOR_FG/UI_COLOR_OK otherwise - written only on the state actually
// changing, via one LV_STATE_USER_1 flip per object rather than per-property
// colour compares.
void UIDiagnosticsPage::setCardWarn(Card& c, bool warn) {
    if (!c.value || c.warn_drawn == warn) {
        return;
    }
    c.warn_drawn = warn;
    setObjState(lv_obj_get_parent(c.value), LV_STATE_USER_1, warn);
    setObjState(c.value, LV_STATE_USER_1, warn);
    setObjState(c.bar, LV_STATE_USER_1, warn);
}

void UIDiagnosticsPage::buildEsp32Tab(lv_obj_t* tab) {
    // Every figure here is ESP32-local, so this tab is fully live today.
    struct Def {
        const char* title;
        bool gauge;
        int warn;
    };
    // The two cores are separate tiles now. They used to share one, with a
    // single sparkline of whichever was busier - which is exactly the shape
    // that hides an imbalance, and an imbalance between an audio/link core and
    // a UI core is a thing worth seeing. The slot this used to cost the Daisy
    // is no longer contended: the Daisy has its own tab.
    static const Def defs[8] = {
        {"CPU0", true, 85},
        {"CPU1", true, 85},
        {"HEAP INTERNAL", true, 85},
        {"PSRAM", true, 85},
        {"LVGL POOL", true, 85},
        {"TASKS", false, 0},
        {"UPTIME", false, 0},
        {"MIN FREE HEAP", false, 0},
    };
    for (int i = 0; i < 8; i++) {
        esp32_cards[i] = makeCard(tab,
                                  kColX[i % 4],
                                  kRowY[i / 4],
                                  kCardW,
                                  defs[i].title,
                                  "esp32",
                                  defs[i].gauge,
                                  defs[i].warn);
    }
    addSpark(esp32_cards[0], UI_COLOR_ACCENT);
    addSpark(esp32_cards[1], UI_COLOR_ACCENT);
}

void UIDiagnosticsPage::buildDaisyTab(lv_obj_t* tab) {
    struct Def {
        const char* title;
        bool gauge;
        int warn;
    };
    // Top row: the backend's CPU and the sample-RAM pool breakdown that the
    // standalone Sample Memory page used to render as a block of text.
    // Bottom row: system heap and uptime, then the resident-sample list.
    //
    // DAISY HEAP is the backend's newlib heap, which is a different allocator
    // from the SDRAM sample pools next to it and fails in a different way -
    // that is why it gets a card rather than being folded into them.
    static const Def defs[6] = {
        {"DAISY CPU", true, 85},
        {"SMALL POOL", true, 85},
        {"LARGE POOL", true, 85},
        {"LARGEST BLOCK", false, 0},
        {"DAISY HEAP", true, 85},
        {"DAISY UPTIME", false, 0},
    };
    for (int i = 0; i < 6; i++) {
        daisy_cards[i] = makeCard(tab,
                                  kColX[i % 4],
                                  kRowY[i / 4],
                                  kCardW,
                                  defs[i].title,
                                  "daisy",
                                  defs[i].gauge,
                                  defs[i].warn);
    }
    // Daisy CPU is the figure that predicts an underrun, so it earns a trend
    // of its own. It comes free from HeartbeatMessage - no protocol change.
    addSpark(daisy_cards[0], UI_COLOR_ACCENT);

    // Resident samples, from SampleMemStatusMessage. This is the substance of
    // the former Sample Memory page: a table rather than the block of
    // snprintf'd text it used, because eight rows of six fields is a table.
    lv_obj_t* panel = cardCreate(tab, kColX[2], kRowY[1], kTableW, kCardH);
    capsLabelCreate(panel, "RESIDENT SAMPLES", kCardPad, 10);

    sample_table = lv_table_create(panel);
    lv_obj_set_size(sample_table, kTableW - 2, kCardH - 42);
    lv_obj_set_pos(sample_table, 0, 40);
    lv_table_set_column_count(sample_table, 5);
    lv_table_set_column_width(sample_table, 0, 60);   // ID
    lv_table_set_column_width(sample_table, 1, 90);   // pool
    lv_table_set_column_width(sample_table, 2, 110);  // allocated
    lv_table_set_column_width(sample_table, 3, 110);  // loaded
    lv_table_set_column_width(sample_table, 4, 240);  // format / placement
    lv_obj_set_style_bg_color(sample_table, UI_COLOR_CARD, LV_PART_ITEMS);
    lv_obj_set_style_text_color(sample_table, UI_COLOR_FG, LV_PART_ITEMS);
    lv_obj_set_style_text_font(sample_table, UI_FONT_MONO_SMALL, LV_PART_ITEMS);
    lv_obj_set_style_border_color(sample_table, UI_COLOR_LINE, LV_PART_ITEMS);
    lv_obj_set_style_border_width(sample_table, 1, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(sample_table, UI_COLOR_CARD, LV_PART_MAIN);
    lv_obj_set_style_border_width(sample_table, 0, LV_PART_MAIN);
}

void UIDiagnosticsPage::buildLinkTab(lv_obj_t* tab) {
    static const char* titles[4] = {"LINK", "FRAMES/s", "PACKETS", "ERRORS"};
    // Every figure on this tab is now the frontend's own view of the link.
    // Daisy CPU moved to the Daisy tab; this card kept its "FRAMES/s" title
    // but went on rendering that CPU figure, so the tab showed a percentage
    // under a per-second heading. It now shows what it says: the packet rate
    // derived from the frontend's own counter, which needs neither
    // MSG_DIAG_PUSH nor WAVEX_DAISY_UART_PERF_DEBUG.
    //
    // No sparkline here: pushSpark clamps to 0..100 and the packet rate runs
    // well past that during an envelope fetch, so the trace would flatline at
    // the top and claim the link had stopped varying.
    static const bool gauge[4] = {false, false, false, false};
    for (int i = 0; i < 4; i++) {
        link_cards[i] =
            makeCard(tab, kColX[i % 2], kRowY[i / 2], kCardW, titles[i], "link", gauge[i], 0);
    }

    // Per-message-type counts. wavex_packet_stats_t already tracks these, so
    // the table needs no new plumbing at all.
    lv_obj_t* panel = cardCreate(tab, kColX[2], kRowY[0], kTableW, kTableFullH);

    msg_table = lv_table_create(panel);
    lv_obj_set_size(msg_table, kTableW - 2, kTableFullH - 2);
    lv_obj_set_pos(msg_table, 0, 0);
    lv_table_set_column_count(msg_table, 2);
    lv_table_set_column_width(msg_table, 0, 430);
    lv_table_set_column_width(msg_table, 1, 180);
    lv_obj_set_style_bg_color(msg_table, UI_COLOR_CARD, LV_PART_ITEMS);
    lv_obj_set_style_text_color(msg_table, UI_COLOR_FG, LV_PART_ITEMS);
    lv_obj_set_style_text_font(msg_table, UI_FONT_MONO_SMALL, LV_PART_ITEMS);
    lv_obj_set_style_border_color(msg_table, UI_COLOR_LINE, LV_PART_ITEMS);
    lv_obj_set_style_border_width(msg_table, 1, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(msg_table, UI_COLOR_CARD, LV_PART_MAIN);
    lv_obj_set_style_border_width(msg_table, 0, LV_PART_MAIN);
}

void UIDiagnosticsPage::buildAudioTab(lv_obj_t* tab) {
    struct Def {
        const char* title;
        bool gauge;
        int warn;
    };
    // Callback rate first: it is the most valuable single number on the page.
    // It separates "the engine stopped" from "the ring starved" - an ambiguity
    // that cost hours, because an underrun is only detectable INSIDE the
    // callback. If the callback stops, the ring stays full and the log stays
    // clean, so silence looks identical to health everywhere else.
    static const Def defs[8] = {
        {"CALLBACK RATE", false, 0},
        {"RING LOW WATER", true, 0},  // low is bad; coloured explicitly below
        {"UNDERRUNS", false, 0},
        {"ENGINE CPU", true, 60},
        {"PRE-BUFFER", true, 0},  // a full pre-buffer is the healthy state
        {"CURRENT WAV", false, 0},
        {"RING PUSHES", false, 0},
        {"DISCARDED", false, 0},
    };
    for (int i = 0; i < 8; i++) {
        audio_cards[i] = makeCard(tab,
                                  kColX[i % 4],
                                  kRowY[i / 4],
                                  kCardW,
                                  defs[i].title,
                                  "audio",
                                  defs[i].gauge,
                                  defs[i].warn);
    }
}

void UIDiagnosticsPage::buildStorageTab(lv_obj_t* tab) {
    struct Def {
        const char* title;
        bool gauge;
        int warn;
    };
    static const Def defs[8] = {
        {"CARD", false, 0},
        {"THROUGHPUT", false, 0},
        {"READ LATENCY", false, 0},
        {"ERRORS", false, 0},
        {"LAST RESULT", false, 0},
        {"SAMPLE RAM", true, 85},
        {"LARGEST BLOCK", false, 0},
        {"SAMPLES", false, 0},
    };
    for (int i = 0; i < 8; i++) {
        storage_cards[i] = makeCard(tab,
                                    kColX[i % 4],
                                    kRowY[i / 4],
                                    kCardW,
                                    defs[i].title,
                                    "storage",
                                    defs[i].gauge,
                                    defs[i].warn);
    }
}

void UIDiagnosticsPage::buildMidiTab(lv_obj_t* tab) {
    static const char* titles[4] = {"SYNC STATE", "TEMPO", "NOTES", "CONTROL CHANGE"};
    for (int i = 0; i < 4; i++) {
        midi_cards[i] = makeCard(tab, kColX[i], kRowY[0], kCardW, titles[i], "midi", false, 0);
    }
    // The backend reports received channel-addressed events and its sequencer clock.
    midi_note =
        mkLabel(tab,
                kColX[0],
                kRowY[1] + 20,
                "Notes and CCs count MIDI events received by the backend in each interval.\n"
                "Play pads and generated sequencer/arp notes are excluded.\n"
                "Configure Track MIDI input in Project.",
                UI_FONT_SMALL,
                kColDimmer);
}

void UIDiagnosticsPage::buildPanelTab(lv_obj_t* tab) {
    // What the panel's matrix and encoders are reporting, raw and decoded:
    // press a key and read off its keycode, row and column, and which
    // PanelKey (if any) the WAVEX_KEYCODE_* map gives it. This is how the map
    // and the matrix geometry get verified on the bench (panel-controls.md
    // §4.6), so it works for an unmapped key too.
    static const char* titles[8] = {"LAST KEYCODE",
                                    "LAST KEY",
                                    "KEY PRESSES",
                                    "UNMAPPED",
                                    "NAV ENCODER A",
                                    "NAV ENCODER B",
                                    "DROPPED EVENTS",
                                    "PANEL LEDS"};
    for (int i = 0; i < 8; i++) {
        panel_cards[i] =
            makeCard(tab, kColX[i % 4], kRowY[i / 4], kCardW, titles[i], "panel", false, 0);
    }
}

void UIDiagnosticsPage::showTabOffline(Card* cards, int n, const char* why) {
    for (int i = 0; i < n; i++) {
        setCard(cards[i], "-", "", why, -1);
    }
}

void UIDiagnosticsPage::onExit() {
    PanelLedTestOff();
    ESP_LOGI(TAG, "Diagnostics page exiting");

    inter_mcu_send_diag_subscribe(false, 2);
    stopDiagnosticsMonitoring();

    ui_update_pending = false;
}

void UIDiagnosticsPage::onInput(const InputEvent& evt) {
    // Read-only, so both encoders walk the seven pages; a push freezes or resumes the values.
    switch (evt.type) {
        case InputType::EncoderRight:
        case InputType::EncoderUp:
            setActiveTab(static_cast<uint8_t>((active_tab + 1) % TAB_COUNT));
            break;
        case InputType::EncoderLeft:
        case InputType::EncoderDown:
            setActiveTab(static_cast<uint8_t>((active_tab + TAB_COUNT - 1) % TAB_COUNT));
            break;
        default:
            if (evt.isPush())
                toggleFrozen();
            break;
    }
}

void UIDiagnosticsPage::toggleFrozen() {
    frozen = !frozen;
    UINavigator::instance().refreshSoftkeys();
}

// The pages are chosen with the encoders or the numbered strip under the cards (the header
// strip belongs to the System mode's tabs). Freeze / Live is the view key, slot 0.
std::array<Softkey, NUM_SOFTKEYS> UIDiagnosticsPage::getSoftkeys() {
    std::array<Softkey, NUM_SOFTKEYS> keys{};
    // Freeze: values often change faster than they can be read.
    keys[0] = {frozen ? "Live" : "Freeze", [this]() { toggleFrozen(); }};
    if (active_tab == TAB_PANEL) {
        keys[4] = {"LED walk", [] { PanelLedWalk(); }};
        keys[5] = {"LED all/off", [] { PanelLedAll(); }};
    }
    return keys;
}

HeaderStatus UIDiagnosticsPage::headerStatus() const {
    return inter_mcu_backend_link_alive() ? HeaderStatus{"LINK OK", HeaderTone::Ok}
                                          : HeaderStatus{"LINK DOWN", HeaderTone::Err};
}

void UIDiagnosticsPage::startDiagnosticsMonitoring() {
    const esp_timer_create_args_t diag_timer_args = {
        .callback = &UIDiagnosticsPage::diagnosticsUpdateCallback,
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "diagnostics_timer",
        .skip_unhandled_events = false};

    esp_err_t timer_ret = esp_timer_create(&diag_timer_args, &diagnostics_timer_handle);
    if (timer_ret == ESP_OK) {
        esp_timer_start_periodic(diagnostics_timer_handle, 500000);  // 500ms
        ESP_LOGI(TAG, "Diagnostics timer started");
    } else {
        ESP_LOGE(TAG, "Failed to create diagnostics timer: %s", esp_err_to_name(timer_ret));
    }

    lvgl_update_timer = lv_timer_create(lvglUpdateTimerCallback, 50, this);  // Check every 50ms
    if (!lvgl_update_timer) {
        ESP_LOGE(TAG, "Failed to create LVGL update timer");
    }
}

void UIDiagnosticsPage::stopDiagnosticsMonitoring() {
    if (lvgl_update_timer) {
        lv_timer_del(lvgl_update_timer);
        lvgl_update_timer = nullptr;
    }

    if (diagnostics_timer_handle) {
        esp_timer_stop(diagnostics_timer_handle);
        esp_timer_delete(diagnostics_timer_handle);
        diagnostics_timer_handle = nullptr;
    }

    ESP_LOGI(TAG, "Diagnostics monitoring stopped");
}

void UIDiagnosticsPage::updateCpuUsage() {
    // One implementation, reading real idle-task runtime. There used to be a
    // second, selectable by WAVEX_CPU_USAGE_METHOD, which *invented* a figure
    // from the number of runnable tasks and how much heap was free. It was
    // unreachable at the configured value, but a diagnostics page that can be
    // switched into reporting a plausible-looking fabricated number is worse
    // than one that reports nothing: the whole purpose of the page is to be
    // believed.
    updateCpuUsageFreertosStats();
}

// Upper bound for uxTaskGetSystemState(). Comfortably above the ~15 tasks this
// firmware runs; tasks beyond it are simply not sampled, which skews the total
// rather than corrupting anything.
static constexpr UBaseType_t kMaxTrackedTasks = 32;

void UIDiagnosticsPage::updateCpuUsageFreertosStats() {
    uint32_t current_time_ms = (uint32_t)(esp_timer_get_time() / 1000);

    if (last_check_time_ms == 0) {
        last_total_runtime = 0;
        last_idle_runtime_core0 = 0;
        last_idle_runtime_core1 = 0;
        last_check_time_ms = current_time_ms;
        return;
    }

    uint32_t time_diff = current_time_ms - last_check_time_ms;
    if (time_diff >= 2000) {  // Update every 2 seconds (reduce frequency to avoid watchdog timeout)
        // uxTaskGetSystemState() rather than vTaskGetRunTimeStats(): the
        // latter formats every task into a 2 KB heap buffer that this function
        // then strtok-parsed straight back into numbers. Asking for the numbers
        // directly drops the allocation, the formatting and the reparse - which
        // matters because this runs in the shared esp_timer task, the same one
        // that delivers LVGL's tick, so whatever it spends here delays frames.
        //
        // pcTaskName here is the real task name. The old path had to strip
        // trailing spaces because vTaskGetRunTimeStats pads names to a fixed
        // width; do not reintroduce that trimming, it would corrupt any name
        // that legitimately ends in a space.
        static TaskStatus_t task_status[kMaxTrackedTasks];
        uint32_t sampled_total = 0;
        const UBaseType_t task_count =
            uxTaskGetSystemState(task_status, kMaxTrackedTasks, &sampled_total);

        uint32_t idle_runtime_core0 = 0;
        uint32_t idle_runtime_core1 = 0;
        uint32_t total_system_runtime = 0;
        for (UBaseType_t i = 0; i < task_count; i++) {
            const uint32_t runtime = static_cast<uint32_t>(task_status[i].ulRunTimeCounter);
            total_system_runtime += runtime;
            const char* task_name = task_status[i].pcTaskName;
            if (strcmp(task_name, "IDLE0") == 0) {
                idle_runtime_core0 = runtime;
            } else if (strcmp(task_name, "IDLE1") == 0) {
                idle_runtime_core1 = runtime;
            }
        }

        if (total_system_runtime > last_total_runtime && last_total_runtime > 0) {
            uint32_t idle_diff_core0 = idle_runtime_core0 - last_idle_runtime_core0;
            uint32_t idle_diff_core1 = idle_runtime_core1 - last_idle_runtime_core1;
            uint32_t total_diff = total_system_runtime - last_total_runtime;

            if (total_diff > 0) {
                // total_diff accumulates BOTH cores, so a single core's share
                // of wall-clock time is half of it. Dividing one core's idle
                // by the two-core total (as this did) halves every idle
                // fraction, pinning a fully idle system at 50%.
                const float per_core_diff = (float)total_diff / 2.0f;
                float core0_usage = 100.0f - ((float)idle_diff_core0 / per_core_diff * 100.0f);
                float core1_usage = 100.0f - ((float)idle_diff_core1 / per_core_diff * 100.0f);

                cpu_usage_percent = (core0_usage + core1_usage) / 2.0f;

                cpu_usage_history[cpu_measurement_count % 10] = cpu_usage_percent;
                cpu_measurement_count++;

                float sum = 0.0f;
                int count = std::min(10, (int)cpu_measurement_count);
                for (int i = 0; i < count; i++) {
                    sum += cpu_usage_history[i];
                }
                cpu_usage_percent = sum / static_cast<float>(count);

                cpu_usage_core0 = core0_usage;
                cpu_usage_core1 = core1_usage;

                cpu_usage_percent = std::max(0.0f, std::min(100.0f, cpu_usage_percent));
                cpu_usage_core0 = std::max(0.0f, std::min(100.0f, cpu_usage_core0));
                cpu_usage_core1 = std::max(0.0f, std::min(100.0f, cpu_usage_core1));

                if (cpu_measurement_count % 30 == 0) {
                    ESP_LOGI(TAG,
                             "FreeRTOS CPU Usage: Total=%.1f%% Core0=%.1f%% Core1=%.1f%%",
                             cpu_usage_percent,
                             cpu_usage_core0,
                             cpu_usage_core1);
                }
            }
        }

        last_total_runtime = total_system_runtime;
        last_idle_runtime_core0 = idle_runtime_core0;
        last_idle_runtime_core1 = idle_runtime_core1;

        last_check_time_ms = current_time_ms;
    }
}

// Timer context: sample the CPU counters (which must be read at a steady
// cadence to be meaningful) and flag the UI. Every other figure is read
// straight from its source in the per-tab refresh, on the UI task.
void UIDiagnosticsPage::collectDiagnosticsData() {
    updateCpuUsage();
    ui_update_pending = true;
    wavex_ui_mark_content_changed();
}

void UIDiagnosticsPage::applyUiUpdates() {
    if (!ui_update_pending) {
        return;
    }
    ui_update_pending = false;

    // Kept outside the Freeze gate below: LINK DOWN is safety-relevant and
    // cheap to check, and Freeze exists to hold the per-tab card values still,
    // not to let the header pill go on claiming a link that just dropped.
    const bool alive = inter_mcu_backend_link_alive();
    if (alive != link_alive_) {
        link_alive_ = alive;
        UINavigator::instance().refreshContext();
    }

    if (frozen) {
        return;  // hold the last values so a transient can be read
    }

    switch (active_tab) {
        case TAB_ESP32:
            refreshEsp32Tab();
            break;
        case TAB_DAISY:
            refreshDaisyTab();
            break;
        case TAB_LINK:
            refreshLinkTab();
            break;
        case TAB_AUDIO:
            refreshAudioTab();
            break;
        case TAB_STORAGE:
            refreshStorageTab();
            break;
        case TAB_MIDI:
            refreshMidiTab();
            break;
        case TAB_PANEL:
            refreshPanelTab();
            break;
        default:
            break;
    }
}

namespace {
// Names for DiagPushMessage::sd_speed_index. The Daisy sends the index and
// keeps the table, so adding a speed there needs no protocol change - but the
// two lists must stay in step, hence the explicit unknown fallback.
const char* SdSpeedName(uint8_t index) {
    static const char* kNames[] = {
        "SLOW 400kHz", "MEDIUM 12.5MHz", "STANDARD 25MHz", "FAST 50MHz", "VERY FAST 100MHz"};
    return index < (sizeof(kNames) / sizeof(kNames[0])) ? kNames[index] : "unknown";
}

const char* SyncStateName(uint8_t state) {
    switch (state) {
        case 0:
            return "INTERNAL";
        case 1:
            return "ACQUIRING";
        case 2:
            return "LOCKED";
        case 3:
            return "FREEWHEEL";
        default:
            return "?";
    }
}

// FatFS FRESULT names, for the ones a streaming read can actually produce.
const char* FatFsName(uint8_t fr) {
    switch (fr) {
        case 0:
            return "FR_OK";
        case 1:
            return "FR_DISK_ERR";
        case 2:
            return "FR_INT_ERR";
        case 3:
            return "FR_NOT_READY";
        case 4:
            return "FR_NO_FILE";
        case 9:
            return "FR_INVALID_OBJECT";
        case 13:
            return "FR_NO_FILESYSTEM";
        default:
            return "FRESULT";
    }
}
}  // namespace

// Telemetry older than this is not shown. At the 2 Hz subscription rate three
// missed pushes means the backend or the link is in trouble, and a frozen
// figure presented as current is exactly how a dead link reads as a healthy
// one - the failure mode this page exists to catch.
static constexpr uint32_t kDiagMaxAgeMs = 1500;

void UIDiagnosticsPage::refreshAudioTab() {
    if (!audio_cards[0].value || !lv_obj_is_valid(audio_cards[0].value)) {
        return;
    }
    WaveX::Protocol::DiagPushMessage d;
    if (!inter_mcu_get_diag_push(&d, kDiagMaxAgeMs)) {
        showTabOffline(audio_cards, 8, "no telemetry from backend");
        return;
    }
    char v[48], u[32], sub[80];

    snprintf(v, sizeof(v), "%u.%u", d.callback_hz_x10 / 10, d.callback_hz_x10 % 10);
    // Below ~990 Hz the engine is missing blocks; that is a stopped or
    // starved callback, not jitter.
    const bool cb_bad = d.callback_hz_x10 < 9900;
    setCard(audio_cards[0], v, "Hz", cb_bad ? "BELOW NOMINAL 1000 Hz" : "nominal 1000 Hz", -1);

    snprintf(v, sizeof(v), "%u", d.ring_low_water);
    snprintf(u, sizeof(u), "/ 2048");
    const int ring_pct = (d.ring_low_water * 100) / 2048;
    // Inverted on purpose: on this gauge LOW is the problem, so the warning
    // threshold is expressed against the empty end.
    snprintf(sub, sizeof(sub), "%s", ring_pct < 20 ? "STARVING" : "lowest this interval");
    setCard(audio_cards[1], v, u, sub, ring_pct);
    // setCard()'s own pct>=warn_pct decision does not apply here (warn_pct is
    // 0, since 0 is a healthy reading on this inverted gauge), so the border/
    // value/fill warning state is set explicitly against the real threshold.
    setCardWarn(audio_cards[1], ring_pct < 20);

    snprintf(v, sizeof(v), "%u", d.underruns);
    snprintf(sub, sizeof(sub), "episodes in %lu ms", (unsigned long)d.interval_ms);
    setCard(audio_cards[2], v, "", sub, -1);

    snprintf(v, sizeof(v), "%u.%u", d.engine_cpu_x10 / 10, d.engine_cpu_x10 % 10);
    snprintf(sub, sizeof(sub), "max %u.%u%%", d.engine_cpu_max_x10 / 10, d.engine_cpu_max_x10 % 10);
    setCard(audio_cards[3], v, "%", sub, d.engine_cpu_x10 / 10);

    snprintf(v, sizeof(v), "%u", d.prebuffer_filled);
    setCard(audio_cards[4], v, "/ 1024", "full is healthy", (d.prebuffer_filled * 100) / 1024);

    if (d.wav_sample_rate) {
        snprintf(v, sizeof(v), "%lu", (unsigned long)(d.wav_sample_rate / 1000));
        snprintf(sub,
                 sizeof(sub),
                 "%u-bit %s%s",
                 d.wav_bits,
                 d.wav_channels == 2 ? "stereo" : "mono",
                 d.resampling ? " - RESAMPLING" : "");
        setCard(audio_cards[5], v, "kHz", sub, -1);
    } else {
        setCard(audio_cards[5], "-", "", d.playing ? "playing, no format yet" : "not playing", -1);
    }

    snprintf(v, sizeof(v), "%lu", (unsigned long)d.ring_pushes);
    setCard(audio_cards[6], v, "", "this interval", -1);

    // Its own card because skip-without-consume is invisible in every other
    // figure: the ring simply stops filling, and both playback stalls began
    // exactly this way.
    snprintf(v, sizeof(v), "%lu", (unsigned long)d.ring_discards);
    setCard(audio_cards[7],
            v,
            "",
            d.ring_discards ? "SKIPPED WITHOUT CONSUMING" : "passes skipped",
            -1);
}

void UIDiagnosticsPage::refreshStorageTab() {
    if (!storage_cards[0].value || !lv_obj_is_valid(storage_cards[0].value)) {
        return;
    }
    WaveX::Protocol::DiagPushMessage d;
    if (!inter_mcu_get_diag_push(&d, kDiagMaxAgeMs)) {
        showTabOffline(storage_cards, 8, "no telemetry from backend");
        return;
    }
    char v[48], sub[80];

    setCard(storage_cards[0],
            d.sd_mounted ? "MOUNTED" : "ABSENT",
            "",
            d.sd_mounted ? SdSpeedName(d.sd_speed_index) : "no card",
            -1);

    if (d.interval_ms) {
        const uint32_t kbps =
            (uint32_t)(((uint64_t)d.sd_bytes * 1000ull) / d.interval_ms / 1024ull);
        snprintf(v, sizeof(v), "%lu", (unsigned long)kbps);
        snprintf(sub, sizeof(sub), "%u reads this interval", d.sd_reads);
        setCard(storage_cards[1], v, "KB/s", sub, -1);
    }

    snprintf(v, sizeof(v), "%u.%u", d.sd_lat_avg_us / 1000, (d.sd_lat_avg_us % 1000) / 100);
    // Max belongs on the face of the card, not in a detail row: latency
    // creeping before any error appears is the marginal-timing tell.
    snprintf(
        sub, sizeof(sub), "max %u.%u ms", d.sd_lat_max_us / 1000, (d.sd_lat_max_us % 1000) / 100);
    setCard(storage_cards[2], v, "ms avg", sub, -1);

    snprintf(v, sizeof(v), "%u", d.sd_errors);
    snprintf(sub, sizeof(sub), "%u recoveries", d.sd_recoveries);
    setCard(storage_cards[3], v, "", sub, -1);

    // FRESULT and HAL error together: FR_DISK_ERR alone says only "the read
    // failed", where SDMMC_ERROR_DATA_CRC_FAIL with the card in TRANSFER
    // state says "card healthy, wiring marginal" - a different action.
    snprintf(sub, sizeof(sub), "HAL 0x%08lx", (unsigned long)d.sd_hal_err);
    setCard(storage_cards[4], FatFsName(d.sd_last_fatfs), "", sub, -1);

    const uint32_t ram_free_kb = d.sample_ram_free / 1024;
    snprintf(v, sizeof(v), "%lu", (unsigned long)(ram_free_kb / 1024));
    snprintf(sub, sizeof(sub), "%lu KB free", (unsigned long)ram_free_kb);
    setCard(storage_cards[5], v, "MB free", sub, -1);

    snprintf(v, sizeof(v), "%lu", (unsigned long)(d.sample_ram_largest / 1024));
    setCard(storage_cards[6], v, "KB", "largest contiguous block", -1);

    snprintf(v, sizeof(v), "%u", d.sample_count);
    snprintf(sub, sizeof(sub), "%u failed allocs", d.sample_failed_allocs);
    setCard(storage_cards[7], v, "loaded", sub, -1);
}

void UIDiagnosticsPage::refreshMidiTab() {
    if (!midi_cards[0].value || !lv_obj_is_valid(midi_cards[0].value)) {
        return;
    }
    WaveX::Protocol::DiagPushMessage d;
    if (!inter_mcu_get_diag_push(&d, kDiagMaxAgeMs)) {
        showTabOffline(midi_cards, 4, "no telemetry from backend");
        return;
    }
    char v[48], sub[64];

    setCard(midi_cards[0],
            SyncStateName(d.sync_state),
            "",
            d.transport_playing ? "transport playing" : "transport stopped",
            -1);

    snprintf(v, sizeof(v), "%u.%02u", d.measured_bpm_x100 / 100, d.measured_bpm_x100 % 100);
    snprintf(sub, sizeof(sub), "%u clock ticks", d.midi_clock_ticks);
    setCard(midi_cards[1], v, "BPM", sub, -1);

    snprintf(v, sizeof(v), "%u", d.midi_notes);
    setCard(midi_cards[2], v, "", "note on/off received this interval", -1);

    snprintf(v, sizeof(v), "%u", d.midi_ccs);
    setCard(midi_cards[3], v, "", "CCs received this interval", -1);
}

void UIDiagnosticsPage::refreshPanelTab() {
    if (!panel_cards[0].value || !lv_obj_is_valid(panel_cards[0].value)) {
        return;
    }
    char v[48], sub[64];

    tca8418_keypad_stats_t k = {};
    tca8418_keypad_last(&k);
    if (k.keycode == 0) {
        setCard(panel_cards[0], "-", "", "no key pressed yet", -1);
    } else {
        const PanelKey mapped = panelKeyFromKeycode(k.keycode);
        snprintf(v, sizeof(v), "%u", k.keycode);
        snprintf(sub,
                 sizeof(sub),
                 "row %u col %u  %s  %s",
                 (k.keycode - 1) / 10,
                 (k.keycode - 1) % 10,
                 mapped == PanelKey::None ? "unmapped" : panelKeyName(mapped),
                 k.pressed ? "PRESS" : "RELEASE");
        setCard(panel_cards[0], v, "", sub, -1);
    }

    // Logical: what the dispatcher last acted on, from any source (matrix,
    // touch bar, console KEY). Differs from the card above when the last key
    // came from the console or was unmapped.
    auto& disp = InputDispatcher::instance();
    const PanelKey last = disp.lastKey();
    setCard(
        panel_cards[1], last == PanelKey::None ? "-" : panelKeyName(last), "", "as dispatched", -1);

    snprintf(v, sizeof(v), "%u", static_cast<unsigned>(disp.keyPresses()));
    snprintf(sub, sizeof(sub), "%u from the matrix", static_cast<unsigned>(k.events));
    setCard(panel_cards[2], v, "", sub, -1);

    snprintf(v, sizeof(v), "%u", static_cast<unsigned>(k.unmapped));
    setCard(panel_cards[3], v, "", "matrix keycodes with no PanelKey", -1);

    static const uint8_t kUnits[2] = {WAVEX_ENCODER_PCNT_UNIT, WAVEX_PCNT1_UNIT};
    for (int i = 0; i < 2; i++) {
        int count = 0;
        if (uiContext().readEncoder && uiContext().readEncoder(kUnits[i], &count) == ESP_OK) {
            snprintf(v, sizeof(v), "%d", count);
            snprintf(sub, sizeof(sub), "accumulated count, PCNT unit %u", kUnits[i]);
            setCard(panel_cards[4 + i], v, "", sub, -1);
        } else {
            setCard(panel_cards[4 + i], "-", "", "PCNT unit not running", -1);
        }
    }

    snprintf(v, sizeof(v), "%u", static_cast<unsigned>(disp.droppedEvents()));
    snprintf(sub,
             sizeof(sub),
             "%s  I2C %lu  FIFO %lu",
             k.interrupt ? "INT" : "POLL",
             static_cast<unsigned long>(k.errors),
             static_cast<unsigned long>(k.overflows));
    setCard(panel_cards[6], v, "", sub, -1);
    const auto leds = uiContext().readPanel ? uiContext().readPanel() : PanelStatus{};
    const int test = PanelLedTestChannel();
    std::snprintf(v,
                  sizeof(v),
                  "%s",
                  !leds.ready     ? "Unavailable"
                  : !leds.applied ? "Pending"
                  : leds.blanked  ? "Blank"
                                  : "Active");
    std::snprintf(sub,
                  sizeof(sub),
                  "%s test %d errors %lu",
                  leds.backend,
                  test,
                  static_cast<unsigned long>(leds.errors));
    setCard(panel_cards[7], v, "", sub, -1);
}

void UIDiagnosticsPage::refreshEsp32Tab() {
    if (!esp32_cards[0].value || !lv_obj_is_valid(esp32_cards[0].value)) {
        return;
    }
    char v[48], u[32], sub[64];

    // One tile per core, each with its own trend. The old shared tile showed
    // only the busier core's trace, which is precisely the case where the two
    // differ and the difference matters.
    // No sub line naming what runs on each core: task affinity is set in
    // several places and this page must not assert something it does not read.
    snprintf(v, sizeof(v), "%.1f", cpu_usage_core0);
    setCard(esp32_cards[0], v, "%", "", (int)cpu_usage_core0);
    pushSpark(esp32_cards[0], (int)cpu_usage_core0);

    snprintf(v, sizeof(v), "%.1f", cpu_usage_core1);
    setCard(esp32_cards[1], v, "%", "", (int)cpu_usage_core1);
    pushSpark(esp32_cards[1], (int)cpu_usage_core1);

    const size_t heap_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const size_t heap_total = heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
    snprintf(v, sizeof(v), "%u", (unsigned)(heap_free / 1024));
    snprintf(sub, sizeof(sub), "of %u KB", (unsigned)(heap_total / 1024));
    setCard(esp32_cards[2],
            v,
            "KB free",
            sub,
            heap_total ? (int)(100 - (heap_free * 100) / heap_total) : 0);

    const size_t ps_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    const size_t ps_total = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    snprintf(v, sizeof(v), "%.1f", ps_free / (1024.0 * 1024.0));
    snprintf(sub, sizeof(sub), "of %u MB", (unsigned)(ps_total / (1024 * 1024)));
    setCard(
        esp32_cards[3], v, "MB free", sub, ps_total ? (int)(100 - (ps_free * 100) / ps_total) : 0);

    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    snprintf(v, sizeof(v), "%u", (unsigned)((mon.total_size - mon.free_size) / 1024));
    snprintf(u, sizeof(u), "/ %u KB", (unsigned)(mon.total_size / 1024));
    snprintf(sub, sizeof(sub), "fragmentation %u%%", (unsigned)mon.frag_pct);
    setCard(esp32_cards[4], v, u, sub, (int)mon.used_pct);

    // The LVGL task's stack headroom rides on the TASKS card, because an
    // overflow there is a panic, not a slow page - it is what "Stack protection
    // fault in task taskLVGL" was, and the only reason its stack size is now a
    // deliberate 16 KB rather than the port's 7 KB default. High-water mark is
    // the LOW-WATER remaining, so smaller is worse.
    const UBaseType_t lvgl_free = uxTaskGetStackHighWaterMark(nullptr);
    snprintf(v, sizeof(v), "%u", (unsigned)uxTaskGetNumberOfTasks());
    snprintf(sub, sizeof(sub), "LVGL stack free %u B", (unsigned)lvgl_free);
    setCard(esp32_cards[5], v, "running", sub, -1);

    const uint32_t up_s = (uint32_t)(esp_timer_get_time() / 1000000);
    snprintf(v,
             sizeof(v),
             "%luh %02lum",
             (unsigned long)(up_s / 3600),
             (unsigned long)((up_s % 3600) / 60));
    setCard(esp32_cards[6], v, "", "", -1);

    snprintf(v, sizeof(v), "%u", (unsigned)(esp_get_minimum_free_heap_size() / 1024));
    setCard(esp32_cards[7], v, "KB", "lowest since boot", -1);
}

void UIDiagnosticsPage::refreshDaisyTab() {
    if (!daisy_cards[0].value || !lv_obj_is_valid(daisy_cards[0].value)) {
        return;
    }
    char v[48], u[32], sub[80];

    // --- engine CPU and uptime, from the heartbeat (no subscription needed) ---
    wavex_backend_heartbeat_t hb;
    inter_mcu_get_backend_heartbeat_detailed(&hb);
    if (hb.valid) {
        snprintf(v, sizeof(v), "%.1f", hb.cpu_avg_percent);
        snprintf(
            sub, sizeof(sub), "min %.1f%%  max %.1f%%", hb.cpu_min_percent, hb.cpu_max_percent);
        setCard(daisy_cards[0], v, "%", sub, (int)hb.cpu_avg_percent);
        pushSpark(daisy_cards[0], (int)hb.cpu_avg_percent);
    } else {
        setCard(daisy_cards[0], "-", "%", "no heartbeat from backend", 0);
    }

    // Uptime rides on the heartbeat, not on the diagnostics subscription -
    // HeartbeatMessage::uptime_ms has carried it since the link existed, and
    // stage 8 found it there rather than adding a second copy to
    // MSG_DIAG_PUSH. Two cadences reporting one number is two things to
    // disagree.
    //
    // hb.valid gates it for the same reason the placeholder used to say "not
    // on the wire yet": a zero here does not read as "unknown", it reads as a
    // crash loop.
    if (hb.valid) {
        const uint32_t secs = hb.uptime_ms / 1000u;
        snprintf(v,
                 sizeof(v),
                 "%lu:%02lu:%02lu",
                 (unsigned long)(secs / 3600u),
                 (unsigned long)((secs / 60u) % 60u),
                 (unsigned long)(secs % 60u));
        // The heartbeat is the only proof the backend is alive at all, so its
        // own age belongs on the face of the card next to the uptime it
        // carries: a frozen uptime with a stale beat is a hung backend, and a
        // frozen uptime with a fresh beat is impossible.
        const uint32_t beat_now_ms = (uint32_t)(esp_timer_get_time() / 1000);
        snprintf(sub, sizeof(sub), "beat %lu ms ago", (unsigned long)(beat_now_ms - hb.last_rx_ms));
        setCard(daisy_cards[5], v, "", sub, -1);
    } else {
        setCard(daisy_cards[5], "-", "", "no heartbeat from backend", -1);
    }

    // --- system heap, from the diagnostics push ---
    //
    // A different allocator from the sample pools below: newlib's heap in
    // SRAM, where the pools are the SDRAM sample RAM. heap_total == 0 means
    // the backend does not report it - either no push has landed or it is
    // running firmware from before this field existed, since the payload
    // region is zero-padded and an older 94-byte push parses with these two
    // reading zero. A live backend cannot have a zero-byte heap region.
    WaveX::Protocol::DiagPushMessage dp;
    if (inter_mcu_get_diag_push(&dp, kDiagMaxAgeMs) && dp.heap_total != 0) {
        // Used on the face, free in the sub-line and the total in the unit -
        // the same reading order as the two pool cards beside it, so a glance
        // along the row compares like with like.
        const uint32_t used = dp.heap_total - dp.heap_free;
        snprintf(v, sizeof(v), "%lu", (unsigned long)(used / 1024));
        snprintf(u, sizeof(u), "/ %lu KB", (unsigned long)(dp.heap_total / 1024));
        snprintf(sub, sizeof(sub), "%lu KB free", (unsigned long)(dp.heap_free / 1024));
        setCard(daisy_cards[4], v, u, sub, (int)((uint64_t)used * 100 / dp.heap_total));
    } else {
        setCard(daisy_cards[4], "-", "", "no telemetry from backend", 0);
    }

    // --- sample memory ---
    //
    // SampleMemStatus is request/response, not part of the diagnostics
    // subscription, so this tab has to ask for it. The request is issued from
    // here, which runs only while this tab is the active one, rather than from
    // a timer of its own: a per-tab timer is exactly the thing §7 of
    // docs/ui-information-architecture.md warns about, because it outlives the
    // tab that started it. Rate-limited to 1 Hz; the refresh itself runs at
    // 2 Hz behind the sampling timer.
    //
    // inter_mcu_request_sample_mem_status() only enqueues a UART frame, so it
    // does not block the UI task. The reply is stored by the RX task and read
    // back here - store and flag, draw from the timer.
    const uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
    if (sample_req_ms == 0 || (now_ms - sample_req_ms) >= 1000) {
        sample_req_ms = now_ms;
        inter_mcu_request_sample_mem_status();
    }

    wavex_sample_mem_status_t mem;
    inter_mcu_get_sample_mem_status(&mem);
    // A live backend always reports non-zero pool totals, so both being zero
    // means no reply has landed yet rather than "the pools are empty".
    const bool mem_valid = (mem.small_total_bytes != 0 || mem.large_total_bytes != 0);

    if (!mem_valid) {
        for (int i = 1; i <= 3; i++) {
            setCard(daisy_cards[i], "-", "", "no sample memory status yet", -1);
        }
    } else {
        const uint32_t small_used = mem.small_total_bytes - mem.small_free_bytes;
        snprintf(v, sizeof(v), "%lu", (unsigned long)(small_used / 1024));
        snprintf(u, sizeof(u), "/ %lu KB", (unsigned long)(mem.small_total_bytes / 1024));
        snprintf(sub, sizeof(sub), "%lu KB free", (unsigned long)(mem.small_free_bytes / 1024));
        setCard(
            daisy_cards[1], v, u, sub, (int)((uint64_t)small_used * 100 / mem.small_total_bytes));

        const uint32_t large_used = mem.large_total_bytes - mem.large_free_bytes;
        snprintf(v, sizeof(v), "%.1f", large_used / (1024.0 * 1024.0));
        snprintf(u, sizeof(u), "/ %lu MB", (unsigned long)(mem.large_total_bytes / (1024 * 1024)));
        snprintf(sub, sizeof(sub), "%.1f MB free", mem.large_free_bytes / (1024.0 * 1024.0));
        setCard(
            daisy_cards[2],
            v,
            u,
            sub,
            mem.large_total_bytes ? (int)((uint64_t)large_used * 100 / mem.large_total_bytes) : 0);

        // The largest contiguous extent, not the total free: a load fails on
        // this number, not on the sum, and that difference is the whole reason
        // the failed-alloc counter rides alongside it.
        snprintf(v, sizeof(v), "%lu", (unsigned long)(mem.largest_free_bytes / 1024));
        snprintf(sub, sizeof(sub), "%lu failed allocs", (unsigned long)mem.failed_allocs);
        setCard(daisy_cards[3], v, "KB", sub, -1);
    }

    // --- resident samples ---
    if (!sample_table || !lv_obj_is_valid(sample_table)) {
        return;
    }
    // sample_count comes off the wire, so it is clamped rather than trusted:
    // entries[] is fixed at WAVEX_SAMPLE_STATUS_MAX_ENTRIES and a larger count
    // would otherwise size the table for rows there is no data behind.
    const uint8_t n = mem.sample_count < WAVEX_SAMPLE_STATUS_MAX_ENTRIES
                          ? mem.sample_count
                          : (uint8_t)WAVEX_SAMPLE_STATUS_MAX_ENTRIES;
    lv_table_set_row_count(sample_table, n ? (uint32_t)n + 1 : 2);
    setTableCell(sample_table, 0, 0, "ID");
    setTableCell(sample_table, 0, 1, "POOL");
    setTableCell(sample_table, 0, 2, "ALLOC");
    setTableCell(sample_table, 0, 3, "LOADED");
    setTableCell(sample_table, 0, 4, "FORMAT / PLACEMENT");
    for (uint8_t i = 0; i < n; i++) {
        const auto& e = mem.entries[i];
        char cell[64];
        snprintf(cell, sizeof(cell), "%u", (unsigned)e.sample_id);
        setTableCell(sample_table, i + 1, 0, cell);
        // cls 0xFF is the large-pool sentinel; anything else is a small-pool
        // size class.
        setTableCell(sample_table, i + 1, 1, e.cls == 0xFF ? "Large" : "Small");
        snprintf(cell, sizeof(cell), "%lu KB", (unsigned long)(e.allocated_bytes / 1024));
        setTableCell(sample_table, i + 1, 2, cell);
        snprintf(cell, sizeof(cell), "%lu KB", (unsigned long)(e.loaded_bytes / 1024));
        setTableCell(sample_table, i + 1, 3, cell);
        snprintf(cell,
                 sizeof(cell),
                 "%lu Hz %uch %ub  cls=%u p=%u s=%u",
                 (unsigned long)e.sample_rate,
                 (unsigned)e.channels,
                 (unsigned)e.bit_depth,
                 (unsigned)e.cls,
                 (unsigned)e.page,
                 (unsigned)e.slot);
        setTableCell(sample_table, i + 1, 4, cell);
    }
    if (n == 0) {
        setTableCell(sample_table, 1, 0, "-");
        setTableCell(sample_table, 1, 1, "");
        setTableCell(sample_table, 1, 2, "");
        setTableCell(sample_table, 1, 3, "");
        setTableCell(sample_table, 1, 4, mem_valid ? "none resident" : "awaiting backend");
    }
}

void UIDiagnosticsPage::refreshLinkTab() {
    if (!link_cards[0].value || !lv_obj_is_valid(link_cards[0].value)) {
        return;
    }
    wavex_packet_stats_t st;
    inter_mcu_get_packet_stats(&st);
    wavex_backend_heartbeat_t hb;
    inter_mcu_get_backend_heartbeat_detailed(&hb);

    const uint32_t uptime_ms = (uint32_t)(esp_timer_get_time() / 1000);
    char v[48], sub[64];

    uint32_t age_ms = 0;
    const char* state = "NO LINK";
    if (hb.valid && hb.last_rx_ms > 0) {
        age_ms = uptime_ms - hb.last_rx_ms;
        state = (age_ms < 2000) ? "OK" : (age_ms < 5000 ? "STALE" : "LOST");
    }
    snprintf(sub,
             sizeof(sub),
             "heartbeat %lu.%lu s ago",
             (unsigned long)(age_ms / 1000),
             (unsigned long)((age_ms % 1000) / 100));
    setCard(link_cards[0], state, "", hb.valid ? sub : "no heartbeat seen", -1);

    // Frames/s over a >=1 s window of the frontend's own packet counter. The
    // card is titled FRAMES/s and used to render the Daisy's CPU percentage,
    // which now has a tab of its own; a rate needs a window, so the reference
    // point is held between refreshes rather than recomputed from nothing.
    if (frames_ref_ms == 0) {
        frames_ref_ms = uptime_ms;
        frames_ref_pkts = st.total_packets;
    } else if (uptime_ms - frames_ref_ms >= 1000) {
        const uint32_t d_ms = uptime_ms - frames_ref_ms;
        // Counters are monotonic, but a reset would wrap this; clamp rather
        // than print a nonsense spike.
        const uint32_t d_pkts =
            st.total_packets >= frames_ref_pkts ? st.total_packets - frames_ref_pkts : 0;
        frames_per_s = (uint32_t)(((uint64_t)d_pkts * 1000ull) / d_ms);
        frames_ref_ms = uptime_ms;
        frames_ref_pkts = st.total_packets;
    }
    snprintf(v, sizeof(v), "%lu", (unsigned long)frames_per_s);
    setCard(link_cards[1], v, "/s", "packets, 1 s window", -1);

    snprintf(v, sizeof(v), "%lu", (unsigned long)st.total_packets);
    snprintf(sub,
             sizeof(sub),
             "%lu meter - %lu envelope",
             (unsigned long)st.meter_push_packets,
             (unsigned long)st.envelope_chunk_packets);
    setCard(link_cards[2], v, "total", sub, -1);

    snprintf(v, sizeof(v), "%lu", (unsigned long)(st.invalid_packets + st.error_packets));
    snprintf(sub,
             sizeof(sub),
             "%lu invalid - %lu error - %lu unknown",
             (unsigned long)st.invalid_packets,
             (unsigned long)st.error_packets,
             (unsigned long)st.unknown_packets);
    setCard(link_cards[3], v, "bad", sub, -1);

    if (!msg_table || !lv_obj_is_valid(msg_table)) {
        return;
    }
    struct Row {
        const char* name;
        uint32_t count;
    };
    const Row rows[] = {
        {"HEARTBEAT", st.heartbeat_packets},
        {"METER_PUSH", st.meter_push_packets},
        {"ENVELOPE_CHUNK", st.envelope_chunk_packets},
        {"STATUS_RESPONSE", st.status_response_packets},
        {"STATUS_REQUEST", st.status_request_packets},
        {"SAMPLE_CTRL", st.sample_ctrl_packets},
        {"SAMPLE_LOAD", st.sample_load_packets},
        {"SAMPLE_DATA", st.sample_data_packets},
        {"DATA_REQUEST", st.data_request_packets},
        {"CONTROL_CHANGE", st.control_change_packets},
        {"NOTE_ON", st.note_on_packets},
        {"NOTE_OFF", st.note_off_packets},
        {"PARAMETER_UPDATE", st.parameter_update_packets},
        {"SYNC", st.sync_packets},
        {"ERROR", st.error_packets},
        {"OTHER (known)", st.other_known_packets},
        // Not a link statistic, but this table is where someone looks when
        // input feels lost, and a non-zero value here is the direct answer.
        {"INPUT DROPPED", InputDispatcher::instance().droppedEvents()},
        {"UNKNOWN", st.unknown_packets},
        {"INVALID", st.invalid_packets},
        {"TOTAL", st.total_packets},
    };
    const int n = (int)(sizeof(rows) / sizeof(rows[0]));
    lv_table_set_row_count(msg_table, n + 1);
    setTableCell(msg_table, 0, 0, "MESSAGE");
    setTableCell(msg_table, 0, 1, "COUNT");
    for (int i = 0; i < n; i++) {
        char cnt[24];
        snprintf(cnt, sizeof(cnt), "%lu", (unsigned long)rows[i].count);
        setTableCell(msg_table, i + 1, 0, rows[i].name);
        setTableCell(msg_table, i + 1, 1, cnt);
    }
}

void UIDiagnosticsPage::diagnosticsUpdateCallback(void* arg) {
    UIDiagnosticsPage* page = (UIDiagnosticsPage*)arg;
    if (page) {
        page->collectDiagnosticsData();
    }
}

void UIDiagnosticsPage::lvglUpdateTimerCallback(lv_timer_t* timer) {
    UIDiagnosticsPage* page = static_cast<UIDiagnosticsPage*>(lv_timer_get_user_data(timer));
    if (page) {
        page->applyUiUpdates();
    }
}

std::shared_ptr<UIPage> createDiagnosticsPage() {
    return std::make_shared<UIDiagnosticsPage>();
}

}  // namespace wavex_ui
