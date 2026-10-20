// Sample -> Samples (decision 19): Memory and Card views in one tab with a toggle softkey.
// The two views are stand-ins here; the test pins the toggle, the memory of the view, the
// slot-0 contract (no Back softkey) and what the tab forwards.
#include <gtest/gtest.h>

#include "ui/ui_api.h"
#include "ui/ui_navigator.h"
#include "ui/ui_sample_browser.h"
#include "ui/ui_sample_manager_page.h"
#include "ui/ui_samples_page.h"
#include "ui_theme.h"

#include <cstring>
#include <memory>

namespace wavex_ui {
void statusStripCreate(lv_obj_t*) {}
const UISharedContext& uiContext() {
    static UISharedContext context;
    return context;
}
std::shared_ptr<UIPage> createSampleManagerPage() {
    return nullptr;
}
std::shared_ptr<UIPage> createSampleBrowserPage(WaveX::Comm::ICommInterface&) {
    return nullptr;
}
}  // namespace wavex_ui

using namespace wavex_ui;

namespace {
uint16_t pixels[UI_SCREEN_WIDTH * UI_SCREEN_HEIGHT];
uint32_t tick = 0;
uint32_t Tick() {
    return tick;
}
void Flush(lv_display_t* d, const lv_area_t*, uint8_t*) {
    lv_display_flush_ready(d);
}

class View : public UIPage {
   public:
    explicit View(const char* name, bool editable) : name_(name), editable_(editable) {}
    const char* name() const override { return name_; }
    void onEnter(lv_obj_t* parent) override {
        ++enters;
        root_ = lv_obj_create(parent);
    }
    void onExit() override {
        ++exits;
        lv_obj_delete(root_);
        root_ = nullptr;
    }
    bool canLeave() override { return !locked; }
    bool canEdit() const override { return editable_; }
    bool onEdit() override {
        ++edits;
        return editable_;
    }
    const char* contextLine() const override { return name_; }
    std::array<Softkey, NUM_SOFTKEYS> getSoftkeys() override {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        keys[0] = {"Back", [] {}};  // a view that offers one is overridden: slot 0 is the toggle
        if (prompt)
            keys[0] = {"Cancel", [] {}};  // ...unless a prompt owns the row: Cancel keeps slot 0
        keys[1] = {std::string(name_) + " one", [] {}};
        return keys;
    }
    std::array<Softkey, NUM_SOFTKEYS> getShiftedSoftkeys() override {
        std::array<Softkey, NUM_SOFTKEYS> keys{};
        keys[1] = {std::string(name_) + " shifted", [] {}};
        return keys;
    }
    int enters = 0, exits = 0, edits = 0;
    bool locked = false;
    bool prompt = false;  // a Replace prompt or name sheet owns the row

   private:
    const char* name_;
    bool editable_;
};

class Root : public UIPage {
   public:
    const char* name() const override { return "Root"; }
    void onEnter(lv_obj_t* parent) override { root_ = lv_obj_create(parent); }
    void onExit() override {
        lv_obj_delete(root_);
        root_ = nullptr;
    }
};

class SamplesPageTest : public ::testing::Test {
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
            UINavigator::instance().push(std::make_shared<Root>());
            initialized = true;
        }
        UISamplesPage::setRememberedView(UISamplesPage::View::Memory);
        memory = std::make_shared<View>("Memory view", true);
        card = std::make_shared<View>("Card view", false);
        page = std::make_shared<UISamplesPage>(memory, card);
        UINavigator::instance().push(page);
        Draw();
    }
    void TearDown() override { UINavigator::instance().pop(); }
    void Draw() {
        tick += 50;
        lv_timer_handler();
    }
    std::shared_ptr<View> memory, card;
    std::shared_ptr<UISamplesPage> page;
};
}  // namespace

TEST_F(SamplesPageTest, OpensOnTheMemoryViewWithTheToggleInSlotZero) {
    EXPECT_EQ(page->view(), UISamplesPage::View::Memory);
    EXPECT_EQ(memory->enters, 1);
    EXPECT_EQ(card->enters, 0);  // the Card view is built when first shown
    const auto keys = page->getSoftkeys();
    EXPECT_EQ(keys[0].label, "Card");
    EXPECT_TRUE(keys[0].enabled);
    EXPECT_EQ(keys[1].label, "Memory view one");
    EXPECT_EQ(page->getShiftedSoftkeys()[0].label, "Card");
    EXPECT_EQ(page->getShiftedSoftkeys()[1].label, "Memory view shifted");
}

