#ifndef LED_H
#define LED_H

/* LED PC13 tren Blue Pill (sang khi chan o muc 0 - thu vien tu dao, ben ngoai khong can nho).
 * Thu vien linh kien, khong dung FreeRTOS. Tach tu main.c (24/11). */

void led_init(void);        /* bat clock GPIOC, PC13 output push-pull, LED tat */
void led_on(void);
void led_off(void);
void led_toggle(void);

#endif /* LED_H */
