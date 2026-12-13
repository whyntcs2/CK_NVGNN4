#ifndef COMM_CONFIG_H
#define COMM_CONFIG_H


#define COMM_DEVICE_ID          1UL /* ID c?a, khác 0 và gi? ?n d?nh qua reset. */
#define COMM_FIRMWARE_VERSION   6UL /* Tru?ng version firmware trong HELLO. */
#define COMM_TASK_STACK         384U /* Word trên port Cortex-M3, không ph?i byte nhu ESP32. */
#define COMM_LOG_QUEUE_LEN      12U /* G?m c? b?n dang ch? ACK, luu trong RAM. */
#define COMM_EVENT_QUEUE_LEN    6U  /* Queue Comm -> Main, tách kh?i queue log. */
#define COMM_ACK_MS             1000UL /* Timeout ba l?n g?i d?u. */
#define COMM_RETRY_SLOW_MS      5000UL /* Kho?ng ch? sau l?n g?i th? ba, không b? b?n ghi. */
#define COMM_HEARTBEAT_MS       2000UL /* Chu k? g?i HELLO cho ESP. */
#define COMM_LINK_TIMEOUT_MS    6000UL /* Quá lâu không có khung h?p l? thì báo m?t link. */
#define COMM_OTA_HOLD_MS        30000UL /* Gi?i h?n im l?ng sau READY n?u ESP chua reset MCU. */
#define COMM_OTA_MAIN_MS        12000UL /* Th?i gian ch? Main chu?n b? và duy?t OTA. */
#define COMM_APP_BYTES          (60UL * 1024UL) /* Không ch?ng ?ng d?ng lên b?n trang d? li?u. */
#define COMM_STATUS_MS          60000UL /* gui lai DoorStatus dinh ky (ngoai luc trang thai doi) */
/* Chong phat lai lenh tu xa: 1 = bat. Chi dat 0 de quay video so sanh (de cuong muc 5), roi bat lai */
#define COMM_REPLAY_CHECK       1
#define COMM_DEBUG_TERMINAL     0 /* B?n v?n hành không cho terminal g?i th?ng l?nh qu?n lý vân tay. */
#endif
