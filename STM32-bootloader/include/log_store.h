/**
  ******************************************************************************
  * @file    log_store.h
  * @brief   Khai báo hàng đợi log lưu trong LittleFS, không mất khi mất điện.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef LOG_STORE_H
#define LOG_STORE_H

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>
#include "comm_protocol.h"

/* Exported constants --------------------------------------------------------*/
#define LOG_DATA_MAX    COMM_LOG_SEAL_MAX /*!< Kích thước lớn nhất của 1 log đã mã hóa */

/* Exported types ------------------------------------------------------------*/
/**
  * @brief  Một bản ghi trong file hàng đợi, kích thước cố định
  */
typedef struct {
    uint8_t  len;                /*!< Số byte có nghĩa trong data */
    uint8_t  data[LOG_DATA_MAX]; /*!< Log đã mã hóa, giữ nguyên như STM32 gửi */
    uint8_t  reserved[3];        /*!< Đệm để rx_epoch căn hàng 4 byte */
    uint32_t rx_epoch;           /*!< Giờ ESP32 nhận log, 0: chưa có giờ */
} StoredLog;

/* Exported functions --------------------------------------------------------*/
int      log_store_init(void);
uint16_t log_store_count(void);
int      log_store_append(const uint8_t *data, uint8_t len, uint32_t rx_epoch);
uint16_t log_store_peek(StoredLog *out, uint16_t max);
void     log_store_drop(uint16_t count);

int      log_store_seen(uint32_t device, uint64_t event);
void     log_store_mark_seen(uint32_t device, uint64_t event);

#endif /* LOG_STORE_H */
