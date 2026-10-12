// Stage 7a: the global cursor (current Preset and Voice) and the header chips.
#include "ui/current_cursor.h"

#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/current_track.h"
#include "ui/ui_navigator.h"
#include "ui/ui_tab_group.h"
#include "ui/ui_tab_host_page.h"
#include "ui_theme.h"

#include <cstring>
#include <memory>

namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui

using namespace wavex_ui;
using WaveX::Protocol::TrackBindingMessage;

namespace {
// The Daisy's Track bindings, as the frontend caches them.
TrackBindingMessage bindings[16];
bool known[16];
uint16_t pixels[UI_SCREEN_WIDTH * UI_SCREEN_HEIGHT];
uint32_t tick = 0;
uint32_t Tick() {
    return tick;
}
void Flush(lv_display_t* display, const lv_area_t*, uint8_t*) {
    lv_display_flush_ready(display);
}

void bind(uint8_t track,
          uint8_t preset_slot,
          uint32_t preset_id,
          const char* preset_name,
          uint8_t voice_slot,
          uint32_t voice_id,
          const char* voice_name,
          std::initializer_list<uint8_t> refs) {
    TrackBindingMessage b;
    b.track = track;
    b.preset_slot = preset_slot;
    b.preset_id = preset_id;
    std::snprintf(b.name, sizeof(b.name), "%s", preset_name);
    b.pool_slot = voice_slot;
    b.voice_id = voice_id;
    std::snprintf(b.voice_name, sizeof(b.voice_name), "%s", voice_name);
    for (uint8_t r: refs)
        b.ref_voices[b.ref_count++] = r;
    bindings[track] = b;
    known[track] = true;
}

CursorObject object(uint8_t slot, uint32_t id, const char* name) {
    CursorObject o;
    o.slot = slot;
    o.id = id;
    std::snprintf(o.name, sizeof(o.name), "%s", name);
    return o;
}

class CursorTest : public ::testing::Test {
   protected:
    void SetUp() override {
        static bool initialized = false;
        if (!initialized) {
            lv_init();
            lv_tick_set_cb(Tick);
            auto* display = lv_display_create(UI_SCREEN_WIDTH, UI_SCREEN_HEIGHT);
            lv_display_set_buffers(
                display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_DIRECT);
            lv_display_set_flush_cb(display, Flush);
            initialized = true;
        }
        std::memset(known, 0, sizeof(known));
        test_sample_session = {1, 1};
        setCurrentTrack(3);
        getCurrentVoice();  // settle the Track change before each test
        followCurrentTrack();
        clearCurrentVoice();
        clearCurrentPreset();
        setCurrentTrack(0);
        bind(0, 3, 30, "Warm Pad", 5, 50, "Saw", {5, 8});
        bind(1, 0xFF, 0, "", 0xFF, 0, "", {});
        bind(2, 9, 90, "Kit A", 12, 120, "Kick", {12});
    }
};
}  // namespace

bool inter_mcu_get_track_binding(uint8_t track, TrackBindingMessage* out) {
    if (track >= 16 || !known[track])
        return false;
    *out = bindings[track];
    return true;
}

TEST_F(CursorTest, SelectingATrackSetsItsPresetAndFirstRefVoice) {
    setCurrentTrack(0);
    EXPECT_EQ(getCurrentPreset().slot, 3);
    EXPECT_EQ(getCurrentPreset().id, 30u);
    EXPECT_STREQ(getCurrentPreset().name, "Warm Pad");
    EXPECT_EQ(getCurrentVoice().slot, 5);
    EXPECT_EQ(getCurrentVoice().id, 50u);
    EXPECT_STREQ(getCurrentVoice().name, "Saw");
    setCurrentTrack(2);
    EXPECT_EQ(getCurrentPreset().slot, 9);
    EXPECT_EQ(getCurrentVoice().slot, 12);
}

TEST_F(CursorTest, ATrackWithoutAPresetLeavesBothNone) {
    setCurrentTrack(1);
    EXPECT_FALSE(getCurrentPreset().valid());
    EXPECT_FALSE(getCurrentVoice().valid());
}

