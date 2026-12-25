#pragma once
#include "FreeRTOS.h"
void vTaskDelay(uint32_t ticks);
BaseType_t xTaskCreate(void (*fn)(void *), const char *name, uint32_t stack,
                       void *arg, int prio, TaskHandle_t *out);
void xTaskNotifyGive(TaskHandle_t task);
uint32_t ulTaskNotifyTake(BaseType_t clear, uint32_t ticks);
