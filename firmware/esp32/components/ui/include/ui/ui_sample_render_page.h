#pragma once

#include "ui_page.h"

namespace wavex_ui {
// Review a confirmed saved file. Loading for review never binds a Track.
std::shared_ptr<UIPage> createSampleRenderPage(uint16_t source, const char* path);
}  // namespace wavex_ui
