#include "task_led.h"
#include "led.h"
#include "stm32f10x_iwdg.h"

#define LED_TASK_STACK      128
#define LED_OK_MS           500
#define LED_ERROR_MS        100
#define LED_WDT_SLOTS       2U
#define LED_WDT_TIMEOUT_MS  2500U

static volatile BaseType_t xError = pdFALSE;
static volatile uint8_t    ucWatchMask = 0U;
static volatile TickType_t xBeatTick[LED_WDT_SLOTS];

static void vTaskLed(void *pvParameters);

BaseType_t xTaskLedCreate(UBaseType_t uxPriority)
{
    led_init();
    return xTaskCreate(vTaskLed, "LED", LED_TASK_STACK, NULL, uxPriority, NULL);
}

void vTaskLedReportError(void)
{
    xError = pdTRUE;
}

void vTaskLedWatch(uint8_t ucMask)
{
    uint8_t    i;
    TickType_t xNow = xTaskGetTickCount();

    taskENTER_CRITICAL();
    for (i = 0U; i < LED_WDT_SLOTS; i++) {
        if ((ucMask & (1U << i)) != 0U) {
            xBeatTick[i] = xNow;
        }
    }
    ucWatchMask |= ucMask;
    taskEXIT_CRITICAL();
}

void vTaskLedHeartbeat(uint8_t ucMask)
{
    uint8_t    i;
    TickType_t xNow = xTaskGetTickCount();

    taskENTER_CRITICAL();
    for (i = 0U; i < LED_WDT_SLOTS; i++) {
        if ((ucMask & (1U << i)) != 0U) {
            xBeatTick[i] = xNow;
        }
    }
    taskEXIT_CRITICAL();
}

static void vTaskLed(void *pvParameters)
{
    TickType_t xNow;
    BaseType_t xHung;
    uint8_t    i;

    (void)pvParameters;

    for (;;)
    {
        xNow  = xTaskGetTickCount();
        xHung = pdFALSE;
        taskENTER_CRITICAL();
        for (i = 0U; i < LED_WDT_SLOTS; i++) {
            if ((ucWatchMask & (1U << i)) != 0U &&
                (TickType_t)(xNow - xBeatTick[i]) > pdMS_TO_TICKS(LED_WDT_TIMEOUT_MS)) {
                xHung = pdTRUE;
                break;
            }
        }
        taskEXIT_CRITICAL();

        if (xHung == pdTRUE) {
            xError = pdTRUE;
        } else {
            IWDG_ReloadCounter();
        }
        led_toggle();
        vTaskDelay(((xError == pdTRUE) ? LED_ERROR_MS : LED_OK_MS) / portTICK_RATE_MS);
    }
}
