#pragma once
#include "ui_page.h"

#include <memory>
namespace wavex_ui {
std::shared_ptr<UIPage> createSampleProcessPage(uint8_t track, uint8_t oscillator, uint8_t zone);
}
