/**
  ******************************************************************************
  * @file    task_oled.h
  * @brief   Khai báo task OLED, task duy nhất được vẽ lên màn hình.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef TASK_OLED_H
#define TASK_OLED_H

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"
#include <stdint.h>

/* Exported constants --------------------------------------------------------*/
#define OLED_LINES      8  /*!< Số dòng chữ trên màn hình */
#define OLED_LINE_LEN   21 /*!< Số ký tự của 1 dòng */

/* Exported types ------------------------------------------------------------*/
/**
  * @brief  Yêu cầu vẽ 1 dòng
  */
typedef struct {
    uint8_t ucLine;                   /*!< Dòng cần vẽ: 0..7 */
    uint8_t ucInverse;                /*!< 1: chữ tối trên nền sáng */
    char    cText[OLED_LINE_LEN + 1]; /*!< Nội dung, kết thúc bằng '\0' */
} Oled_Message;

/* Exported functions --------------------------------------------------------*/
BaseType_t xTaskOledCreate(UBaseType_t uxPriority);

BaseType_t xTaskOledPrint(uint8_t ucLine, uint8_t ucInverse, const char *pcText, TickType_t xTicksToWait);

#endif /* TASK_OLED_H */
