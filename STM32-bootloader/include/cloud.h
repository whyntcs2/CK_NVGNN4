/**
  ******************************************************************************
  * @file    cloud.h
  * @brief   Khai báo task cloud: gửi log, kết quả, trạng thái lên MQTT; nhận tên và lệnh.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef CLOUD_H
#define CLOUD_H

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>

/* Exported constants --------------------------------------------------------*/
#define CLOUD_STATE_UNKNOWN 0U /*!< Chưa kết nối lần nào */
#define CLOUD_STATE_OK      1U /*!< Đang kết nối MQTT */
#define CLOUD_STATE_ERROR   2U /*!< Mất kết nối hoặc gửi lỗi */

#define NAMES_MAX           32U /*!< Số người có tên: ID 0..31 */

/* Exported types ------------------------------------------------------------*/
/**
  * @brief  Bản tin đã mã hóa, chuyển tiếp giữa MQTT và STM32
  */
typedef struct {
    uint8_t  type;      /*!< Loại khung UART (Comm_Message) */
    uint8_t  len;       /*!< Số byte có nghĩa trong data */
    uint8_t  data[192]; /*!< Nội dung mã hóa, ESP32 không giải mã được */
} CloudMsg;

/* Exported functions --------------------------------------------------------*/
int     cloud_init(void);

int     cloud_take_cmd(CloudMsg *out);
void    cloud_put_up(uint8_t type, const uint8_t *data, uint16_t len);
uint8_t cloud_state(void);

int     cloud_take_name(CloudMsg *out, uint32_t ulStmBoot);
void    cloud_resend_names(void);
int     cloud_users_info(uint16_t *pusCount, uint32_t *pulAgeSec);

#endif /* CLOUD_H */
