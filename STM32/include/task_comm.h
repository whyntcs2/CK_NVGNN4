/**
  ******************************************************************************
  * @file    task_comm.h
  * @brief   Khai báo task Comm: gửi log, nhận tên / lệnh / giờ và bắt tay OTA với ESP32.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef TASK_COMM_H
#define TASK_COMM_H

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"
#include "queue.h"
#include "comm_protocol.h"
#include "comm_pb.h"

/* Exported types ------------------------------------------------------------*/
/**
  * @brief  Sự kiện task Comm gửi cho task điều khiển
  */
typedef enum {
    COMM_EVT_LINK,        /*!< Có / mất kết nối với ESP32 */
    COMM_EVT_STATUS,      /*!< ESP32 báo trạng thái WiFi và MQTT */
    COMM_EVT_NAMES,       /*!< Có tên mới, value = ID */
    COMM_EVT_OTA_PREPARE, /*!< ESP32 xin nạp firmware, value = kích thước */
    COMM_EVT_OTA_ABORT,   /*!< Hủy cập nhật firmware */
    COMM_EVT_REJECT,      /*!< ESP32 từ chối log, value = COMM_REJECT_xxx */
    COMM_EVT_COMMAND,     /*!< Có lệnh từ xa hợp lệ */
    COMM_EVT_LOG_QUEUE    /*!< Hàng đợi log vừa đầy hoặc vừa hết đầy */
} Comm_EventType;

/**
  * @brief  Một phần tử của hàng đợi sự kiện
  */
typedef struct {
    Comm_EventType type;       /*!< Loại sự kiện */
    uint32_t value;            /*!< Giá trị chính, với lệnh từ xa là số thứ tự lệnh */
    uint16_t sequence;         /*!< Số thứ tự của khung UART liên quan */
    uint8_t link, wifi, cloud; /*!< 1: đang có kết nối tương ứng */
    uint8_t cmd;               /*!< Loại lệnh từ xa COMM_CMD_xxx */
    uint16_t user;             /*!< ID người dùng của lệnh từ xa */
} Comm_Event;

/* Exported functions --------------------------------------------------------*/
void vTaskCommInitHardware(void);
BaseType_t xTaskCommCreate(UBaseType_t priority);
BaseType_t xTaskCommLog(uint16_t user, uint8_t method, uint8_t result, uint8_t door, uint8_t reason);
BaseType_t xTaskCommGetEvent(Comm_Event *event, TickType_t wait);
QueueHandle_t xTaskCommEventQueue(void);
BaseType_t xTaskCommOtaRespond(uint16_t sequence, BaseType_t allow);
BaseType_t xTaskCommCommandResult(uint32_t counter, uint8_t status);
void vTaskCommSetDoor(uint8_t lock, TickType_t lock_end, uint8_t door_open, TickType_t door_end,
                      uint8_t sensor_ok, uint16_t fingerprints);
BaseType_t xTaskCommCopyName(uint16_t user, char *out, size_t capacity);
UBaseType_t uxTaskCommPendingLogs(void);
#endif /* TASK_COMM_H */
