/**
  ******************************************************************************
  * @file    ota.h
  * @brief   Khai báo phần nạp firmware STM32 qua trang web của ESP32.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef OTA_H
#define OTA_H

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>
#include <stddef.h>

/* Exported constants --------------------------------------------------------*/
#define OTA_ST_IDLE         0U /*!< Chưa có phiên nạp nào */
#define OTA_ST_HANDSHAKE    1U /*!< Đang chờ STM32 đồng ý */
#define OTA_ST_FLASHING     2U /*!< Đang nạp qua bootloader */
#define OTA_ST_DONE         3U /*!< Nạp thành công */
#define OTA_ST_FAIL         4U /*!< Nạp thất bại hoặc bị từ chối */

/* Exported functions --------------------------------------------------------*/
void    ota_init(void);
void    ota_poll(void);
uint8_t ota_uart_busy(void);

int     ota_screen(char *pcStage, size_t uxCap, uint8_t *pucPercent);

#endif /* OTA_H */
