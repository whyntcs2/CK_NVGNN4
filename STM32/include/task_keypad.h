/**
  ******************************************************************************
  * @file    task_keypad.h
  * @brief   Khai báo task quét bàn phím, chống dội và đưa phím vào hàng đợi.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef TASK_KEYPAD_H
#define TASK_KEYPAD_H

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"
#include "queue.h"

/* Exported constants --------------------------------------------------------*/
#define KEYPAD_KEY_MENU     'D' /*!< Phím vào menu quản lý */

/* Exported functions --------------------------------------------------------*/
BaseType_t xTaskKeypadCreate(UBaseType_t uxPriority);

BaseType_t xTaskKeypadGetKey(char *pcKey, TickType_t xTicksToWait);

QueueHandle_t xTaskKeypadQueue(void);

#endif /* TASK_KEYPAD_H */
