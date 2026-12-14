// WaveX UI Diagnostics Page
#pragma once

#include <lvgl.h>

#include "components/ui_controls.h"
#include "input_event.h"
#include "ui_page.h"

#include <array>
#include <atomic>
#include <memory>

#ifdef ESP_PLATFORM
#include "esp_timer.h"
#endif

namespace wavex_ui {

/**
 * @brief Diagnostics page for system monitoring
 *
 * Six tabs, split by which machine owns the numbers rather than by topic, so
 * a figure's provenance is never in doubt (docs/ui-information-architecture.md
 * Â§5):
 * - ESP32: the two cores as separate tiles, heap, PSRAM, LVGL pool, tasks,
 *   uptime, min-free-heap. All ESP32-local.
 * - Daisy: engine CPU, the sample-RAM pool breakdown and the resident-sample
 *   list (absorbed from the former standalone Sample Memory page), plus heap
 *   and uptime placeholders awaiting the protocol fields.
 * - Audio / Link / Storage / MIDI: as before.
 *
 * Tab bodies are populated on first show, not at page entry (see buildTabs).
 */
class UIDiagnosticsPage : public UIPage {
   public:
    UIDiagnosticsPage();
    ~UIDiagnosticsPage() override;

    // UIPage interface
    const char* name() const override;
    void onEnter(lv_obj_t* parent) override;
    void onExit() override;
    void onInput(const InputEvent& evt) override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    // LINK OK / LINK DOWN, from the same link check the Daisy tab's heartbeat
    // and the Link tab's state card already read. Computed live rather than
    // from a cached member, so it is never one tick stale when the navigator
    // asks; applyUiUpdates() tracks link_alive_ separately, only to notice a
    // change and ask for a header repaint.
    HeaderStatus headerStatus() const override;
    const char* contextLine() const override { return context_line_; }

   private:
    char context_line_[64] = "";
    void refreshContextLine();
    // Tabs, in the order the tab bar shows them.
    enum Tab : uint8_t {
        TAB_ESP32 = 0,
        TAB_DAISY,
        TAB_AUDIO,
        TAB_LINK,
        TAB_STORAGE,
        TAB_MIDI,
        TAB_PANEL,  // the physical panel: last keycode, key map, encoders
        TAB_COUNT
    };

    // A metric card: caps title / tag / value+unit / context line / optional
    // sparkline / optional gauge, per docs/ui-design-constraints.md and the
    // WaveX UI v2 card anatomy - a computed 4x2 grid filling the 1280x637
    // content area (see kCardW/kCardH in ui_diagnostics_page.cpp), not the
    // legacy fixed 305x226 card.
    struct Card {
        lv_obj_t* value;  // the number, UI_FONT_MONO_HERO
        lv_obj_t* unit;   // suffix, UI_FONT_SMALL dim
        lv_obj_t* sub;    // context line, UI_FONT_SMALL dim
        lv_obj_t* bar;    // gauge, or nullptr when the metric has no budget
        lv_obj_t* spark;  // lv_chart sparkline, or nullptr
        lv_chart_series_t* series;
        int warn_pct;     // fill turns UI_COLOR_WARN at/above this; 0 = never
        bool warn_drawn;  // last-applied warning state, so setCardWarn() only
                          // flips the shared LV_STATE_USER_1 style on change
    };

    // Sparkline width. The sampling timer runs at 500 ms, so 60 points is
    // 30 s of history - long enough to show a trend, which is the whole reason
    // a sparkline beats a number: "CPU is 40%" versus "CPU has been climbing
    // for half a minute" is the difference between noticing and diagnosing.
    static constexpr uint16_t kSparkPoints = 60;

    // Clears every pointer into the LVGL tree. Called from the constructor and
    // from onEnter() after the parent is cleaned.
    void resetUiState();

