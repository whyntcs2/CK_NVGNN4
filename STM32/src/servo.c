#include "servo.h"

#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_tim.h"

#define SERVO_COUNTER_HZ        1000000U
#define SERVO_FRAME_PERIOD_US   20000U

void Servo_Init(void)
{
    GPIO_InitTypeDef gpio;
    TIM_TimeBaseInitTypeDef time_base;
    TIM_OCInitTypeDef output;
    RCC_ClocksTypeDef clocks;
    uint32_t timer_clock;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_TIM1, ENABLE);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin = GPIO_Pin_8;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(GPIOA, &gpio);

    RCC_GetClocksFreq(&clocks);
    timer_clock = clocks.PCLK2_Frequency;

    if (clocks.PCLK2_Frequency != clocks.HCLK_Frequency)
    {
        timer_clock *= 2U;
    }

    TIM_TimeBaseStructInit(&time_base);
    time_base.TIM_Prescaler = (uint16_t)((timer_clock / SERVO_COUNTER_HZ) - 1U);
    time_base.TIM_Period = SERVO_FRAME_PERIOD_US - 1U;
    time_base.TIM_CounterMode = TIM_CounterMode_Up;
    time_base.TIM_ClockDivision = TIM_CKD_DIV1;
    TIM_TimeBaseInit(TIM1, &time_base);

    TIM_OCStructInit(&output);
    output.TIM_OCMode = TIM_OCMode_PWM1;
    output.TIM_OutputState = TIM_OutputState_Enable;
    output.TIM_Pulse = SERVO_CLOSED_PULSE_US;
    output.TIM_OCPolarity = TIM_OCPolarity_High;
    TIM_OC1Init(TIM1, &output);

    TIM_OC1PreloadConfig(TIM1, TIM_OCPreload_Enable);
    TIM_ARRPreloadConfig(TIM1, ENABLE);

    TIM_CtrlPWMOutputs(TIM1, ENABLE);
    TIM_Cmd(TIM1, ENABLE);
}

void Servo_Open(void)
{
    TIM_SetCompare1(TIM1, SERVO_OPEN_PULSE_US);
}

void Servo_Close(void)
{
    TIM_SetCompare1(TIM1, SERVO_CLOSED_PULSE_US);
}
