/**
  ******************************************************************************
  * @file    task_servo.c
  * @brief   Task servo: mở cửa theo lệnh và tự đóng khi hết thời gian giữ.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "task_servo.h"
#include "servo.h"
#include "task.h"
#include "queue.h"

/* Private define ------------------------------------------------------------*/
#define SERVO_TASK_STACK        128 /*!< Đơn vị word (4 byte) */
#define SERVO_CMD_QUEUE_LEN     4   /*!< Số lệnh chờ tối đa */

/* Private variables ---------------------------------------------------------*/
static QueueHandle_t xServoQueue = NULL; /*!< Hàng đợi lệnh */

/* Private function prototypes -----------------------------------------------*/
static void vTaskServo(void *pvParameters);

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Khởi tạo servo ở vị trí đóng, tạo hàng đợi và task.
  * @param  uxPriority: mức ưu tiên của task.
  * @retval pdPASS nếu thành công, pdFAIL nếu hết heap.
  */
BaseType_t xTaskServoCreate(UBaseType_t uxPriority)
{
    Servo_Init();

    xServoQueue = xQueueCreate(SERVO_CMD_QUEUE_LEN, sizeof(Servo_Command));
    if (xServoQueue == NULL) {
        return pdFAIL;
    }
    return xTaskCreate(vTaskServo, "SERVO", SERVO_TASK_STACK, NULL, uxPriority, NULL);
}

/**
  * @brief  Gửi lệnh đóng / mở cửa.
  * @param  eCmd: SERVO_CMD_OPEN hoặc SERVO_CMD_CLOSE
  * @param  usHoldMs: thời gian giữ cửa mở (ms), 0: dùng giá trị mặc định
  * @param  xTicksToWait: thời gian chờ khi hàng đợi đầy.
  * @retval pdPASS nếu đã gửi, errQUEUE_FULL nếu hàng đợi đầy.
  */
BaseType_t xTaskServoSendCommand(Servo_CmdType eCmd, uint16_t usHoldMs, TickType_t xTicksToWait)
{
    Servo_Command xCmd;

    xCmd.eCmd     = eCmd;
    xCmd.usHoldMs = usHoldMs;
    return xQueueSendToBack(xServoQueue, &xCmd, xTicksToWait);
}

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Vòng lặp của task: chờ lệnh hoặc đến lúc tự đóng cửa.
  * @param  pvParameters: không sử dụng.
  * @retval None
  */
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
        xWait = portMAX_DELAY; /* Cửa đang đóng: chỉ chờ lệnh */

        if (xIsOpen == pdTRUE) {
            xElapsed = (TickType_t)(xTaskGetTickCount() - xOpenedAt);
            /* Hết thời gian giữ thì đóng, chưa hết thì chờ phần còn lại */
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
            /* Lệnh mở khi cửa đang mở sẽ tính lại thời gian giữ từ đầu */
            Servo_Open();
            xOpenedAt = xTaskGetTickCount();
            xIsOpen   = pdTRUE;
        } else if (xCmd.eCmd == SERVO_CMD_CLOSE) {
            Servo_Close();
            xIsOpen = pdFALSE;
        }
    }
}
