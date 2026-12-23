/**
  ******************************************************************************
  * @file    timer.c
  * @brief   TIM2 làm bộ đếm micro giây chạy tự do.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "timer.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_tim.h"

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Cấu hình TIM2 đếm lên liên tục, mỗi đơn vị 1 us.
  * @param  None
  * @retval None
  */
void tim2_cfg(void)
{
    TIM_TimeBaseInitTypeDef tim;

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2, ENABLE);

    tim.TIM_CounterMode   = TIM_CounterMode_Up;
    tim.TIM_Period        = 0xFFFF; /* Đếm hết 16 bit rồi quay về 0 */
    tim.TIM_Prescaler     = 72 - 1; /* 72 MHz / 72 = 1 MHz */
    tim.TIM_ClockDivision = TIM_CKD_DIV1;
    TIM_TimeBaseInit(TIM2, &tim);
    TIM_Cmd(TIM2, ENABLE);
}

/**
  * @brief  Đọc giá trị hiện tại của bộ đếm.
  * @param  None
  * @retval Thời gian tính bằng us, quay về 0 sau mỗi 65536 us.
  */
uint16_t timer_now_us(void)
{
    return (uint16_t)TIM_GetCounter(TIM2);
}
