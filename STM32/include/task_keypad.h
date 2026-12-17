#ifndef TASK_KEYPAD_H
#define TASK_KEYPAD_H

#include "FreeRTOS.h"
#include "queue.h"

#define KEYPAD_KEY_MENU     'D'

BaseType_t xTaskKeypadCreate(UBaseType_t uxPriority);

BaseType_t xTaskKeypadGetKey(char *pcKey, TickType_t xTicksToWait);

QueueHandle_t xTaskKeypadQueue(void);

#endif