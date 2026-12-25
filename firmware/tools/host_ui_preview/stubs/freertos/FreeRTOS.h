#pragma once
#include <stdint.h>
#include <stdbool.h>
#define pdMS_TO_TICKS(x) ((uint32_t)(x))
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define portMAX_DELAY 0xffffffffu
typedef void *SemaphoreHandle_t;
typedef void *TaskHandle_t;
typedef int BaseType_t;