TEST_F(SamplesPageTest, TheToggleNamesTheDestinationAndHeaderNamesTheCurrentSource) {
    page->getSoftkeys()[0].onPress();
    EXPECT_EQ(page->view(), UISamplesPage::View::Card);
    EXPECT_EQ(memory->exits, 1);
    EXPECT_EQ(card->enters, 1);
    EXPECT_EQ(page->getSoftkeys()[0].label, "Memory");
    EXPECT_EQ(page->getSoftkeys()[1].label, "Card view one");
    EXPECT_STREQ(page->contextLine(), "Card | Card view");
    page->getShiftedSoftkeys()[0].onPress();
    EXPECT_EQ(page->view(), UISamplesPage::View::Memory);
    EXPECT_EQ(card->exits, 1);
    EXPECT_EQ(memory->enters, 2);
    EXPECT_EQ(page->getSoftkeys()[0].label, "Card");
    EXPECT_STREQ(page->contextLine(), "Memory | Memory view");
}

// The tab remembers the view across being rebuilt (a tab switch, a mode change).
TEST_F(SamplesPageTest, TheViewSurvivesTheTabBeingRebuilt) {
    page->getSoftkeys()[0].onPress();
    ASSERT_EQ(UISamplesPage::rememberedView(), UISamplesPage::View::Card);
    UINavigator::instance().pop();
    memory = std::make_shared<View>("Memory view", true);
    card = std::make_shared<View>("Card view", false);
    page = std::make_shared<UISamplesPage>(memory, card);
    UINavigator::instance().push(page);
    EXPECT_EQ(page->view(), UISamplesPage::View::Card);
    EXPECT_EQ(card->enters, 1);
    EXPECT_EQ(memory->enters, 0);
}

TEST_F(SamplesPageTest, AViewThatCannotBeLeftKeepsTheToggleFromSwitching) {
    memory->locked = true;
    page->getSoftkeys()[0].onPress();
    EXPECT_EQ(page->view(), UISamplesPage::View::Memory);
    EXPECT_EQ(card->enters, 0);
    EXPECT_FALSE(page->canLeave());
    memory->locked = false;
    EXPECT_TRUE(page->canLeave());
}

TEST_F(SamplesPageTest, EditBelongsToTheMemoryViewOnly) {
    EXPECT_TRUE(page->canEdit());
    EXPECT_TRUE(page->onEdit());
    EXPECT_EQ(memory->edits, 1);
    page->getSoftkeys()[0].onPress();
    EXPECT_FALSE(page->canEdit());
    EXPECT_FALSE(page->onEdit());
    EXPECT_EQ(card->edits, 1);  // asked, and declined
}

TEST_F(SamplesPageTest, WithoutACardBrowserThereIsOnlyMemory) {
    UINavigator::instance().pop();
    page = std::make_shared<UISamplesPage>(memory, nullptr);
    UINavigator::instance().push(page);
    const auto toggle = page->getSoftkeys()[0];
    EXPECT_FALSE(toggle.enabled);
    EXPECT_FALSE(toggle.why.empty());
    EXPECT_EQ(page->view(), UISamplesPage::View::Memory);
    page->setView(UISamplesPage::View::Card);
    EXPECT_EQ(page->view(), UISamplesPage::View::Memory);
}

// The console's view switch (PAGE VIEW Memory|Card) and the state key HIL reads.
TEST_F(SamplesPageTest, ConsoleSwitchesAndReportsTheView) {
    char reply[64] = "";
    EXPECT_TRUE(page->consoleCommand("VIEW Card", reply, sizeof(reply)));
    EXPECT_EQ(page->view(), UISamplesPage::View::Card);
    char out[256] = "";
    page->consoleState(out, sizeof(out), 0);
    EXPECT_NE(std::strstr(out, "samples=Card"), nullptr) << out;
    EXPECT_FALSE(page->consoleCommand("VIEW Floppy", reply, sizeof(reply)));
    EXPECT_STREQ(reply, "noview");
}

// A view whose row a prompt owns (Replace Tn, a name sheet) puts Cancel in slot 0, and
// the Memory/Card toggle yields to it for as long as the prompt lasts.
TEST_F(SamplesPageTest, AViewsCancelKeepsSlotZeroFromTheToggle) {
    memory->prompt = true;
    EXPECT_EQ(page->getSoftkeys()[0].label, "Cancel");
    EXPECT_EQ(page->getShiftedSoftkeys()[0].label, "Card");  // the shifted row has no Cancel
    memory->prompt = false;
    EXPECT_EQ(page->getSoftkeys()[0].label, "Card");
}
