#include "task_oled.h"
#include "oled.h"
#include "task.h"
#include "queue.h"

#define OLED_TASK_STACK         128
#define OLED_QUEUE_LEN          8
#define OLED_BOOT_DELAY_MS      100

static QueueHandle_t xOledQueue = NULL;

static void vTaskOled(void *pvParameters);

BaseType_t xTaskOledCreate(UBaseType_t uxPriority)
{
    xOledQueue = xQueueCreate(OLED_QUEUE_LEN, sizeof(Oled_Message));
    if (xOledQueue == NULL) {
        return pdFAIL;
    }
    return xTaskCreate(vTaskOled, "OLED", OLED_TASK_STACK, NULL, uxPriority, NULL);
}

BaseType_t xTaskOledPrint(uint8_t ucLine, uint8_t ucInverse, const char *pcText, TickType_t xTicksToWait)
{
    Oled_Message xMsg;
    uint8_t      ucLen = 0;

    if (ucLine >= OLED_LINES) {
        return pdFAIL;
    }

    xMsg.ucLine    = ucLine;
    xMsg.ucInverse = ucInverse;
    while (pcText[ucLen] != '\0' && ucLen < OLED_LINE_LEN) {
        xMsg.cText[ucLen] = pcText[ucLen];
        ucLen++;
    }
    xMsg.cText[ucLen] = '\0';

    return xQueueSendToBack(xOledQueue, &xMsg, xTicksToWait);
}

static void vTaskOled(void *pvParameters)
{
    Oled_Message xMsg;

    (void)pvParameters;

    vTaskDelay(OLED_BOOT_DELAY_MS / portTICK_RATE_MS);
    oled_init();

    for (;;)
    {
        if (xQueueReceive(xOledQueue, &xMsg, portMAX_DELAY) != pdPASS) {
            continue;
        }

        oled_write_line(xMsg.ucLine, xMsg.cText, xMsg.ucInverse);
    }
}