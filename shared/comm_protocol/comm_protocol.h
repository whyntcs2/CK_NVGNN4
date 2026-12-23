/**
  ******************************************************************************
  * @file    comm_protocol.h
  * @brief   Khai báo giao thức UART giữa STM32 và ESP32 (dùng chung cho cả 2 project).
  *          Bố cục 1 khung, số nhiều byte theo thứ tự little-endian:
  *            A5 5A | version (1) | type (1) | length (2) | sequence (2) | payload | CRC16 (2)
  *          File này không phụ thuộc SPL, FreeRTOS hay Arduino.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef COMM_PROTOCOL_H
#define COMM_PROTOCOL_H

/* Includes ------------------------------------------------------------------*/
#include <stddef.h>
#include <stdint.h>

/* Exported constants --------------------------------------------------------*/
#define COMM_PAYLOAD_MAX 192U                     /*!< Số byte payload lớn nhất của 1 khung */
#define COMM_FRAME_MAX   (COMM_PAYLOAD_MAX + 10U) /*!< Cộng thêm 8 byte header và 2 byte CRC */
#define COMM_LOG_SEAL_MAX 96U                     /*!< Kích thước lớn nhất của 1 log đã mã hóa */
#define COMM_USER_MAX    32U                      /*!< Số ID có tên: 0..31, bằng số ô PIN */
#define COMM_NAME_MAX    21U                      /*!< Số ký tự của tên, vừa đúng 1 dòng OLED */

/* Mã lỗi đi kèm khung COMM_REJECT */
#define COMM_REJECT_BAD_DATA    1U /*!< Log sai định dạng, gửi lại cũng vô ích */
#define COMM_REJECT_FULL        2U /*!< Hàng đợi log của ESP32 đã đầy */
#define COMM_REJECT_STORE_ERROR 3U /*!< ESP32 ghi LittleFS bị lỗi */

/* Exported types ------------------------------------------------------------*/
/**
  * @brief  Loại khung (trường type). Số 7 và 9 thuộc bản cũ, không dùng lại.
  */
typedef enum {
    /* STM32 -> ESP32: HELLO (nhịp tim, kèm version), LOG.
       ESP32 -> STM32: ACK_STORED (đã lưu log), REJECT (từ chối log) */
    COMM_HELLO = 1, COMM_LOG = 2, COMM_ACK_STORED = 3, COMM_REJECT = 4,
    /* ESP32 -> STM32: trạng thái WiFi/MQTT, giờ UTC, tên người dùng (mã hóa) */
    COMM_STATUS = 5, COMM_TIME = 6, COMM_USER = 8,
    /* Bắt tay trước khi nạp firmware; ABORT dùng được cho cả 2 chiều */
    COMM_OTA_PREPARE = 10, COMM_OTA_READY = 11, COMM_OTA_ABORT = 12,
    COMM_CMD = 13,        /*!< ESP32 -> STM32: lệnh từ xa của Edge (mã hóa) */
    COMM_CMD_RESULT = 14, /*!< STM32 -> ESP32: kết quả của lệnh từ xa (mã hóa) */
    COMM_LOCK_STATUS = 15 /*!< STM32 -> ESP32: trạng thái khóa và cửa (mã hóa) */
} Comm_Message;

/**
  * @brief  Một khung sau khi giải mã (không gồm A5 5A, version và CRC)
  */
typedef struct {
    uint8_t type;                      /*!< Loại khung, là 1 giá trị của Comm_Message */
    uint16_t sequence;                 /*!< Số thứ tự, dùng để ghép ACK với khung đã gửi */
    uint16_t length;                   /*!< Số byte có nghĩa trong payload */
    uint8_t payload[COMM_PAYLOAD_MAX]; /*!< Nội dung của khung */
} Comm_Frame;

/**
  * @brief  Một bản ghi sự kiện ra vào
  */
typedef struct {
    uint32_t device;      /*!< ID của khóa cửa */
    uint64_t event;       /*!< ID sự kiện: 32 bit cao là boot ID, 32 bit thấp là bộ đếm */
    uint32_t epoch;       /*!< Giờ UTC (giây), bằng 0 nếu chưa có giờ */
    uint16_t user;        /*!< ID người dùng, 0xFFFF: không xác định */
    uint8_t method;       /*!< 1: vân tay, 2: PIN, 3: hệ thống */
    uint8_t result;       /*!< 0: sai, 1: đúng, 2: cảnh báo */
    uint8_t door;         /*!< 0: lệnh đóng, 1: lệnh mở, 2: chưa rõ */
    uint8_t reason;       /*!< Mã lý do LOG_R_xxx (ctrl_internal.h) */
    uint8_t time_quality; /*!< 0: chưa đồng bộ giờ, 1: đã đồng bộ */
} Comm_Log;

/**
  * @brief  Bộ đệm gom byte UART để tìm khung
  */
typedef struct {
    uint8_t bytes[COMM_FRAME_MAX]; /*!< Các byte đã nhận, chưa xử lý */
    uint16_t used;                 /*!< Số byte đang có trong bộ đệm */
} Comm_Parser;

#ifdef __cplusplus
extern "C" {
#endif

/* Exported functions --------------------------------------------------------*/
void Comm_PutLe(uint8_t *out, uint64_t value, size_t bytes);
uint64_t Comm_GetLe(const uint8_t *in, size_t bytes);
uint16_t Comm_Crc16(const uint8_t *data, size_t length);
uint32_t Comm_Crc32Update(uint32_t crc, const uint8_t *data, size_t length);
size_t Comm_Encode(const Comm_Frame *frame, uint8_t *out, size_t capacity);
void Comm_ParserFeed(Comm_Parser *parser, uint8_t byte);
int Comm_ParserNext(Comm_Parser *parser, Comm_Frame *frame);
#ifdef __cplusplus
}
#endif
#endif /* COMM_PROTOCOL_H */
