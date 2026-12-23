/**
  ******************************************************************************
  * @file    delay.c
  * @brief   Hàm trễ micro giây dựa trên bộ đếm TIM2.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "delay.h"
#include "timer.h"

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Chờ bận một số micro giây.
  * @note   Phải gọi tim2_cfg() trước.
  * @param  us: thời gian chờ, đơn vị us, tối đa 65535.
  * @retval None
  */
void delay_us(uint16_t us)
{
    uint16_t start = timer_now_us();
    /* Phép trừ 16 bit không dấu vẫn đúng khi bộ đếm tràn */
    while ((uint16_t)(timer_now_us() - start) < us) {}
}
