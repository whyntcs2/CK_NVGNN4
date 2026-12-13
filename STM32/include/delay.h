#ifndef DELAY_H
#define DELAY_H

#include "stm32f10x.h"

/* Cho ban vai micro giay theo TIM2. Can goi tim2_cfg() truoc khi dung.
 * Khong co delay_ms: trong task dung vTaskDelay() de nhuong CPU. */
void delay_us(uint16_t us);

#endif /* DELAY_H */
