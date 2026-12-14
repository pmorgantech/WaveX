// WaveX Play page - Pads and Keys performance surfaces
#pragma once
#include <lvgl.h>

#include "arp_model.h"
#include "components/encoder_strip.h"
#include "components/ui_value_tile.h"
#include "play_controls_model.h"
#include "spi_protocol/protocol.h"
#include "ui_page.h"

#include <array>
#include <cstdint>
#include <memory>

namespace wavex_ui {

/**
 * @brief The performance surface: a pad grid and a piano keyboard, tabbed.
 *
 * Two layouts over ONE behaviour. Everything except the key geometry and the
 * semitone each key carries is shared - note-on/off, latch, the panic key, the
 * voice-parameter strip, and the note bookkeeping that keeps a transpose or a
 * page exit from stranding a sounding note. See
 * `docs/ui-information-architecture.md` §3 for why they are one page rather
 * than two: duplicating that behaviour is how the two surfaces would drift into
 * behaving differently.
 *
 * This is currently the only way to trigger a digital voice without external
 * MIDI hardware, so it is also the only way to hear the per-voice filter,
 * envelope and live parameter edits at all. Audition is deliberately a
 * separate streaming-preview path: Play sends notes only to the selected
 * Track's backend-authoritative Patch/sample binding. Its status strip reports
 * that binding, rather than trying to infer it from local Load/Select history.
 */
class UIPlayPage : public UIPage {
   public:
    /// The fields NAV_A walks and NAV_B changes (the encoders, 2026-12-13), in display order.
    /// Voice parameters first. Cutoff..Release are
    /// the digital-path destinations; values ride MSG_CONTROL_CHANGE and reach
    /// both sounding voices and the next trigger. Track is different - it is
    /// not a voice parameter at all, but which Track (MIDI channel,
    /// 0..15) subsequent note-on/off go out on (roadmap Phase 2.5 item 1,
    /// "retire the fallback": a Track with no sample bound via the Sample
    /// Manager page just drops the note). It rides the SAME encoder walk as
    /// the others purely so this page does not need a second input surface,
    /// not because it is a live-voice parameter. Octave and Semitone are the
    /// transpose of the pad/key root, local to this page: they ride the walk for
    /// the same reason, so they need no key pair.
    enum class Param : uint8_t {
        Cutoff,
        Resonance,
        Attack,
        Decay,
        Sustain,
        Release,
        Track,
        Octave,
        Semitone,
        kCount
    };

    // 16 pads + 25 piano keys, rounded up. Both surfaces are built at page
    // entry and coexist, so the table spans them rather than being per-tab -
    // which is also what lets releaseAll() cover a note left sounding on the
    // tab you just switched away from.
    static constexpr int kMaxKeys = 48;
    static constexpr int kPadRows = 4;
    static constexpr int kPadCols = 4;
    static constexpr int kPadCount = kPadRows * kPadCols;

    /// Play mode has two tabs over this page: Perform (pads or keys, with the Pads/Keys
    /// softkey) and Arp.
    enum class View : uint8_t { Perform, Arp };
    explicit UIPlayPage(View view = View::Perform) : view_(view) {}

    /// Perform opens on the surface it last showed. Survives the tab being rebuilt.
    static void setRememberedKeysSurface(bool keys) { s_keys_surface = keys; }

    const char* name() const override { return "Play"; }
    void onEnter(lv_obj_t* parent) override;
    const char* contextLine() const override { return context_line_; }
    void onExit() override;
    bool canLeave() override { return !arp_.Dirty() && !arp_.Pending(); }
    size_t consoleState(char* out, size_t cap, size_t len) override;
    bool consoleCommand(const char* args, char* reply, size_t cap) override;
    void onInput(const InputEvent& evt) override;
    void onTrackChanged() override;
    EncoderBindings encoderBindings() override;
    void servicePanelControls() override { encoder_strip_.Update(encoderBindings()); }
    PanelPageLeds panelLeds() const override;
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override;
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override;

