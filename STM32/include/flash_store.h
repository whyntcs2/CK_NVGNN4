/**
  ******************************************************************************
  * @file    flash_store.h
  * @brief   Khai báo hàm lưu bảng PIN, cờ khóa và số lần sai PIN vào flash nội.
  *          Xóa 1 trang làm CPU dừng khoảng 20 ms: chỉ gọi khi AS608 đang tạm dừng.
  *          Chỉ task điều khiển được gọi các hàm này.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef FLASH_STORE_H
#define FLASH_STORE_H

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"
#include <stdint.h>

/* Exported constants --------------------------------------------------------*/
#define FLASH_STORE_MAX_PIN     32           /*!< Số người có PIN: ID 0..31 */
#define FLASH_STORE_PIN_LEN     4            /*!< Số chữ số của 1 PIN */
#define FLASH_STORE_PIN_EMPTY   ((char)0xFF) /*!< Ký tự đầu của ô chưa có PIN */

/* Kết quả của xFlashStoreLoadPins() */
#define FLASH_PIN_OK            1    /*!< Đọc được bảng PIN hợp lệ */
#define FLASH_PIN_VIRGIN        0    /*!< Flash còn trống, chưa lưu lần nào */
#define FLASH_PIN_CORRUPT       (-1) /*!< Có dữ liệu nhưng không hợp lệ */

/* Exported functions --------------------------------------------------------*/
BaseType_t xFlashStoreIsLocked(void);
BaseType_t xFlashStoreSetLocked(BaseType_t xLocked);

uint8_t    ucFlashStoreGetPinFails(void);
BaseType_t xFlashStoreSetPinFails(uint8_t ucCount);

BaseType_t xFlashStoreLoadPins(char pcPins[][FLASH_STORE_PIN_LEN]);
BaseType_t xFlashStoreSavePins(char pcPins[][FLASH_STORE_PIN_LEN]);

#endif /* FLASH_STORE_H */
