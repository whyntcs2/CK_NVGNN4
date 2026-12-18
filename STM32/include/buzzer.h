#ifndef BUZZER_H
#define BUZZER_H

#include "stm32f10x_conf.h"

#ifndef BUZZER_GPIO_PORT
#define BUZZER_GPIO_PORT       GPIOB
#define BUZZER_GPIO_CLK        RCC_APB2Periph_GPIOB
#define BUZZER_GPIO_PIN        GPIO_Pin_4
#endif

void buzzer_init(void);
void buzzer_idle(void);
void buzzer_access_granted(void);
void buzzer_access_denied(void);
void buzzer_enrollment(void);
void buzzer_security_warning(void);
void buzzer_process(void);

#define BUZZER_NO_DEADLINE     0xFFFFFFFFUL
uint32_t buzzer_ms_to_next(void);

#endif