   private:
    static constexpr uint32_t kPadsIndex = 0, kKeysIndex = 1, kArpIndex = 2;
    // The surface Perform showed last, kept across tab switches (the page is rebuilt).
    static inline bool s_keys_surface = false;
    const View view_;
    ArpModel arp_;
    ValueTile arp_tiles_[8]{};
    lv_obj_t* arp_tab_ = nullptr;
    bool arp_built_ = false, arp_alive_ = false;
    uint8_t arp_field_ = 0;
    uint32_t arp_read_at_ = 0, arp_pending_at_ = 0;
    bool arpTab() const;
    void buildArp();
    void readArp();
    void serviceArp();
    void refreshArp();
    void adjustArp(uint8_t field, int steps);
    void formatArp(uint8_t field, char* out, size_t cap) const;
    void toggleArp();
    EncoderStrip encoder_strip_;
    struct Key {
        lv_obj_t* obj = nullptr;
        lv_obj_t* label = nullptr;
        // Semitones above the root, NOT an absolute note. Held this way so a
        // transpose is a single root change rather than a rewrite of every key.
        int8_t offset = 0;
        // Resting fill, captured at construction. Held per key rather than
        // re-derived in the refresh, because "is this a pad or a piano white
        // key" is otherwise index arithmetic that breaks the moment either
        // surface changes size.
        uint32_t bg_normal = 0;
        // Last applied base style, independent of LVGL's pressed-state colour.
        uint32_t drawn_bg = 0;
        int16_t drawn_note = -1;
        uint32_t text_normal = 0;
        bool is_black = false;
        bool down = false;
        // The note actually sent at press. Remembered rather than recomputed at
        // release, because the root can change in between - recomputing would
        // send Note Off for a note that was never started and leave the real
        // one hanging.
        uint8_t sent_note = 0;
        uint8_t sent_track = 0;
    };

    static void keyEventCb(lv_event_t* e);
    static void tabChangedCb(lv_event_t* e);
    static void bindingTimerCb(lv_timer_t* timer);

    void buildParamColumn(lv_obj_t* parent);
    void buildPads(lv_obj_t* tab);
    void buildKeys(lv_obj_t* tab);
    lv_obj_t* makeKey(lv_obj_t* parent, int8_t offset, bool is_black, uint32_t bg, uint32_t text);

    void press(int index);
    void release(int index);
    void releaseAll();
    void toggleLatch(int index);
    void setRoot(int root);
    void refreshKeys();
    void refreshBindingStatus();

    void stepParam(int direction, int divisor = 1);
    void selectParam(int direction);
    void serviceParameters();
    bool parameterReady() const;
    PlayControlsModel controls_;
    void resetControls(uint8_t track);
    bool controls_alive_ = false;
    uint32_t binding_requested_at_ = 0;
    void refreshParamLabel();

    int noteFor(const Key& k) const;
    uint8_t currentTrack() const;

    Key keys_[kMaxKeys];
    int key_count_ = 0;

    lv_obj_t* tabview_ = nullptr;
    lv_obj_t* keys_tab_ = nullptr;
    bool keys_built_ = false;
    /// The Pads tab's right-hand column (design turn 3b): the focused
    /// parameter as a full tile, then four small ones for the performance
    /// state you change without leaving the surface. Keys keeps the whole
    /// width - the design does not cover it, and a piano needs the room.
    ValueTile param_tile_{};
    ValueTile octave_tile_{};
    ValueTile semi_tile_{};
    ValueTile velocity_tile_{};
    ValueTile latch_tile_{};
    /// Binding state for the header's context line, rebuilt on every refresh.
    char context_line_[192] = "";
    void refreshPadTiles();
    lv_timer_t* binding_timer_ = nullptr;

    uint16_t param_value_[static_cast<size_t>(Param::kCount)] = {0};
    Param current_param_ = Param::Cutoff;

    /// The pad grid starts on the first GM kit pad so a kit Voice sounds as
    /// soon as the page opens; the piano keeps its own root at C4 (scientific
    /// pitch notation). `root_note_` is the one for the active surface.
    static constexpr int kPadRootDefault = WaveX::Protocol::VOICE_PAD_FIRST_NOTE;
    static constexpr int kPianoRootDefault = 60;
    int pad_root_ = kPadRootDefault;
    int piano_root_ = kPianoRootDefault;
    int root_note_ = kPadRootDefault;
    uint8_t velocity_ = 100;
    bool latch_ = false;
};

std::shared_ptr<UIPage> createPlayPage();  ///< Play -> Perform
std::shared_ptr<UIPage> createArpPage();   ///< Play -> Arp

}  // namespace wavex_ui
