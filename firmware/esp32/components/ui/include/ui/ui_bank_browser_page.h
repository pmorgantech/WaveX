#pragma once
#include "ui_page.h"

#include <functional>
namespace wavex_ui {
// Selection returns a validated basename; the Manager owns the open operation.
std::shared_ptr<UIPage> createBankBrowserPage(std::function<void(const char*)> selected,
                                              const char* typed_name);
}  // namespace wavex_ui
