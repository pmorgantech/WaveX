// WaveX main menu (Home): one large card per mode (Voice/Preset roadmap decision 21)
#pragma once

#include "ui_page.h"

#include <memory>

namespace wavex_ui {

/**
 * @brief The main menu: Sample, Voice, Preset, Sequence, System, Play.
 *
 * The device boots here, the header's Home icon opens it from anywhere, and BACK from a
 * mode's root lands on it. Each card mirrors a panel mode key and opens its mode through
 * the same call, UINavigator::selectMode(), so it opens at the mode's remembered tab. A
 * card shows the mode's tab names and, for the modes that act on a cursor object, the
 * object itself in the header chips' text ("V12 Kick"). No mode is open here, so the
 * panel's mode LEDs are all off. Softkeys are none: there is nothing to Back out of, and
 * nothing page-specific to do.
 */
std::shared_ptr<UIPage> createMainMenuPage();

}  // namespace wavex_ui
