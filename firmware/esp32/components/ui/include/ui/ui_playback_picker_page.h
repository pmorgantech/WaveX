// WaveX playback picker: the oscillator's playback modes as a scrolling list
#pragma once
#include "ui_page.h"

#include <cstdint>
#include <functional>
#include <memory>

namespace wavex_ui {
/// Pushed from Voice > Osc. `current` is the playback value the oscillator has now and the
/// row selected first. `use(value)` applies the choice and returns false when the Voice
/// cannot take it right now (the page then stays open and says so).
std::shared_ptr<UIPage> createPlaybackPickerPage(uint8_t current, std::function<bool(uint8_t)> use);
}  // namespace wavex_ui
