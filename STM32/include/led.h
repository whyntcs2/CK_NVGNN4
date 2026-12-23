/**
  ******************************************************************************
  * @file    led.h
  * @brief   Khai báo driver LED PC13 trên board Blue Pill (sáng ở mức 0).
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef LED_H
#define LED_H

/* Exported functions --------------------------------------------------------*/
void led_init(void);
void led_off(void);
void led_toggle(void);

#endif /* LED_H */
