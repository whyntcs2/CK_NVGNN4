#ifndef I2C_H
#define I2C_H

/* Thu vien I2C1 master (PB6 SCL, PB7 SDA), truyen bang ngat. Tach tu oled.c (24/11).
 * Hien chi task OLED dung bus nay (gatekeeper) nen khong can mutex;
 * neu sau nay co them task khac dung I2C thi bao bang mutex hoac gom ve 1 gatekeeper.
 * Chi goi tu task, sau khi scheduler chay. Can goi tim2_cfg() truoc (delay_us luc go ket bus). */

#include "stm32f10x.h"
#include "FreeRTOS.h"

typedef enum {
    I2C_OK = 0,
    I2C_ERR_TIMEOUT         /* thiet bi khong tra loi / NACK / bus ket */
} I2C_Status;

/* Go ket bus (toi da 9 xung SCL + STOP), cau hinh I2C1 va ngat. ulClockHz: 100000 hoac 400000 */
void       i2c_init(uint32_t ulClockHz);

/* 1 giao dich ghi tron: START + dia chi 7 bit + usLen byte + STOP.
 * Task goi Blocked cho toi khi ISR gui xong (pucData phai con song toi khi ham tra ve). */
I2C_Status i2c_write(uint8_t ucAddr7, const uint8_t *pucData, uint16_t usLen);

/* Sau khi loi: go ket bus + khoi dong lai I2C1. Khong gui gi cho thiet bi
 * (vd SSD1306 van giu noi dung man hinh) */
void       i2c_recover(void);

#endif /* I2C_H */
