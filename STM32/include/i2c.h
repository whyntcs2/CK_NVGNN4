#ifndef I2C_H
#define I2C_H

#include "stm32f10x.h"
#include "FreeRTOS.h"

typedef enum {
    I2C_OK = 0,
    I2C_ERR_TIMEOUT
} I2C_Status;

void       i2c_init(uint32_t ulClockHz);

I2C_Status i2c_write(uint8_t ucAddr7, const uint8_t *pucData, uint16_t usLen);

void       i2c_recover(void);

#endif
