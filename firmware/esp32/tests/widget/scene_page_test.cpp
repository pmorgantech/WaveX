#include <gtest/gtest.h>

#include "inter_mcu.h"
#include "ui/mixer_solo.h"
#include "ui/ui_navigator.h"
#include "ui/ui_scene_page.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
using namespace WaveX::Protocol;
namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
std::shared_ptr<UIPage> createPatternSlotsPage() {
    return {};
}
std::shared_ptr<UIPage> createProjectFilesPage() {
    return {};
}
}  // namespace wavex_ui
namespace {
uint16_t pixels[1280 * 800];
uint32_t ticks = 0, read_id = 0, flushes = 0;
bool alive = true, respond = true, fail_send = false;
uint32_t override_id = 0;
SceneStatusMessage status;
std::vector<SceneOpMessage> mutations;
uint32_t Tick() {
    return ticks;
}
void Flush(lv_display_t* display, const lv_area_t*, uint8_t*) {
    ++flushes;
    lv_display_flush_ready(display);
}
class EmptyPage : public wavex_ui::UIPage {
   public:
    const char* name() const override { return "Root"; }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
};
class ScenePageTest : public ::testing::Test {
   protected:
    void SetUp() override {
        static bool initialized = false;
        if (!initialized) {
            lv_init();
            lv_tick_set_cb(Tick);
            auto* display = lv_display_create(1280, 800);
            lv_display_set_buffers(
                display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_DIRECT);
            lv_display_set_flush_cb(display, Flush);
            wavex_ui::UINavigator::instance().push(std::make_shared<EmptyPage>());
            initialized = true;
        }
        alive = respond = true;
        fail_send = false;
        override_id = 0;
        status = {};
        mutations.clear();
        page = wavex_ui::createScenePage();
        wavex_ui::UINavigator::instance().push(page);
        Advance(5);
    }
    void TearDown() override { wavex_ui::UINavigator::instance().pop(); }
    void Advance(unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            ticks += 100;
            lv_timer_handler();
        }
    }
    void Name() {
        char reply[64];
        ASSERT_TRUE(page->consoleCommand("NAME Night", reply, sizeof(reply)));
    }
    void Press(unsigned key) {
        const auto keys = page->getSoftkeys();
        ASSERT_TRUE(keys[key].enabled);
        ASSERT_TRUE(keys[key].onPress);
        keys[key].onPress();
        Advance(1);
    }
    void Preview(const char* variable) {
        if (const char* path = std::getenv(variable)) {
            lv_refr_now(nullptr);
            FILE* image = std::fopen(path, "wb");
            ASSERT_NE(image, nullptr);
            std::fprintf(image, "P6\n1280 800\n255\n");
            for (uint16_t pixel: pixels) {
                const unsigned char rgb[] = {
                    static_cast<unsigned char>(((pixel >> 11) & 31) * 255 / 31),
                    static_cast<unsigned char>(((pixel >> 5) & 63) * 255 / 63),
                    static_cast<unsigned char>((pixel & 31) * 255 / 31)};
                std::fwrite(rgb, 1, sizeof(rgb), image);
            }
            EXPECT_EQ(std::fclose(image), 0);
        }
    }
    std::shared_ptr<wavex_ui::UIPage> page;
};
}  // namespace
bool inter_mcu_backend_link_alive() {
    return alive;
}
esp_err_t inter_mcu_send_scene_op(const SceneOpMessage& request) {
    if (fail_send)
        return -1;
    read_id = request.request_id;
    if (request.op != SCENE_GET) {
        mutations.push_back(request);
        status.busy = 1;
        status.active_request_id = request.request_id;
    }
    return ESP_OK;
}
bool inter_mcu_get_scene_status(SceneStatusMessage* out) {
    if (!respond)
        return false;
    *out = status;
    out->request_id = override_id ? override_id : read_id;
    return true;
}

