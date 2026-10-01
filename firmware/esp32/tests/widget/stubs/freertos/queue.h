#pragma once
#include <cstddef>
#include <cstdint>
using BaseType_t = int;
using TickType_t = uint32_t;
using QueueHandle_t = void*;
constexpr BaseType_t pdTRUE = 1;
QueueHandle_t xQueueCreate(size_t length, size_t item_size);
BaseType_t xQueueSend(QueueHandle_t, const void*, TickType_t);
BaseType_t xQueueSendFromISR(QueueHandle_t, const void*, BaseType_t*);
BaseType_t xQueueReceive(QueueHandle_t, void*, TickType_t);
