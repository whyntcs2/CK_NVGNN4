/**
  ******************************************************************************
  * @file    main.c
  * @brief   Chương trình chính của khóa cửa vân tay trên STM32F103C8 dùng FreeRTOS.
  *          Mức ưu tiên của các task:
  *            3: điều khiển, bàn phím, servo, còi
  *            2: AS608, Comm
  *            1: OLED, LED
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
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

/* Private function prototypes -----------------------------------------------*/
static void prvCheck(BaseType_t xResult);
static void prvIwdgInit(void);

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Khởi tạo phần cứng, tạo các task rồi chạy scheduler.
  * @param  None
  * @retval Không trả về.
  */
int main(void)
{
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4); /* FreeRTOS yêu cầu cả 4 bit là preemption */

    /* Phần cứng dùng chung; ngắt chỉ được bật trong task, sau khi scheduler chạy */
    tim2_cfg();
    uart_cfg();
    vTaskCommInitHardware();
    CommSeal_Init();

    /* Tạo các task linh kiện trước, vì task điều khiển dùng hàng đợi của chúng */
    prvCheck(xTaskAS608Create(2));
    prvCheck(xTaskKeypadCreate(3));
    prvCheck(xTaskServoCreate(3));
    prvCheck(xTaskBuzzerCreate(3));
    prvCheck(xTaskOledCreate(1));
    prvCheck(xTaskCommCreate(2));
    prvCheck(xTaskControlCreate(3));
    prvCheck(xTaskLedCreate(1));

    /* Bật watchdog, từ đây task LED phải nạp lại định kỳ */
    prvIwdgInit();
    vTaskStartScheduler();

    /* Chỉ đến đây khi không đủ heap để chạy scheduler */
    for (;;);
}

/**
  * @brief  Cấu hình watchdog độc lập với thời gian khoảng 4 giây.
  * @note   LSI khoảng 40 kHz / 64 = 625 Hz, đếm 2500 xung là khoảng 4 giây.
  * @param  None
  * @retval None
  */
static void prvIwdgInit(void)
{
    DBGMCU_Config(DBGMCU_IWDG_STOP, ENABLE); /* Dừng watchdog khi đang debug */
    IWDG_WriteAccessCmd(IWDG_WriteAccess_Enable);
    IWDG_SetPrescaler(IWDG_Prescaler_64);
    IWDG_SetReload(2500);
    IWDG_ReloadCounter();
    IWDG_Enable();
}

/**
  * @brief  FreeRTOS gọi khi hết heap: báo lỗi bằng LED nháy nhanh.
  * @param  None
  * @retval None
  */
void vApplicationMallocFailedHook(void)
{
    vTaskLedReportError();
}

/**
  * @brief  FreeRTOS gọi khi 1 task bị tràn stack: dừng để IWDG reset MCU.
  * @param  xTask: task bị tràn stack
  * @param  pcTaskName: tên của task.
  * @retval None
  */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;
    (void)pcTaskName;
    vTaskLedReportError();
    taskDISABLE_INTERRUPTS();
    for (;;);
}

/**
  * @brief  Báo lỗi bằng LED nếu tạo task không thành công.
  * @param  xResult: kết quả của hàm tạo task.
  * @retval None
  */
static void prvCheck(BaseType_t xResult)
{
    if (xResult != pdPASS) {
        vTaskLedReportError();
    }
}
