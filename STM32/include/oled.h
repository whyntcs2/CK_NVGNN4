#ifndef OLED_H
#define OLED_H

#include "stm32f10x_conf.h"

#ifndef OLED_I2C_ADDRESS
#define OLED_I2C_ADDRESS 0x3CU
#endif

void oled_init(void);
void oled_clear(void);
void oled_write_line(uint8_t page, const char *text, uint8_t inverse);

#endif