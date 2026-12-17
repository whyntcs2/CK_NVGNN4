#ifndef TASK_LED_H
#define TASK_LED_H

#include "FreeRTOS.h"
#include "task.h"

#define LED_WDT_CTRL        (1U << 0)
#define LED_WDT_COMM        (1U << 1)

BaseType_t xTaskLedCreate(UBaseType_t uxPriority);

void       vTaskLedReportError(void);

void       vTaskLedWatch(uint8_t ucMask);
void       vTaskLedHeartbeat(uint8_t ucMask);

#endif