    // UI creation
    void buildTabs(lv_obj_t* parent);
    // Populates one tab's body if it has not been populated yet. Page entry
    // builds only the tab that is about to be visible; the other five cost
    // nothing until someone looks at them.
    void ensureTabBuilt(uint8_t tab);
    void buildEsp32Tab(lv_obj_t* tab);
    void buildDaisyTab(lv_obj_t* tab);
    void buildLinkTab(lv_obj_t* tab);
    void buildAudioTab(lv_obj_t* tab);
    void buildStorageTab(lv_obj_t* tab);
    void buildMidiTab(lv_obj_t* tab);
    void buildPanelTab(lv_obj_t* tab);
    Card makeCard(lv_obj_t* parent,
                  int x,
                  int y,
                  int w,
                  const char* title,
                  const char* tag,
                  bool gauge,
                  int warn_pct);
    void setCard(Card& c, const char* value, const char* unit, const char* sub, int pct);
    // Border/value/gauge-fill warning colour, only written on change (extends
    // setCard()'s own pct>=warn_pct decision; also called directly for a card
    // whose warning condition setCard()'s pct/warn_pct pair can't express,
    // e.g. Audio's inverted RING LOW WATER gauge).
    void setCardWarn(Card& c, bool warn);
    void addSpark(Card& c, lv_color_t colour);
    void pushSpark(Card& c, int value);

    // Per-tab refresh
    void refreshEsp32Tab();
    void refreshDaisyTab();
    void refreshLinkTab();
    void refreshAudioTab();
    void refreshStorageTab();
    void refreshMidiTab();
    void refreshPanelTab();
    // Shared "backend has gone quiet" rendering, so a stale figure is never
    // presented as a current one.
    void showTabOffline(Card* cards, int n, const char* why);

    // Diagnostics monitoring
    void startDiagnosticsMonitoring();
    void stopDiagnosticsMonitoring();

    // CPU monitoring methods
    void updateCpuUsage();
    void updateCpuUsageFreertosStats();

    // Data collection and UI update methods
    void collectDiagnosticsData();
    void applyUiUpdates();

    // Single path for changing tabs, whether by touch or by softkey. Touch
    // goes through the tabview's own event, so both must land here or the
    // refresh loop and the visible tab drift apart.
    static void onTabChanged(lv_event_t* e);
    void setActiveTab(uint8_t tab);
    void toggleFrozen();

    // Static callbacks
    static void diagnosticsUpdateCallback(void* arg);
    static void lvglUpdateTimerCallback(lv_timer_t* timer);

    // CPU monitoring state
    float cpu_usage_percent;
    float cpu_usage_core0;
    float cpu_usage_core1;
    uint32_t cpu_measurement_count;
    float cpu_usage_history[10];

    // FreeRTOS CPU monitoring
    uint32_t last_total_runtime;
    uint32_t last_idle_runtime_core0;
    uint32_t last_idle_runtime_core1;
    uint32_t last_check_time_ms;

    // Timer handles
    esp_timer_handle_t diagnostics_timer_handle;
    lv_timer_t* lvgl_update_timer;

    // UI elements
    lv_obj_t* tabview;
    Segmented
        page_strip_{};  ///< numbered page chooser for touch (the encoders walk the same pages)
    lv_obj_t* tab_body[TAB_COUNT];  // empty containers; populated on first show
    bool tab_built[TAB_COUNT];
    uint8_t active_tab;
    bool frozen;  // Freeze softkey: stop refreshing so a transient can be read
    // Last value inter_mcu_backend_link_alive() reported, so applyUiUpdates()
    // can tell a real change from the same state re-observed and only ask the
    // navigator to repaint the header pill when it actually flips.
    bool link_alive_;

    Card esp32_cards[8];
    Card daisy_cards[6];
    Card link_cards[4];
    Card audio_cards[8];
    Card storage_cards[8];
    Card midi_cards[4];
    Card panel_cards[8];
    lv_obj_t* midi_note;     // "no sequencer yet" explainer on the MIDI tab
    lv_obj_t* msg_table;     // per-message-type counts, from wavex_packet_stats_t
    lv_obj_t* sample_table;  // resident samples, from SampleMemStatusMessage
    uint32_t sample_req_ms;  // last MSG_STATUS_REQUEST for sample memory
    uint32_t frames_ref_ms;  // frames/s window start
    uint32_t frames_ref_pkts;
    uint32_t frames_per_s;

    // Set by the sampling timer, consumed by the UI task. atomic, not
    // volatile: the two run on different execution contexts (esp_timer
    // Timer Service task vs. the UI task's lv_timer) with no other
    // synchronization between them - same discipline as
    // ui_sample_edit_page.h's run_ready_ and file_browser.h's
    // pagination_in_progress.
    std::atomic<bool> ui_update_pending;
};

std::shared_ptr<UIPage> createDiagnosticsPage();

}  // namespace wavex_ui