TEST_F(CursorTest, ABindingThatArrivesLaterIsPickedUp) {
    setCurrentTrack(4);  // not cached yet
    EXPECT_FALSE(getCurrentVoice().valid());
    bind(4, 1, 10, "Late", 2, 20, "Late Voice", {2});
    EXPECT_EQ(getCurrentPreset().id, 10u);
    EXPECT_EQ(getCurrentVoice().id, 20u);
}

TEST_F(CursorTest, FocusingAPresetSetsItAndItsFirstVoice) {
    setCurrentPreset(object(40, 400, "Bass"), object(41, 410, "Sub"));
    EXPECT_EQ(getCurrentPreset().slot, 40);
    EXPECT_EQ(getCurrentPreset().id, 400u);
    EXPECT_EQ(getCurrentVoice().slot, 41);
    EXPECT_EQ(getCurrentVoice().id, 410u);
    setCurrentPreset(object(42, 420, "Empty"), CursorObject{});  // a Preset with no refs
    EXPECT_EQ(getCurrentPreset().slot, 42);
    EXPECT_FALSE(getCurrentVoice().valid());
}

TEST_F(CursorTest, SelectingAVoiceSetsTheVoiceOnly) {
    setCurrentTrack(0);
    EXPECT_EQ(getCurrentPreset().slot, 3);
    setCurrentVoice(object(77, 770, "Unassigned"));
    EXPECT_EQ(getCurrentVoice().slot, 77);
    EXPECT_EQ(getCurrentVoice().id, 770u);
    EXPECT_EQ(getCurrentPreset().slot, 3);  // unchanged
    EXPECT_EQ(getCurrentPreset().id, 30u);
}

TEST_F(CursorTest, AVoiceChosenBeforeTheTrackBindingIsKnownSurvivesIt) {
    setCurrentTrack(5);  // binding unknown: the Preset follows later, the Voice is picked now
    setCurrentVoice(object(60, 600, "Picked"));
    bind(5, 7, 70, "Late Preset", 8, 80, "Late Voice", {8});
    EXPECT_EQ(getCurrentVoice().slot, 60);  // the user's pick, not the Track's first ref
    EXPECT_EQ(getCurrentPreset().slot, 7);  // the Preset still follows the Track
}

TEST_F(CursorTest, ChangingTheTrackFollowsItAgainButReselectingDoesNot) {
    setCurrentTrack(0);
    setCurrentVoice(object(77, 770, "Picked"));
    setCurrentTrack(0);  // the Sequencer page re-selects the Track on every step it focuses
    EXPECT_EQ(getCurrentVoice().slot, 77);
    setCurrentTrack(2);
    EXPECT_EQ(getCurrentVoice().slot, 12);
    EXPECT_EQ(getCurrentPreset().slot, 9);
    setCurrentTrack(0);  // back: the Track's own Voice, not the earlier pick
    EXPECT_EQ(getCurrentVoice().slot, 5);
    setCurrentVoice(object(77, 770, "Picked"));
    followCurrentTrack();  // the Track page selecting the same Track again
    EXPECT_EQ(getCurrentVoice().slot, 5);
}

// HIL bug 3: the Daisy rebinding the current Track (a bank load, a Program Change, a bind from
// the bench) moves the cursor the way selecting the Track does.
TEST_F(CursorTest, ADaisySideRebindOfTheCurrentTrackMovesTheCursor) {
    setCurrentTrack(0);
    ASSERT_EQ(getCurrentPreset().id, 30u);
    ASSERT_EQ(getCurrentVoice().id, 50u);
    bind(0, 7, 70, "Program Change", 8, 80, "Square", {8});
    EXPECT_EQ(getCurrentPreset().slot, 7);
    EXPECT_EQ(getCurrentPreset().id, 70u);
    EXPECT_STREQ(getCurrentPreset().name, "Program Change");
    EXPECT_EQ(getCurrentVoice().slot, 8);
    EXPECT_EQ(getCurrentVoice().id, 80u);
}

TEST_F(CursorTest, ARebindToNoPresetClearsBothAndABindLaterFillsThemIn) {
    setCurrentTrack(0);
    ASSERT_TRUE(getCurrentPreset().valid());
    bind(0, 0xFF, 0, "", 0xFF, 0, "", {});
    EXPECT_FALSE(getCurrentPreset().valid());
    EXPECT_FALSE(getCurrentVoice().valid());
    bind(0, 9, 90, "Kit A", 12, 120, "Kick", {12});
    EXPECT_EQ(getCurrentPreset().id, 90u);
    EXPECT_EQ(getCurrentVoice().id, 120u);
}

