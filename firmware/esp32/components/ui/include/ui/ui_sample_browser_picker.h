#pragma once
#include "ui_page.h"

#include <functional>

namespace wavex_ui {
// Embedded browser: reports a confirmed resident sample, or zero for Cancel.
// The owner defers teardown until after the callback returns.
std::shared_ptr<UIPage> createSampleBrowserPicker(const char* destination,
                                                  std::function<void(uint16_t)> picked);
}  // namespace wavex_ui
