// WaveX UI Main Menu Page
#pragma once

#include "ui_menu_page.h"
#include "ui_navigator.h"

#include <memory>

namespace wavex_ui {

/**
 * @brief Main menu page factory functions
 *
 * The root is built in ui_mode_hubs.cpp: Browse / Edit / Play mode cards plus
 * Settings and Diagnostics (docs/ui-architecture.md). This file keeps the tab
 * groups the jump keys and hubs open.
 *
 * Sample, Voice, Settings and Diagnostics are all tab groups. §2 gives two
 * independent reasons for that, either sufficient: the children share a
 * subject (Sample, Voice), or they are single screens small enough that a push
 * and a pop each is more navigation than they are worth (Settings). Settings
 * was originally specified as a list on the first rule alone; §2 was rewritten
 * when the second reason turned out to matter more for it.
 *
 * The old `Modulation` entry is gone - its three items were logging stubs, and
 * modulation is a property of a voice rather than a peer of one, so it lives
 * as Voice's Mod tab.
 */

std::shared_ptr<UIPage> createMainMenu();

/// Sample tab group: Manage / Browse / Edit / Record tabs. The SAMPLE jump key's page.
std::shared_ptr<UIPage> createSampleGroup();

/// Browse -> Samples: the Sample pages that list and organise (Manage, Browse),
/// without the Edit and Record tabs. Edit has its own card on the Edit hub.
std::shared_ptr<UIPage> createSamplesBrowseGroup();

/**
 * @brief Create the Settings tab group (Display / Storage / MIDI / System /
 *        Calibrate).
 *
 * Tabs rather than a menu list: five short screens, none deep enough to be
 * worth a push/pop each, and CV Calibration - previously a list entry two
 * levels down - is one of them.
 */
std::shared_ptr<UIPage> createSettingsGroup();

std::shared_ptr<UIPage> createDisplaySettingsPage();

std::shared_ptr<UIPage> createStorageSettingsPage();
std::shared_ptr<UIPage> createUsbStoragePage();

std::shared_ptr<UIPage> createMidiSettingsPage();

}  // namespace wavex_ui
