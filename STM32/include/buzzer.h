/**
  ******************************************************************************
  * @file    buzzer.h
  * @brief   Khai báo thư viện còi (PB4, TIM3_CH1) phát các mẫu âm không chặn CPU.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef BUZZER_H
#define BUZZER_H

/* Includes ------------------------------------------------------------------*/
#include "stm32f10x_conf.h"

/* Exported constants --------------------------------------------------------*/
/* Chân còi. PB4 mặc định là chân JTAG, buzzer_init() sẽ tắt JTAG và giữ SWD */
#ifndef BUZZER_GPIO_PORT
#define BUZZER_GPIO_PORT       GPIOB
#define BUZZER_GPIO_CLK        RCC_APB2Periph_GPIOB
#define BUZZER_GPIO_PIN        GPIO_Pin_4
#endif

/* Exported functions --------------------------------------------------------*/
void buzzer_init(void);
void buzzer_idle(void);
void buzzer_access_granted(void);
void buzzer_access_denied(void);
void buzzer_enrollment(void);
void buzzer_security_warning(void);
void buzzer_process(void);

#define BUZZER_NO_DEADLINE     0xFFFFFFFFUL /*!< Còi đang im, không có mốc thời gian nào phải chờ */
uint32_t buzzer_ms_to_next(void);

#endif /* BUZZER_H */
