/**
  ******************************************************************************
  * @file    display.h
  * @brief   Khai báo phần hiển thị trên OLED 0,42 inch 72x40 của board ESP32-C3.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef DISPLAY_H
#define DISPLAY_H

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>

/* Exported functions --------------------------------------------------------*/
void display_init(void);

void display_update(uint8_t wifi, uint8_t stm, uint8_t cloud, uint32_t epoch, uint16_t pending,
                    const char *pcIp);

void display_ota(const char *pcStage, uint8_t ucPercent);

#endif /* DISPLAY_H */
