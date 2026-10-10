#pragma once
// The one esp_err_t the widget tests share: ESP-IDF's is not on their include path.
using esp_err_t = int;
constexpr esp_err_t ESP_OK = 0;
