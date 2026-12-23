/**
  ******************************************************************************
  * @file    delay.h
  * @brief   Khai báo hàm trễ micro giây. Trong task, trễ mili giây dùng vTaskDelay().
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef DELAY_H
#define DELAY_H

/* Includes ------------------------------------------------------------------*/
#include "stm32f10x.h"

/* Exported functions --------------------------------------------------------*/
void delay_us(uint16_t us);

#endif /* DELAY_H */
