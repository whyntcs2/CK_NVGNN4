#ifndef TASK_OLED_H
#define TASK_OLED_H

#include "FreeRTOS.h"
#include <stdint.h>

#define OLED_LINES      8
#define OLED_LINE_LEN   21

typedef struct {
    uint8_t ucLine;
    uint8_t ucInverse;
    char    cText[OLED_LINE_LEN + 1];
} Oled_Message;

BaseType_t xTaskOledCreate(UBaseType_t uxPriority);

BaseType_t xTaskOledPrint(uint8_t ucLine, uint8_t ucInverse, const char *pcText, TickType_t xTicksToWait);

#endif