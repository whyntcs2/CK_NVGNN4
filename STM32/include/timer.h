/**
  ******************************************************************************
  * @file    timer.h
  * @brief   Khai báo bộ đếm micro giây dùng TIM2.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef TIMER_H
#define TIMER_H

/* Includes ------------------------------------------------------------------*/
#include "stm32f10x.h"

/* Exported functions --------------------------------------------------------*/
void     tim2_cfg(void);

uint16_t timer_now_us(void);

#endif /* TIMER_H */
