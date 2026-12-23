/**
  ******************************************************************************
  * @file    i2c.h
  * @brief   Khai báo driver I2C1 master (PB6 SCL, PB7 SDA), truyền bằng ngắt.
  *          Chỉ gọi từ task sau khi scheduler chạy, và sau tim2_cfg().
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef I2C_H
#define I2C_H

/* Includes ------------------------------------------------------------------*/
#include "stm32f10x.h"
#include "FreeRTOS.h"

/* Exported types ------------------------------------------------------------*/
/**
  * @brief  Kết quả của 1 giao dịch I2C
  */
typedef enum {
    I2C_OK = 0,     /*!< Gửi thành công */
    I2C_ERR_TIMEOUT /*!< Thiết bị không trả lời, NACK hoặc bus bị kẹt */
} I2C_Status;

/* Exported functions --------------------------------------------------------*/
void       i2c_init(uint32_t ulClockHz);

I2C_Status i2c_write(uint8_t ucAddr7, const uint8_t *pucData, uint16_t usLen);

void       i2c_recover(void);

#endif /* I2C_H */
