/**
  ******************************************************************************
  * @file    oled.h
  * @brief   Khai báo driver OLED SSD1306 0,96 inch 128x64 qua I2C.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef OLED_H
#define OLED_H

/* Includes ------------------------------------------------------------------*/
#include "stm32f10x_conf.h"

/* Exported constants --------------------------------------------------------*/
#ifndef OLED_I2C_ADDRESS
#define OLED_I2C_ADDRESS 0x3CU /*!< Địa chỉ I2C 7 bit */
#endif

/* Exported functions --------------------------------------------------------*/
void oled_init(void);
void oled_clear(void);
void oled_write_line(uint8_t page, const char *text, uint8_t inverse);

#endif /* OLED_H */
