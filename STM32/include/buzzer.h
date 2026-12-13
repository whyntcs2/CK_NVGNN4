#ifndef BUZZER_H
#define BUZZER_H

#include "stm32f10x_conf.h"

/* PB4 is JTDO by default; buzzer_init disables JTAG and keeps SWD enabled. */
#ifndef BUZZER_GPIO_PORT
#define BUZZER_GPIO_PORT       GPIOB
#define BUZZER_GPIO_CLK        RCC_APB2Periph_GPIOB
#define BUZZER_GPIO_PIN        GPIO_Pin_4
#endif

typedef enum {
    BUZZER_IDLE = 0,
    BUZZER_ACCESS_GRANTED,
    BUZZER_ACCESS_DENIED,
    BUZZER_ENROLLMENT,
    BUZZER_SECURITY_WARNING
} BuzzerState;

void buzzer_init(void);
void buzzer_idle(void);
void buzzer_access_granted(void);
void buzzer_access_denied(void);
void buzzer_enrollment(void);
void buzzer_security_warning(void);
void buzzer_set_state(BuzzerState state);
/* Advance the beep pattern when its current phase deadline has passed. */
void buzzer_process(void);

#define BUZZER_NO_DEADLINE     0xFFFFFFFFUL
/* ms left until buzzer_process() has work to do; BUZZER_NO_DEADLINE when silent. */
uint32_t buzzer_ms_to_next(void);

#endif /* BUZZER_H */