TEST_F(ScenePageTest, StoreWaitsForCorrelatedCompletionAndEmptyRecallIsDisabled) {
    Name();
    Press(2);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, SCENE_STORE);
    EXPECT_EQ(mutations[0].slot, 0);
    EXPECT_STREQ(mutations[0].name, "Night");
    EXPECT_FALSE(page->getSoftkeys()[2].enabled);
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
    status.busy = 0;
    status.active_request_id = 0;
    status.completed_request_id = mutations[0].request_id + 200;
    status.completed_op = SCENE_STORE;
    Advance(6);
    EXPECT_FALSE(page->getSoftkeys()[2].enabled);
    status.completed_request_id = mutations[0].request_id;
    status.used_mask = 1;
    std::strcpy(status.names[0], "Night");
    Advance(6);
    EXPECT_TRUE(page->getSoftkeys()[2].enabled);
    EXPECT_TRUE(page->getSoftkeys()[4].enabled);
}
TEST_F(ScenePageTest, ReplaceAndClearNeedConfirmationForSelectedSlot) {
    status.used_mask = 3;
    std::strcpy(status.names[0], "Night");
    std::strcpy(status.names[1], "Day");
    Advance(6);
    Press(2);
    EXPECT_TRUE(mutations.empty());
    EXPECT_EQ(page->getSoftkeys()[2].label, "Confirm replace");
    page->onInput({wavex_ui::InputType::EncoderRight});
    EXPECT_EQ(page->getSoftkeys()[2].label, "Store mix");
    Press(4);
    EXPECT_TRUE(mutations.empty());
    EXPECT_EQ(page->getSoftkeys()[4].label, "Confirm clear");
    Press(4);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, SCENE_CLEAR);
    EXPECT_EQ(mutations[0].slot, 1);
}
TEST_F(ScenePageTest, ChangedSlotDisarmsConfirmation) {
    status.used_mask = 1;
    std::strcpy(status.names[0], "Night");
    Advance(6);
    Press(4);
    std::strcpy(status.names[0], "New snapshot");
    Advance(6);
    EXPECT_EQ(page->getSoftkeys()[4].label, "Clear");
    EXPECT_TRUE(mutations.empty());
}
TEST_F(ScenePageTest, DisconnectExpiresRequestsWithoutReplayingStore) {
    Name();
    Press(2);
    alive = false;
    Advance(2);
    EXPECT_FALSE(page->getSoftkeys()[2].enabled);
    status = {};
    alive = true;
    override_id = read_id;
    Advance(6);
    EXPECT_FALSE(page->getSoftkeys()[2].enabled);
    override_id = 0;
    Advance(6);
    EXPECT_TRUE(page->getSoftkeys()[2].enabled);
    EXPECT_EQ(mutations.size(), 1u);
}
TEST_F(ScenePageTest, MissingRepliesExpireReadinessAndTimeoutDoesNotReplay) {
    Press(2);
    respond = false;
    Advance(120);
    EXPECT_FALSE(page->getSoftkeys()[2].enabled);
    EXPECT_EQ(mutations.size(), 1u);
    status = {};
    respond = true;
    Advance(6);
    EXPECT_TRUE(page->getSoftkeys()[2].enabled);
    EXPECT_EQ(mutations.size(), 1u);
}
TEST_F(ScenePageTest, InvalidNameAndSendFailureDoNotBecomePending) {
    char reply[64];
    ASSERT_TRUE(page->consoleCommand("NAME  bad", reply, sizeof(reply)));
    Press(2);
    EXPECT_TRUE(mutations.empty());
    Name();
    fail_send = true;
    Press(2);
    EXPECT_TRUE(mutations.empty());
    EXPECT_TRUE(page->getSoftkeys()[2].enabled);
}
TEST_F(ScenePageTest, BackendFailureAllowsExplicitRetry) {
    Press(2);
    status.busy = 0;
    status.active_request_id = 0;
    status.completed_request_id = mutations[0].request_id;
    status.completed_op = SCENE_STORE;
    status.error = SCENE_NO_MEMORY;
    Advance(6);
    EXPECT_TRUE(page->getSoftkeys()[2].enabled);
    EXPECT_FALSE(page->getSoftkeys()[4].enabled);
    EXPECT_EQ(mutations.size(), 1u);
}

TEST_F(ScenePageTest, RenderEightSlotsAndActions) {
    status.used_mask = 0xff;
    for (uint8_t i = 0; i < 8; ++i)
        std::snprintf(status.names[i], sizeof(status.names[i]), "Scene %u long name", i + 1);
    Advance(6);
    Preview("WAVEX_SCENE_PREVIEW");
}

TEST_F(ScenePageTest, RecallRequiresOccupiedSlotAndWaitsForMatchingCompletion) {
    status.used_mask = 1;
    std::strcpy(status.names[0], "Verse");
    Advance(6);
    Press(3);
    ASSERT_EQ(mutations.size(), 1u);
    EXPECT_EQ(mutations[0].op, SCENE_RECALL);
    EXPECT_FALSE(page->getSoftkeys()[2].enabled);
    // A slow external clock may legitimately keep a recall queued beyond 10 s.
    status.queued_scene = 0;
    Advance(120);
    EXPECT_FALSE(page->getSoftkeys()[3].enabled);
    EXPECT_EQ(mutations.size(), 1u);
    status.busy = 0;
    status.active_request_id = 0;
    status.queued_scene = SCENE_NONE;
    status.completed_request_id = mutations[0].request_id;
    status.completed_op = SCENE_RECALL;
    status.error = SCENE_CANCELLED;
    Advance(6);
    EXPECT_TRUE(page->getSoftkeys()[3].enabled);
    EXPECT_EQ(mutations.size(), 1u);
}
