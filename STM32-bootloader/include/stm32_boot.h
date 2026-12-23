/**
  ******************************************************************************
  * @file    stm32_boot.h
  * @brief   Khai báo phần nạp firmware vào STM32 qua bootloader UART có sẵn của ST.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef STM32_BOOT_H
#define STM32_BOOT_H

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>

/* Exported constants --------------------------------------------------------*/
#define BOOT_OK             0 /*!< Thành công */
#define BOOT_ERR_SYNC       1 /*!< Không vào được bootloader */
#define BOOT_ERR_ID         2 /*!< Sai loại chip */
#define BOOT_ERR_CMD        3 /*!< Bootloader không có lệnh xóa */
#define BOOT_ERR_ERASE      4 /*!< Lỗi xóa flash */
#define BOOT_ERR_WRITE      5 /*!< Lỗi ghi flash */
#define BOOT_ERR_VERIFY     6 /*!< Đọc lại không khớp */
#define BOOT_ERR_SIZE       7 /*!< Kích thước hoặc file firmware không hợp lệ */

/* Exported types ------------------------------------------------------------*/
/* Hàm báo tiến độ: phần trăm hoàn thành và tên bước đang làm */
typedef void (*BootProgress)(uint8_t ucPercent, const char *pcStage);

/* Exported functions --------------------------------------------------------*/
void        boot_init(void);
int         boot_flash(const char *pcFilePath, uint32_t ulLen, BootProgress pfProgress);
void        boot_run_app(void);
const char *boot_error_text(int iErr);

#endif /* STM32_BOOT_H */
