#pragma once
#include "FreeRTOS.h"
typedef void *QueueHandle_t;
int xQueueReceive(QueueHandle_t q, void *e, int wait);
void xQueueReset(QueueHandle_t q);
