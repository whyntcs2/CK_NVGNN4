/**
  ******************************************************************************
  * @file    task_led.h
  * @brief   Khai báo task LED: nháy LED báo trạng thái và giám sát các task chính
  *          để nạp lại watchdog IWDG.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef TASK_LED_H
#define TASK_LED_H

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"
#include "task.h"

/* Exported constants --------------------------------------------------------*/
#define LED_WDT_CTRL        (1U << 0) /*!< Bit giám sát của task điều khiển */
#define LED_WDT_COMM        (1U << 1) /*!< Bit giám sát của task Comm */

/* Exported functions --------------------------------------------------------*/
BaseType_t xTaskLedCreate(UBaseType_t uxPriority);

void       vTaskLedReportError(void);

void       vTaskLedWatch(uint8_t ucMask);
void       vTaskLedHeartbeat(uint8_t ucMask);

#endif /* TASK_LED_H */