TEST_F(CursorTest, ARefreshOfTheSameBindingKeepsAVoiceTheUserPicked) {
    setCurrentTrack(0);
    setCurrentVoice(object(8, 80, "Second ref"));
    bind(0, 3, 30, "Warm Pad", 5, 50, "Saw", {5, 8});  // the Daisy pushes it again, unchanged
    EXPECT_EQ(getCurrentVoice().slot, 8);
    EXPECT_EQ(getCurrentPreset().id, 30u);
    // A change to the first ref alone (a Preset edit) does not drag the picked Voice either.
    bind(0, 3, 30, "Warm Pad", 6, 60, "Tri", {6, 8});
    EXPECT_EQ(getCurrentVoice().slot, 8);
}

// HIL bug 4: a Preset or Voice the cursor holds can be removed or replaced in its Pool slot.
TEST_F(CursorTest, ARemovedPresetOrVoiceLeavesTheCursor) {
    setCurrentTrack(1);  // no binding to follow back to
    setCurrentPreset(object(40, 400, "Bass"), object(41, 410, "Sub"));
    notePresetSlot(40, 400);  // unchanged
    noteVoiceSlot(41, 410);
    EXPECT_TRUE(getCurrentPreset().valid());
    EXPECT_TRUE(getCurrentVoice().valid());
    notePresetSlot(7, 0);  // some other slot
    noteVoiceSlot(7, 0);
    EXPECT_TRUE(getCurrentPreset().valid());
    EXPECT_TRUE(getCurrentVoice().valid());
    notePresetSlot(40, 0);  // emptied
    EXPECT_FALSE(getCurrentPreset().valid());
    EXPECT_TRUE(getCurrentVoice().valid());
    noteVoiceSlot(41, 999);  // the slot now holds another Voice
    EXPECT_FALSE(getCurrentVoice().valid());
}

TEST_F(CursorTest, ARemovedPresetDoesNotComeBackFromTheTrackBinding) {
    setCurrentTrack(0);
    ASSERT_EQ(getCurrentPreset().slot, 3);
    notePresetSlot(3, 0);
    EXPECT_FALSE(getCurrentPreset().valid());
    EXPECT_FALSE(getCurrentPreset().valid());  // still the stale binding, still gone
    bind(0, 0xFF, 0, "", 0xFF, 0, "", {});     // the Daisy unbinds the Track in turn
    EXPECT_FALSE(getCurrentPreset().valid());
}

TEST_F(CursorTest, ABackendSessionOrEpochChangeClearsStaleEntries) {
    setCurrentTrack(1);  // no Preset: nothing for the Track to restore
    setCurrentPreset(object(40, 400, "Bass"), object(41, 410, "Sub"));
    ASSERT_TRUE(getCurrentVoice().valid());
    test_sample_session.epoch++;  // a Project/Bank load replaced every identity
    EXPECT_FALSE(getCurrentVoice().valid());
    EXPECT_FALSE(getCurrentPreset().valid());
    setCurrentVoice(object(50, 500, "New"));
    test_sample_session.boot = 2;  // the Daisy rebooted
    EXPECT_FALSE(getCurrentVoice().valid());
    // After a clear on a Track that has a Preset the cursor follows the Track again.
    setCurrentTrack(0);
    setCurrentVoice(object(77, 770, "Picked"));
    test_sample_session.epoch++;
    EXPECT_EQ(getCurrentVoice().slot, 5);
}

TEST_F(CursorTest, TheCurrentVoiceIsOnATrackWhenOneOfItsPresetRefsNamesIt) {
    setCurrentTrack(0);
    EXPECT_TRUE(currentVoiceOnTrack(0));  // the first ref
    setCurrentVoice(object(8, 80, "Second ref"));
    EXPECT_TRUE(currentVoiceOnTrack(0));
    setCurrentVoice(object(77, 770, "Unassigned"));
    EXPECT_FALSE(currentVoiceOnTrack(0));
    EXPECT_FALSE(currentVoiceOnTrack(2));
    clearCurrentVoice();
    EXPECT_TRUE(currentVoiceOnTrack(0));  // nothing to warn about
}

