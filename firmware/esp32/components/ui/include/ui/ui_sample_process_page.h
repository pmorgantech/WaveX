#pragma once
#include "ui_page.h"

#include <cstdint>
#include <memory>
namespace wavex_ui {
std::shared_ptr<UIPage> createSampleProcessPage(uint8_t voice, uint32_t voice_id, uint8_t zone);
/// Sample -> Process: the same page, addressed to the cursor Voice and the zone last chosen
/// on its map (setSampleProcessZone). Says so when the cursor holds no Voice.
std::shared_ptr<UIPage> createSampleProcessTab();
void setSampleProcessZone(uint8_t zone);
}  // namespace wavex_ui
