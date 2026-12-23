/**
  ******************************************************************************
  * @file    config.h
  * @brief   Cấu hình của ESP32: WiFi, chân nối, chu kỳ, OTA và MQTT.
  *          Chép config.h.example thành config.h rồi điền giá trị thật, không commit.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef CONFIG_H
#define CONFIG_H

/* WiFi and NTP --------------------------------------------------------------*/
#define WIFI_SSID           "Trang Nam"
#define WIFI_PASS           "75810511"

/* Máy chủ giờ chính và dự phòng */
#define NTP_SERVER_1        "pool.ntp.org"
#define NTP_SERVER_2        "time.google.com"
/* Giờ nhỏ hơn mốc này (11/2023) là chưa đồng bộ NTP */
#define EPOCH_VALID_MIN     1700000000UL

/* 1: hạ công suất phát WiFi xuống 8,5 dBm */
#define WIFI_LOW_TX_POWER   1

/* STM32 connection ----------------------------------------------------------*/
/* Chân UART: TX nối PA10, RX nối PA9 của STM32 */
#define STM_UART_TX_PIN     3
#define STM_UART_RX_PIN     4
/* Chân điều khiển để đưa STM32 vào bootloader */
#define STM_BOOT0_PIN       7
#define STM_NRST_PIN        10
#define STM_BAUD            115200

/* OLED ----------------------------------------------------------------------*/
#define OLED_SDA_PIN        5
#define OLED_SCL_PIN        6
/* Chu kỳ vẽ lại màn hình */
#define OLED_PERIOD_MS      500UL
/* Múi giờ hiển thị: UTC+7 */
#define OLED_TZ_OFFSET_S    (7L * 3600L)

/* UART periods --------------------------------------------------------------*/
/* Chu kỳ gửi trạng thái WiFi/MQTT cho STM32 */
#define STATUS_PERIOD_MS    2000UL
/* Chu kỳ gửi giờ UTC cho STM32 */
#define TIME_PERIOD_MS      60000UL
/* Không nhận được khung nào trong thời gian này: coi là mất STM32 */
#define STM_ALIVE_MS        6000UL

/* Cloud ---------------------------------------------------------------------*/
/* Số log gửi tối đa trong 1 lượt */
#define CLOUD_BATCH         10U
/* Thời gian chờ thử lại, tăng gấp đôi từ MIN đến MAX */
#define CLOUD_RETRY_MIN_MS  10000UL
#define CLOUD_RETRY_MAX_MS  60000UL
/* Chu kỳ gửi lại toàn bộ bảng tên cho STM32 */
#define USERS_RESEND_MS     600000UL

/* Số log tối đa lưu trong LittleFS */
#define LOG_STORE_MAX       2000U

/* Firmware update -----------------------------------------------------------*/
/* Tài khoản đăng nhập trang nạp firmware */
#define OTA_USER            "admin"
#define OTA_PASSWORD        "khoacua2026"
/* Kích thước firmware tối đa, phải bằng COMM_APP_BYTES của STM32 */
#define STM_APP_BYTES       (59UL * 1024UL)
/* Thời gian chờ STM32 trả lời đồng ý nạp */
#define OTA_READY_TIMEOUT_MS 20000UL

/* MQTT ----------------------------------------------------------------------*/
#define MQTT_HOST           "70c5a54b752643dd817d84ea128f899d.s1.eu.hivemq.cloud"
#define MQTT_PORT           8883
#define MQTT_USER           "ESP32-door"
#define MQTT_PASS           "Tan01052005!"
#define MQTT_CLIENT_ID      "door-esp32-01"
/* Topic theo mẫu door/ID thiết bị/loại bản tin */
#define MQTT_TOPIC_EVENT    "door/01/event"
#define MQTT_TOPIC_USERS    "door/01/users/+"
#define MQTT_TOPIC_CMD      "door/01/cmd"
#define MQTT_TOPIC_RESULT   "door/01/cmd_result"
#define MQTT_TOPIC_STATUS   "door/01/status"
#define MQTT_TOPIC_ONLINE   "door/01/online"

#endif /* CONFIG_H */
