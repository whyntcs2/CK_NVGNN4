/**
  ******************************************************************************
  * @file    task_as608.h
  * @brief   Khai báo task AS608, task duy nhất được giao tiếp với cảm biến vân tay.
  *          Task khác gửi lệnh qua hàng đợi lệnh và nhận kết quả qua hàng đợi sự kiện.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef TASK_AS608_H
#define TASK_AS608_H

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"
#include "queue.h"
#include <stdint.h>

/* Exported constants --------------------------------------------------------*/
#define AS608_MAX_ID        300U                       /*!< ID hợp lệ: 0..299 */
#define AS608_INDEX_BYTES   ((AS608_MAX_ID + 7U) / 8U) /*!< Số byte của mảng bit danh sách ID */

/* Exported types ------------------------------------------------------------*/
/**
  * @brief  Lệnh gửi cho task AS608
  */
typedef enum {
    AS608_CMD_PAUSE = 0, /*!< Dừng quét vân tay */
    AS608_CMD_RESUME,    /*!< Quét trở lại */
    AS608_CMD_ENROLL,    /*!< Đăng ký vân tay mới vào ID trống đầu tiên */
    AS608_CMD_CANCEL,    /*!< Hủy lệnh đang chạy */
    AS608_CMD_REENROLL,  /*!< Đăng ký lại vân tay, giữ nguyên ID (usId) */
    AS608_CMD_DELETE_ID, /*!< Xóa vân tay của ID (usId) */
    AS608_CMD_LOOKUP,    /*!< Tra ngón tay này thuộc ID nào, không mở cửa */
    AS608_CMD_READ_INDEX /*!< Đọc danh sách ID đang có vân tay */
} AS608_CmdType;

/**
  * @brief  Một phần tử của hàng đợi lệnh
  */
typedef struct {
    AS608_CmdType eCmd; /*!< Loại lệnh */
    uint16_t      usId; /*!< ID đi kèm lệnh, lệnh không cần ID thì để 0 */
} AS608_Command;

/**
  * @brief  Sự kiện task AS608 gửi ra
  */
typedef enum {
    AS608_EVT_READY = 0,     /*!< Module sẵn sàng, usId = số mẫu đang lưu */
    AS608_EVT_ERROR,         /*!< Lỗi, usValue = mã lỗi (0xFF: mất giao tiếp) */
    AS608_EVT_MATCH,         /*!< Nhận ra vân tay, usId = ID, usValue = điểm */
    AS608_EVT_NO_MATCH,      /*!< Vân tay không có trong thư viện */
    AS608_EVT_BAD_IMAGE,     /*!< Ảnh xấu, cần đặt lại tay */
    AS608_EVT_PAUSED,        /*!< Đã dừng quét */
    AS608_EVT_RESUMED,       /*!< Đã quét trở lại */
    AS608_EVT_ENROLL_STEP,   /*!< Bước đăng ký, usValue = AS608_EnrollStep */
    AS608_EVT_ENROLL_OK,     /*!< Đăng ký xong, usId = ID đã lưu */
    AS608_EVT_ENROLL_FAIL,   /*!< Đăng ký hỏng, usValue = AS608_FailReason */
    AS608_EVT_DUPLICATE,     /*!< Ngón tay đã được đăng ký, usId = ID đang giữ */
    AS608_EVT_CANCELLED,     /*!< Lệnh đang chạy đã bị hủy */
    AS608_EVT_DELETED,       /*!< Đã xóa, usId = ID vừa xóa */
    AS608_EVT_LOOKUP_RESULT, /*!< Kết quả tra, usId = ID, usValue = điểm */
    AS608_EVT_NOT_FOUND,     /*!< Tra: không có trong thư viện */
    AS608_EVT_TIMEOUT,       /*!< Tra: hết giờ mà không đặt tay */
    AS608_EVT_INDEX_READY    /*!< Đọc xong danh sách ID, usId = số ID có vân tay */
} AS608_EventType;

/**
  * @brief  Bước đăng ký, dùng để nhắc người dùng trên OLED
  */
typedef enum {
    AS608_STEP_PLACE_1 = 0, /*!< Đặt tay lần 1 */
    AS608_STEP_REMOVE,      /*!< Nhấc tay ra */
    AS608_STEP_PLACE_2      /*!< Đặt lại đúng ngón đó */
} AS608_EnrollStep;

/**
  * @brief  Lý do đăng ký thất bại
  */
typedef enum {
    AS608_FAIL_TIMEOUT = 0, /*!< Hết giờ chờ đặt hoặc nhấc tay */
    AS608_FAIL_MISMATCH,    /*!< 2 lần đặt không cùng 1 ngón */
    AS608_FAIL_FULL,        /*!< Thư viện đã đầy */
    AS608_FAIL_FLASH,       /*!< Module ghi flash bị lỗi */
    AS608_FAIL_COMM,        /*!< Lỗi giao tiếp */
    AS608_FAIL_INVALID_ID   /*!< ID vượt quá dung lượng */
} AS608_FailReason;

/**
  * @brief  Một phần tử của hàng đợi sự kiện
  */
typedef struct {
    AS608_EventType eType;   /*!< Loại sự kiện */
    uint16_t        usId;    /*!< ID hoặc số lượng, tùy loại sự kiện */
    uint16_t        usValue; /*!< Giá trị kèm theo, tùy loại sự kiện */
} AS608_Event;

/* Exported functions --------------------------------------------------------*/
BaseType_t xTaskAS608Create(UBaseType_t uxPriority);

BaseType_t xTaskAS608SendCommand(AS608_CmdType eCmd, uint16_t usId, TickType_t xTicksToWait);

BaseType_t xTaskAS608GetEvent(AS608_Event *pxEvent, TickType_t xTicksToWait);

QueueHandle_t xTaskAS608EventQueue(void);

BaseType_t xTaskAS608HasId(uint16_t usId);

#endif /* TASK_AS608_H */
