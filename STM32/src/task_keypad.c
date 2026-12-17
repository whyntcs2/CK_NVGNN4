#include "task_keypad.h"
#include "keypad.h"
#include "task.h"
#include "queue.h"

#define KEYPAD_TASK_STACK       128
#define KEYPAD_QUEUE_LEN        8
#define KEYPAD_SCAN_MS          20
#define KEYPAD_DEBOUNCE_MS      30

static QueueHandle_t xKeyQueue = NULL;

static void vTaskKeypad(void *pvParameters);

BaseType_t xTaskKeypadCreate(UBaseType_t uxPriority)
{
    Keypad_Init();

    xKeyQueue = xQueueCreate(KEYPAD_QUEUE_LEN, sizeof(char));
    if (xKeyQueue == NULL) {
        return pdFAIL;
    }
    return xTaskCreate(vTaskKeypad, "KEYPAD", KEYPAD_TASK_STACK, NULL, uxPriority, NULL);
}

BaseType_t xTaskKeypadGetKey(char *pcKey, TickType_t xTicksToWait)
{
    return xQueueReceive(xKeyQueue, pcKey, xTicksToWait);
}

static void vTaskKeypad(void *pvParameters)
{
    char       cRaw;
    char       cCandidate = 0;
    BaseType_t xArmed     = pdTRUE;
    TickType_t xLastWakeTime;
    TickType_t xCandidateSince;
    TickType_t xNow;

    (void)pvParameters;

    xLastWakeTime   = xTaskGetTickCount();
    xCandidateSince = xLastWakeTime;

    for (;;)
    {
        cRaw = Keypad_Scan();
        xNow = xTaskGetTickCount();

        if (cRaw == KEYPAD_MULTIPLE_KEYS) {
            xArmed          = pdFALSE;
            cCandidate      = cRaw;
            xCandidateSince = xNow;
        } else {
            if (cRaw != cCandidate) {
                cCandidate      = cRaw;
                xCandidateSince = xNow;
            }

            if ((TickType_t)(xNow - xCandidateSince) >= (KEYPAD_DEBOUNCE_MS / portTICK_RATE_MS)) {
                if (cCandidate == 0) {
                    xArmed = pdTRUE;
                } else if (xArmed == pdTRUE) {
                    if (xQueueSendToBack(xKeyQueue, &cCandidate, 0) == pdPASS) {
                        xArmed = pdFALSE;
                    }
                }
            }
        }

        vTaskDelayUntil(&xLastWakeTime, KEYPAD_SCAN_MS / portTICK_RATE_MS);
    }
}

QueueHandle_t xTaskKeypadQueue(void)
{
    return xKeyQueue;
}
