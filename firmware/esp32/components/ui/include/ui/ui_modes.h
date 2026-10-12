// WaveX modes: the tab host each mode key opens
#pragma once

#include "ui_mode.h"
#include "ui_page.h"

#include <memory>

namespace wavex_ui {

/// The page a mode key opens: a tab host with the mode's row of tabs (ui_mode.h), each tab
/// built the first time it is shown. Opens on the tab the navigator remembers for the mode.
std::shared_ptr<UIPage> createModePage(UiMode mode);

/// Registers the six modes with the navigator (UINavigator::setModeFactory).
void registerModes();

}  // namespace wavex_ui
