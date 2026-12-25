#pragma once
#include "FreeRTOS.h"
SemaphoreHandle_t xSemaphoreCreateMutex(void);
BaseType_t xSemaphoreTake(SemaphoreHandle_t sem, uint32_t ticks);
BaseType_t xSemaphoreGive(SemaphoreHandle_t sem);
