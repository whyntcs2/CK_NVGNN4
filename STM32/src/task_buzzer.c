/**
  ******************************************************************************
  * @file    task_buzzer.c
  * @brief   Task còi: nhận yêu cầu qua hàng đợi và phát mẫu âm theo thời gian.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "task_buzzer.h"
#include "buzzer.h"
#include "task.h"
#include "queue.h"

/* Private define ------------------------------------------------------------*/
#define BUZZER_TASK_STACK       128 /*!< Đơn vị word (4 byte) */
#define BUZZER_QUEUE_LEN        4   /*!< Số yêu cầu chờ tối đa */

/* Private variables ---------------------------------------------------------*/
volatile uint32_t g_ms_ticks = 0; /*!< Thời gian hệ thống (ms) cho buzzer.c */

static QueueHandle_t xBuzzerQueue = NULL; /*!< Hàng đợi âm cần phát */

/* Private function prototypes -----------------------------------------------*/
static void vTaskBuzzer(void *pvParameters);
static void prvUpdateMs(void);
static void prvStartSound(Buzzer_Sound eSound);

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Khởi tạo còi, tạo hàng đợi và task.
  * @param  uxPriority: mức ưu tiên của task.
  * @retval pdPASS nếu thành công, pdFAIL nếu hết heap.
  */
BaseType_t xTaskBuzzerCreate(UBaseType_t uxPriority)
{
    buzzer_init();

    xBuzzerQueue = xQueueCreate(BUZZER_QUEUE_LEN, sizeof(Buzzer_Sound));
    if (xBuzzerQueue == NULL) {
        return pdFAIL;
    }
    return xTaskCreate(vTaskBuzzer, "BUZZER", BUZZER_TASK_STACK, NULL, uxPriority, NULL);
}

/**
  * @brief  Yêu cầu phát 1 âm, thay cho âm đang phát.
  * @param  eSound: âm cần phát BUZZER_SOUND_xxx
  * @param  xTicksToWait: thời gian chờ khi hàng đợi đầy.
  * @retval pdPASS nếu đã gửi, errQUEUE_FULL nếu hàng đợi đầy.
  */
BaseType_t xTaskBuzzerPlay(Buzzer_Sound eSound, TickType_t xTicksToWait)
{
    return xQueueSendToBack(xBuzzerQueue, &eSound, xTicksToWait);
}

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Vòng lặp của task: chờ yêu cầu mới hoặc đến lúc chuyển tiếng.
  * @param  pvParameters: không sử dụng.
  * @retval None
  */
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
        /* Còi im thì chờ vô hạn, đang kêu thì chờ đến mốc kế tiếp (làm tròn lên tick) */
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

/**
  * @brief  Cập nhật g_ms_ticks theo bộ đếm tick của FreeRTOS.
  * @param  None
  * @retval None
  */
static void prvUpdateMs(void)
{
    g_ms_ticks = (uint32_t)xTaskGetTickCount() * (uint32_t)portTICK_RATE_MS;
}

/**
  * @brief  Bắt đầu phát mẫu âm tương ứng.
  * @param  eSound: âm cần phát.
  * @retval None
  */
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
