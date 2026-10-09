#pragma once
#include "ui_page.h"

#include <cstdint>
#include <functional>
namespace wavex_ui {
// Selection returns a validated basename; the Banks grid owns the open operation.
std::shared_ptr<UIPage> createBankBrowserPage(std::function<void(const char*)> selected,
                                              const char* typed_name,
                                              uint32_t& selected_index);
}  // namespace wavex_ui
