// WaveX System mode: the settings pages that have no header of their own
#pragma once

#include "ui_page.h"

#include <memory>

namespace wavex_ui {

/// System -> Display: brightness and screen blanking.
std::shared_ptr<UIPage> createDisplaySettingsPage();
/// System -> Storage.
std::shared_ptr<UIPage> createStorageSettingsPage();
/// Storage's USB import page (pushed).
std::shared_ptr<UIPage> createUsbStoragePage();
/// System -> MIDI.
std::shared_ptr<UIPage> createMidiSettingsPage();

}  // namespace wavex_ui
