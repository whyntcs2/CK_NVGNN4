#include "task_servo.h"
#include "servo.h"
#include "task.h"
#include "queue.h"

#define SERVO_TASK_STACK        128
#define SERVO_CMD_QUEUE_LEN     4

static QueueHandle_t xServoQueue = NULL;

static void vTaskServo(void *pvParameters);

BaseType_t xTaskServoCreate(UBaseType_t uxPriority)
{
    Servo_Init();

    xServoQueue = xQueueCreate(SERVO_CMD_QUEUE_LEN, sizeof(Servo_Command));
    if (xServoQueue == NULL) {
        return pdFAIL;
    }
    return xTaskCreate(vTaskServo, "SERVO", SERVO_TASK_STACK, NULL, uxPriority, NULL);
}

BaseType_t xTaskServoSendCommand(Servo_CmdType eCmd, uint16_t usHoldMs, TickType_t xTicksToWait)
{
    Servo_Command xCmd;

    xCmd.eCmd     = eCmd;
    xCmd.usHoldMs = usHoldMs;
    return xQueueSendToBack(xServoQueue, &xCmd, xTicksToWait);
}

static void vTaskServo(void *pvParameters)
{
    Servo_Command xCmd;
    BaseType_t    xIsOpen     = pdFALSE;
    TickType_t    xOpenedAt   = 0;
    TickType_t    xHoldTicks  = 0;
    TickType_t    xWait;
    TickType_t    xElapsed;
    uint16_t      usHoldMs;

    (void)pvParameters;

    for (;;)
    {
        xWait = portMAX_DELAY;

        if (xIsOpen == pdTRUE) {
            xElapsed = (TickType_t)(xTaskGetTickCount() - xOpenedAt);
            if (xElapsed >= xHoldTicks) {
                Servo_Close();
                xIsOpen = pdFALSE;
            } else {
                xWait = xHoldTicks - xElapsed;
            }
        }

        if (xQueueReceive(xServoQueue, &xCmd, xWait) != pdPASS) {
            continue;
        }

        if (xCmd.eCmd == SERVO_CMD_OPEN) {
            usHoldMs = xCmd.usHoldMs;
            if (usHoldMs == 0U) {
                usHoldMs = SERVO_HOLD_MS_DEFAULT;
            }
            xHoldTicks = (TickType_t)usHoldMs / portTICK_RATE_MS;
            if (xHoldTicks == 0U) {
                xHoldTicks = 1U;
            }
            Servo_Open();
            xOpenedAt = xTaskGetTickCount();
            xIsOpen   = pdTRUE;
        } else if (xCmd.eCmd == SERVO_CMD_CLOSE) {
            Servo_Close();
            xIsOpen = pdFALSE;
        }
    }
}