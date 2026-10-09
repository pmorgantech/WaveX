#pragma once
#include "ui_page.h"

#include <cstdint>
#include <memory>
namespace wavex_ui {
std::shared_ptr<UIPage> createSampleProcessPage(uint8_t voice, uint32_t voice_id, uint8_t zone);
}
