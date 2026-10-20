// WaveX UI Navigation Integration Implementation
#include "ui/ui_navigation_integration.h"

#include <esp_log.h>

#include "ui/ui_main_menu_page.h"
#include "ui/ui_modes.h"
#include "ui/ui_track_page.h"

static const char* TAG = "UI_NAV_INTEGRATION";

namespace wavex_ui {

void initNavigationSystem() {
    ESP_LOGI(TAG, "Initializing navigation system");

    // The six mode keys open these; each is a tab host (ui_modes.cpp).
    registerModes();

    // The main menu: boot's screen and what the Home icon opens.
    UINavigator::instance().setHomeFactory(createMainMenuPage);
    // The Track picker: what the header's Track chip and the Samples destination cards open.
    UINavigator::instance().setTrackPickerFactory(createTrackPickerPage);
    UINavigator::instance().goHome();

    ESP_LOGI(TAG, "Navigation system initialized on the main menu");
}

void handleNavigationInput(const InputEvent& evt) {
    auto activePage = UINavigator::instance().active();
    if (activePage) {
        activePage->onInput(evt);
    }
}

std::shared_ptr<UIContext> createNavigationContext() {
    return std::make_shared<UIContext>("Navigation", handleNavigationInput);
}

}  // namespace wavex_ui
