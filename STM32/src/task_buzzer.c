#include "task_buzzer.h"
#include "buzzer.h"
#include "task.h"
#include "queue.h"

#define BUZZER_TASK_STACK       128
#define BUZZER_QUEUE_LEN        4

volatile uint32_t g_ms_ticks = 0;

static QueueHandle_t xBuzzerQueue = NULL;

static void vTaskBuzzer(void *pvParameters);
static void prvUpdateMs(void);
static void prvStartSound(Buzzer_Sound eSound);

BaseType_t xTaskBuzzerCreate(UBaseType_t uxPriority)
{
    buzzer_init();

    xBuzzerQueue = xQueueCreate(BUZZER_QUEUE_LEN, sizeof(Buzzer_Sound));
    if (xBuzzerQueue == NULL) {
        return pdFAIL;
    }
    return xTaskCreate(vTaskBuzzer, "BUZZER", BUZZER_TASK_STACK, NULL, uxPriority, NULL);
}

BaseType_t xTaskBuzzerPlay(Buzzer_Sound eSound, TickType_t xTicksToWait)
{
    return xQueueSendToBack(xBuzzerQueue, &eSound, xTicksToWait);
}

static void vTaskBuzzer(void *pvParameters)
{
    Buzzer_Sound eSound;
    uint32_t     ulLeftMs;
    TickType_t   xWait;

    (void)pvParameters;

    for (;;)
    {
        prvUpdateMs();
        ulLeftMs = buzzer_ms_to_next();
        xWait = (ulLeftMs == BUZZER_NO_DEADLINE) ? portMAX_DELAY
              : pdMS_TO_TICKS(ulLeftMs + portTICK_PERIOD_MS - 1U);

        if (xQueueReceive(xBuzzerQueue, &eSound, xWait) == pdPASS) {
            prvUpdateMs();
            prvStartSound(eSound);
        }

        prvUpdateMs();
        buzzer_process();
    }
}

static void prvUpdateMs(void)
{
    g_ms_ticks = (uint32_t)xTaskGetTickCount() * (uint32_t)portTICK_RATE_MS;
}

static void prvStartSound(Buzzer_Sound eSound)
{
    switch (eSound) {
    case BUZZER_SOUND_GRANTED: buzzer_access_granted();   break;
    case BUZZER_SOUND_DENIED:  buzzer_access_denied();    break;
    case BUZZER_SOUND_BEEP:    buzzer_enrollment();       break;
    case BUZZER_SOUND_WARNING: buzzer_security_warning(); break;
    case BUZZER_SOUND_STOP:
    default:                   buzzer_idle();             break;
    }
}