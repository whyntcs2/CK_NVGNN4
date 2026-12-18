#ifndef COMM_CONFIG_H
#define COMM_CONFIG_H

#define COMM_DEVICE_ID          1UL
#define COMM_FIRMWARE_VERSION   6UL
#define COMM_TASK_STACK         384U
#define COMM_LOG_QUEUE_LEN      12U
#define COMM_EVENT_QUEUE_LEN    6U
#define COMM_ACK_MS             1000UL
#define COMM_RETRY_SLOW_MS      5000UL
#define COMM_HEARTBEAT_MS       2000UL
#define COMM_LINK_TIMEOUT_MS    6000UL
#define COMM_OTA_HOLD_MS        30000UL
#define COMM_OTA_MAIN_MS        12000UL
#define COMM_APP_BYTES          (59UL * 1024UL)
#define COMM_STATUS_MS          60000UL
#define COMM_REPLAY_CHECK       1
#endif
