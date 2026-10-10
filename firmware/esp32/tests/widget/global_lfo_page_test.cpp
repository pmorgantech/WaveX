#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/multi_touch_input.h"
#include "ui/ui_global_lfo_page.h"
#include "ui/ui_navigator.h"
#include "ui_theme.h"

#include <cstring>
#include <vector>

using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
}  // namespace wavex_ui
namespace {
uint16_t pixels[UI_SCREEN_WIDTH * UI_SCREEN_HEIGHT];
uint32_t tick = 0, flushes = 0;
bool alive = true;
GlobalLfoOpMessage last_request{};
GlobalLfoSettings backend_value{};
uint32_t backend_revision = 1;

uint32_t Tick() {
    return tick;
}
void Flush(lv_display_t* d, const lv_area_t*, uint8_t*) {
    ++flushes;
    lv_display_flush_ready(d);
}
void Collect(lv_obj_t* root, const lv_obj_class_t* type, std::vector<lv_obj_t*>& out) {
    if (lv_obj_check_type(root, type))
        out.push_back(root);
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); ++i)
        Collect(lv_obj_get_child(root, static_cast<int32_t>(i)), type, out);
}
lv_obj_t* FindLabel(lv_obj_t* root, const char* text) {
    std::vector<lv_obj_t*> labels;
    Collect(root, &lv_label_class, labels);
    for (auto* label: labels)
        if (!std::strcmp(lv_label_get_text(label), text))
            return label;
    return nullptr;
}
class EmptyPage : public wavex_ui::UIPage {
   public:
    const char* name() const override { return "Test root"; }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
};
class GlobalLfoPageTest : public ::testing::Test {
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
            wavex_ui::UINavigator::instance().push(std::make_shared<EmptyPage>());
            initialized = true;
        }
        // touch_ is a fresh member every test, so it must be (re)initialised
        // every SetUp() - not just once - or later tests' Tap() calls read a
        // never-created indev and silently do nothing.
        ASSERT_TRUE(touch_.init(lv_display_get_default()));
        alive = true;
        last_request = {};
        backend_value = {};
        backend_revision = 1;
        page_ = std::make_shared<wavex_ui::UIGlobalLfoPage>();
        wavex_ui::UINavigator::instance().push(page_);
    }
    void TearDown() override {
        touch_.update(nullptr, 0);
        touch_.deinit();
        wavex_ui::UINavigator::instance().pop();
    }
    void Advance(int count = 1) {
        for (int i = 0; i < count; ++i) {
            tick += 50;
            lv_timer_handler();
            lv_refr_now(nullptr);
        }
    }
    void Tap(lv_obj_t* obj, int32_t dx = 0, int32_t dy = 0) {
        lv_obj_update_layout(obj);
        lv_area_t a;
        lv_obj_get_coords(obj, &a);
        wavex_ui::TouchContact c{3, {(a.x1 + a.x2) / 2 + dx, (a.y1 + a.y2) / 2 + dy}};
        touch_.update(&c, 1);
        touch_.update(nullptr, 0);
    }
    wavex_ui::MultiTouchInput touch_;
    std::shared_ptr<wavex_ui::UIGlobalLfoPage> page_;
};
}  // namespace

bool inter_mcu_backend_link_alive() {
    return alive;
}
esp_err_t inter_mcu_send_global_lfo(const GlobalLfoOpMessage& request) {
    last_request = request;
    if (request.op == GLOBAL_LFO_SET) {
        backend_value = request.value;
        ++backend_revision;
    } else if (request.op == GLOBAL_LFO_RESET) {
        ++backend_revision;
    }
    return ESP_OK;
}
bool inter_mcu_get_global_lfo(GlobalLfoSyncMessage* out) {
    if (!last_request.request_id)
        return false;
    *out = GlobalLfoSyncMessage{};
    out->request_id = last_request.request_id;
    out->completed_request_id = last_request.request_id;
    out->revision = backend_revision;
    out->error = 0;
    out->value = backend_value;
    return true;
}

// Pins the new layout: WAVE and RESTART are segmented wells, SYNC TO TEMPO
// is a toggle, RATE stays a ValueTile, and SHAPE draws one lv_chart preview -
// a shape preview, not live phase data (see report).
TEST_F(GlobalLfoPageTest, CardsUseSegmentedToggleValueTileAndChartPreview) {
    Advance(4);
    std::vector<lv_obj_t*> matrices, switches, charts;
    Collect(page_->root(), &lv_buttonmatrix_class, matrices);
    Collect(page_->root(), &lv_switch_class, switches);
    Collect(page_->root(), &lv_chart_class, charts);
    EXPECT_EQ(matrices.size(), 2u);  // WAVE (5 options) and RESTART (3 options)
    EXPECT_EQ(switches.size(), 1u);  // SYNC TO TEMPO
    EXPECT_EQ(charts.size(), 1u);    // SHAPE
    for (auto* matrix: matrices) {
        lv_obj_update_layout(matrix);
        EXPECT_GE(lv_obj_get_height(matrix), UI_TOUCH_TARGET_MIN);
    }
    for (const char* badge: {"E1", "E2", "E3", "E4"})
        EXPECT_NE(FindLabel(page_->root(), badge), nullptr) << badge;
}

TEST_F(GlobalLfoPageTest, UnchangedReadbackProducesZeroFlushesAfterSettling) {
    Advance(4);
    flushes = 0;
    Advance(20);
    EXPECT_EQ(flushes, 0u);
}

TEST_F(GlobalLfoPageTest, WaveSegmentPressSendsGlobalLfoSetWithRequestedWave) {
    Advance(4);
    ASSERT_EQ(backend_value.wave, 0);
    std::vector<lv_obj_t*> matrices;
    Collect(page_->root(), &lv_buttonmatrix_class, matrices);
    ASSERT_EQ(matrices.size(), 2u);
    lv_obj_t* wave_matrix = matrices[0];  // WAVE is built first (left column, top card)
    lv_obj_update_layout(wave_matrix);
    lv_area_t box;
    lv_obj_get_coords(wave_matrix, &box);
    // Five equal segments (Sine, Triangle, Saw, Square, S&H); +2/5 width from
    // centre lands in the rightmost one (S&H).
    const int32_t offset = (box.x2 - box.x1) * 2 / 5;
    Tap(wave_matrix, offset);
    EXPECT_EQ(last_request.op, GLOBAL_LFO_SET);
    EXPECT_EQ(backend_value.wave, 4);
}

TEST_F(GlobalLfoPageTest, SyncTogglePressSendsGlobalLfoSet) {
    Advance(4);
    ASSERT_EQ(backend_value.sync_div, 0);
    std::vector<lv_obj_t*> switches;
    Collect(page_->root(), &lv_switch_class, switches);
    ASSERT_EQ(switches.size(), 1u);
    Tap(switches[0]);
    EXPECT_EQ(last_request.op, GLOBAL_LFO_SET);
    EXPECT_NE(backend_value.sync_div, 0);
}

// Back is the BACK key and the header icon, never a softkey (Voice/Preset decision 18).
TEST_F(GlobalLfoPageTest, NoBackSoftkeyOnEitherRow) {
    for (const auto& key: page_->getSoftkeys())
        EXPECT_NE(key.label, "Back");
    for (const auto& key: page_->getShiftedSoftkeys())
        EXPECT_NE(key.label, "Back");
}
