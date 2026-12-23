/**
  ******************************************************************************
  * @file    comm_config.h
  * @brief   Cấu hình phần giao tiếp với ESP32: ID thiết bị, version, hàng đợi, timeout.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef COMM_CONFIG_H
#define COMM_CONFIG_H

/* Exported constants --------------------------------------------------------*/
#define COMM_DEVICE_ID          1UL             /*!< ID của khóa cửa, có trong IV và mọi bản tin */
#define COMM_FIRMWARE_VERSION   6UL             /*!< Version firmware, báo cho ESP32 qua HELLO */
#define COMM_TASK_STACK         384U            /*!< Stack của task Comm, đơn vị word (4 byte) */
#define COMM_LOG_QUEUE_LEN      12U             /*!< Số log chờ ACK giữ trong RAM */
#define COMM_EVENT_QUEUE_LEN    6U              /*!< Số sự kiện chờ task điều khiển xử lý */
#define COMM_ACK_MS             1000UL          /*!< Thời gian chờ ACK của 3 lần gửi đầu */
#define COMM_RETRY_SLOW_MS      5000UL          /*!< Thời gian giữa các lần gửi lại sau đó */
#define COMM_HEARTBEAT_MS       2000UL          /*!< Chu kỳ gửi HELLO */
#define COMM_LINK_TIMEOUT_MS    6000UL          /*!< Không nhận được khung nào: coi là mất kết nối */
#define COMM_OTA_HOLD_MS        30000UL         /*!< Thời gian im lặng tối đa chờ ESP32 bắt đầu nạp */
#define COMM_OTA_MAIN_MS        12000UL         /*!< Thời gian tối đa chờ task điều khiển đồng ý OTA */
#define COMM_APP_BYTES          (59UL * 1024UL) /*!< Kích thước firmware tối đa (5 trang cuối chứa dữ liệu) */
#define COMM_STATUS_MS          60000UL         /*!< Chu kỳ gửi lại trạng thái cửa khi không có thay đổi */
#define COMM_REPLAY_CHECK       1               /*!< 1: chống phát lại lệnh từ xa. Chỉ đặt 0 khi thử nghiệm */
#endif /* COMM_CONFIG_H */
