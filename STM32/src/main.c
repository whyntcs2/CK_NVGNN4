#include "stm32f10x.h"
#include "misc.h"
#include "FreeRTOS.h"
#include "task.h"
#include "timer.h"
#include "uart.h"
#include "task_as608.h"
#include "task_keypad.h"
#include "task_servo.h"
#include "task_buzzer.h"
#include "task_oled.h"
#include "task_control.h"
#include "task_comm.h"
#include "comm_seal.h"
#include "task_led.h"

static void prvCheck(BaseType_t xResult);
static void prvIwdgInit(void);

int main(void)
{
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);

    tim2_cfg();
    uart_cfg();
    vTaskCommInitHardware();
    CommSeal_Init();

    prvCheck(xTaskAS608Create(2));
    prvCheck(xTaskKeypadCreate(3));
    prvCheck(xTaskServoCreate(3));
    prvCheck(xTaskBuzzerCreate(3));
    prvCheck(xTaskOledCreate(1));
    prvCheck(xTaskCommCreate(2));
    prvCheck(xTaskControlCreate(3));
    prvCheck(xTaskLedCreate(1));

    prvIwdgInit();
    vTaskStartScheduler();

    for (;;);
}

static void prvIwdgInit(void)
{
    DBGMCU_Config(DBGMCU_IWDG_STOP, ENABLE);
    IWDG_WriteAccessCmd(IWDG_WriteAccess_Enable);
    IWDG_SetPrescaler(IWDG_Prescaler_64);
    IWDG_SetReload(2500);
    IWDG_ReloadCounter();
    IWDG_Enable();
}

void vApplicationMallocFailedHook(void)
{
    vTaskLedReportError();
}

void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;
    (void)pcTaskName;
    vTaskLedReportError();
    taskDISABLE_INTERRUPTS();
    for (;;);
}

static void prvCheck(BaseType_t xResult)
{
    if (xResult != pdPASS) {
        vTaskLedReportError();
    }
}
