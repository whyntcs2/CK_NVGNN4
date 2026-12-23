/**
  ******************************************************************************
  * @file    task_keypad.c
  * @brief   Task bàn phím: quét định kỳ, chống dội và gửi mỗi lần bấm 1 phím.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "task_keypad.h"
#include "keypad.h"
#include "task.h"
#include "queue.h"

/* Private define ------------------------------------------------------------*/
#define KEYPAD_TASK_STACK       128 /*!< Đơn vị word (4 byte) */
#define KEYPAD_QUEUE_LEN        8   /*!< Số phím chờ tối đa */
#define KEYPAD_SCAN_MS          20  /*!< Chu kỳ quét */
#define KEYPAD_DEBOUNCE_MS      30  /*!< Phím phải giữ nguyên bao lâu mới được nhận */

/* Private variables ---------------------------------------------------------*/
static QueueHandle_t xKeyQueue = NULL; /*!< Hàng đợi phím đã chống dội */

/* Private function prototypes -----------------------------------------------*/
static void vTaskKeypad(void *pvParameters);

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Khởi tạo bàn phím, tạo hàng đợi và task.
  * @param  uxPriority: mức ưu tiên của task.
  * @retval pdPASS nếu thành công, pdFAIL nếu hết heap.
  */
BaseType_t xTaskKeypadCreate(UBaseType_t uxPriority)
{
    Keypad_Init();

    xKeyQueue = xQueueCreate(KEYPAD_QUEUE_LEN, sizeof(char));
    if (xKeyQueue == NULL) {
        return pdFAIL;
    }
    return xTaskCreate(vTaskKeypad, "KEYPAD", KEYPAD_TASK_STACK, NULL, uxPriority, NULL);
}

/**
  * @brief  Lấy 1 phím từ hàng đợi.
  * @param  pcKey: nơi ghi phím
  * @param  xTicksToWait: thời gian chờ tối đa.
  * @retval pdPASS nếu có phím, pdFAIL nếu hết giờ.
  */
BaseType_t xTaskKeypadGetKey(char *pcKey, TickType_t xTicksToWait)
{
    return xQueueReceive(xKeyQueue, pcKey, xTicksToWait);
}

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Vòng lặp của task: quét và chống dội.
  * @param  pvParameters: không sử dụng.
  * @retval None
  */
static void vTaskKeypad(void *pvParameters)
{
    char       cRaw;
    char       cCandidate = 0;
    BaseType_t xArmed     = pdTRUE; /* pdTRUE: đã nhả phím, được nhận phím mới */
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

        /* Bấm nhiều phím: bỏ qua đến khi nhả hết */
        if (cRaw == KEYPAD_MULTIPLE_KEYS) {
            xArmed          = pdFALSE;
            cCandidate      = cRaw;
            xCandidateSince = xNow;
        } else {
            /* Phím thay đổi: tính lại thời gian chống dội */
            if (cRaw != cCandidate) {
                cCandidate      = cRaw;
                xCandidateSince = xNow;
            }

            /* Phím đã ổn định: giữ phím lâu cũng chỉ gửi 1 lần */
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

/**
  * @brief  Lấy hàng đợi phím để đưa vào Queue Set.
  * @param  None
  * @retval Hàng đợi phím, NULL nếu chưa tạo task.
  */
QueueHandle_t xTaskKeypadQueue(void)
{
    return xKeyQueue;
}
