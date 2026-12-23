/**
  ******************************************************************************
  * @file    task_led.c
  * @brief   Task LED: nháy chậm là bình thường, nháy nhanh là có lỗi.
  *          Task này còn giám sát các task chính, chỉ nạp lại IWDG khi tất cả còn hoạt động.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "task_led.h"
#include "led.h"
#include "stm32f10x_iwdg.h"

/* Private define ------------------------------------------------------------*/
#define LED_TASK_STACK      128   /*!< Đơn vị word (4 byte) */
#define LED_OK_MS           500   /*!< Nửa chu kỳ nháy khi bình thường */
#define LED_ERROR_MS        100   /*!< Nửa chu kỳ nháy khi có lỗi */
#define LED_WDT_SLOTS       2U    /*!< Số task được giám sát */
#define LED_WDT_TIMEOUT_MS  2500U /*!< Task không báo trong thời gian này coi là bị treo */

/* Private variables ---------------------------------------------------------*/
static volatile BaseType_t xError = pdFALSE;         /*!< pdTRUE: đã có lỗi */
static volatile uint8_t    ucWatchMask = 0U;         /*!< Các task đang được giám sát */
static volatile TickType_t xBeatTick[LED_WDT_SLOTS]; /*!< Lần báo còn sống gần nhất */

/* Private function prototypes -----------------------------------------------*/
static void vTaskLed(void *pvParameters);

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Khởi tạo LED và tạo task.
  * @param  uxPriority: mức ưu tiên của task.
  * @retval pdPASS nếu thành công, giá trị khác nếu hết heap.
  */
BaseType_t xTaskLedCreate(UBaseType_t uxPriority)
{
    led_init();
    return xTaskCreate(vTaskLed, "LED", LED_TASK_STACK, NULL, uxPriority, NULL);
}

/**
  * @brief  Báo lỗi hệ thống, LED chuyển sang nháy nhanh.
  * @note   Gọi được cả khi scheduler chưa chạy.
  * @param  None
  * @retval None
  */
void vTaskLedReportError(void)
{
    xError = pdTRUE;
}

/**
  * @brief  Đăng ký giám sát task. Task gọi 1 lần trước vòng lặp chính.
  * @param  ucMask: bit của task: LED_WDT_CTRL hoặc LED_WDT_COMM.
  * @retval None
  */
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

/**
  * @brief  Task được giám sát báo vẫn còn hoạt động.
  * @param  ucMask: bit của task: LED_WDT_CTRL hoặc LED_WDT_COMM.
  * @retval None
  */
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

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Vòng lặp của task: kiểm tra các task, nạp lại IWDG và nháy LED.
  * @param  pvParameters: không sử dụng.
  * @retval None
  */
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

        /* Có task bị treo: không nạp lại IWDG để MCU tự reset */
        if (xHung == pdTRUE) {
            xError = pdTRUE;
        } else {
            IWDG_ReloadCounter();
        }
        led_toggle();
        vTaskDelay(((xError == pdTRUE) ? LED_ERROR_MS : LED_OK_MS) / portTICK_RATE_MS);
    }
}
