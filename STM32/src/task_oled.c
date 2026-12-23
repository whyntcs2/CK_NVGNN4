/**
  ******************************************************************************
  * @file    task_oled.c
  * @brief   Task OLED: nhận từng dòng chữ qua hàng đợi và vẽ lên màn hình.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "task_oled.h"
#include "oled.h"
#include "task.h"
#include "queue.h"

/* Private define ------------------------------------------------------------*/
#define OLED_TASK_STACK         128 /*!< Đơn vị word (4 byte) */
#define OLED_QUEUE_LEN          8   /*!< Số dòng chờ vẽ tối đa */
#define OLED_BOOT_DELAY_MS      100 /*!< Chờ OLED ổn định nguồn */

/* Private variables ---------------------------------------------------------*/
static QueueHandle_t xOledQueue = NULL; /*!< Hàng đợi dòng cần vẽ */

/* Private function prototypes -----------------------------------------------*/
static void vTaskOled(void *pvParameters);

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Tạo hàng đợi và task OLED.
  * @param  uxPriority: mức ưu tiên của task.
  * @retval pdPASS nếu thành công, pdFAIL nếu hết heap.
  */
BaseType_t xTaskOledCreate(UBaseType_t uxPriority)
{
    xOledQueue = xQueueCreate(OLED_QUEUE_LEN, sizeof(Oled_Message));
    if (xOledQueue == NULL) {
        return pdFAIL;
    }
    return xTaskCreate(vTaskOled, "OLED", OLED_TASK_STACK, NULL, uxPriority, NULL);
}

/**
  * @brief  Yêu cầu vẽ 1 dòng chữ. Nội dung được chép nên bên gọi có thể dùng lại bộ đệm.
  * @param  ucLine: dòng từ 0 đến 7
  * @param  ucInverse: 1: chữ tối trên nền sáng
  * @param  pcText: chuỗi cần vẽ, phần quá 21 ký tự bị cắt
  * @param  xTicksToWait: thời gian chờ khi hàng đợi đầy.
  * @retval pdPASS nếu đã gửi, giá trị khác nếu sai dòng hoặc hàng đợi đầy.
  */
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

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Vòng lặp của task: chờ yêu cầu rồi vẽ từng dòng.
  * @param  pvParameters: không sử dụng.
  * @retval None
  */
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