class ChipsTest : public CursorTest {
   protected:
    void SetUp() override {
        CursorTest::SetUp();
        auto& nav = UINavigator::instance();
        if (!pushed_) {
            nav.push(std::make_shared<Plain>("Root"));
            pushed_ = true;
        }
        display_ = lv_display_get_default();
    }
    class Plain : public UIPage {
       public:
        explicit Plain(const char* name) : name_(name) {}
        const char* name() const override { return name_; }
        void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
        void onExit() override {
            lv_obj_delete(root_);
            root_ = nullptr;
        }

       private:
        const char* name_;
    };
    void Draw() {
        tick += 50;
        UINavigator::instance().serviceNotices();
        lv_timer_handler();
        lv_refr_now(display_);
    }
    const CursorChips& chips() { return UINavigator::instance().cursorChips(); }
    lv_display_t* display_ = nullptr;
    inline static bool pushed_ = false;
};

TEST_F(ChipsTest, LockEvictionCountBelongsToTheBackendBoot) {
    auto& nav = UINavigator::instance();
    Draw();
    test_lock_notice = {};
    test_lock_notice.count = 5;
    test_lock_notice.removed = 2;
    test_lock_notice.added = 3;
    test_lock_notice_boot = test_sample_session.boot;
    test_lock_notice_pending = true;
    Draw();
    EXPECT_EQ(nav.lockEvictions(), 5u);

    ++test_sample_session.epoch;  // local identity refresh, same Daisy boot
    Draw();
    EXPECT_EQ(nav.lockEvictions(), 5u);

    ++test_sample_session.boot;
    ++test_sample_session.epoch;
    Draw();
    EXPECT_EQ(nav.lockEvictions(), 0u);
    test_lock_notice.count = 1;
    test_lock_notice_boot = test_sample_session.boot;
    test_lock_notice_pending = true;
    Draw();
    EXPECT_EQ(nav.lockEvictions(), 1u);

    test_sample_session.boot = 0;  // unavailable backend retires the notice
    Draw();
    EXPECT_EQ(nav.lockEvictions(), 0u);
}

TEST_F(ChipsTest, TheHeaderShowsTrackPresetAndVoiceFromTheCursor) {
    UINavigator::instance().push(std::make_shared<Plain>("Voices"));
    setCurrentTrack(0);
    Draw();
    EXPECT_TRUE(chips().visible(0));
    EXPECT_TRUE(chips().visible(1));
    EXPECT_TRUE(chips().visible(2));
    EXPECT_STREQ(chips().text(0), "T1");
    EXPECT_STREQ(chips().text(1), "P4 Warm Pad");
    EXPECT_STREQ(chips().text(2), "V6 Saw");
    setCurrentVoice(object(77, 770, "Unassigned"));
    Draw();
    EXPECT_STREQ(chips().text(2), "V78 Unassigned");
    EXPECT_STREQ(chips().text(1), "P4 Warm Pad");
    UINavigator::instance().pop();
}

TEST_F(ChipsTest, ATrackWithNoPresetShowsOnlyTheTrackChip) {
    UINavigator::instance().push(std::make_shared<Plain>("Voices"));
    setCurrentTrack(1);
    Draw();
    EXPECT_TRUE(chips().visible(0));
    EXPECT_FALSE(chips().visible(1));
    EXPECT_FALSE(chips().visible(2));
    EXPECT_STREQ(chips().text(0), "T2");
    UINavigator::instance().pop();
}

TEST_F(ChipsTest, ACrowdedHeaderKeepsTrackAndVoiceAndDropsThePreset) {
    auto host = std::make_shared<UITabHostPage>("Voice");
    const char* names[] = {"Oscillator", "Envelopes", "Amp", "Filter", "Mod", "Lfo", "Tags"};
    for (const char* name: names)
        host->addTab(name, std::make_shared<Plain>(name));
    UINavigator::instance().push(host);
    setCurrentTrack(0);
    Draw();
    EXPECT_TRUE(chips().visible(0));
    EXPECT_FALSE(chips().visible(1)) << "the Preset chip yields first";
    EXPECT_TRUE(chips().visible(2));
    // Inside the header, clear of the tab strip.
    auto& tabs = UINavigator::instance().headerTabs();
    lv_obj_update_layout(lv_screen_active());
    EXPECT_LE(chips().left() + 1, lv_obj_get_x(tabs.container()) + 1);
    UINavigator::instance().pop();
}
