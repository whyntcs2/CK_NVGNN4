#ifndef CLOUD_H
#define CLOUD_H

/* MQTT (HiveMQ Cloud, TLS): day log ma hoa len Edge + nhan ten ma hoa tu Edge (moi nguoi 1 topic),
 * chuyen lenh tu xa / ket qua / trang thai khoa (ma hoa dau cuoi, ESP32 khong doc duoc),
 * bao online bang Last Will.
 * Chay trong task FreeRTOS rieng de loop() (lien ket STM32) khong bi dung trong luc cho mang. */

#include <stdint.h>

#define CLOUD_STATE_UNKNOWN 0U  /* chua ket noi lan nao */
#define CLOUD_STATE_OK      1U  /* lan gui / ket noi gan nhat thanh cong */
#define CLOUD_STATE_ERROR   2U  /* lan gui / ket noi gan nhat loi */

#define NAMES_MAX           32U     /* = COMM_USER_MAX: ID co ten 0..31, moi ID 1 topic */

/* 1 ban tin ma hoa (payload khung USART1) giua STM32 va Edge */
typedef struct {
    uint8_t  type;                  /* COMM_CMD / COMM_CMD_RESULT / COMM_LOCK_STATUS */
    uint8_t  len;
    uint8_t  data[192];             /* = COMM_PAYLOAD_MAX */
} CloudMsg;

int     cloud_init(void);                   /* tao mutex + task cloud. 1: OK */

/* Lenh tu Edge (MQTT_TOPIC_CMD) cho loop() chuyen xuong STM32. 1: co lenh */
int     cloud_take_cmd(CloudMsg *out);
/* Ban tin STM32 -> Edge: COMM_CMD_RESULT (QoS 1) hoac COMM_LOCK_STATUS (retained, chi giu ban moi nhat).
 * Task cloud publish khi co ket noi */
void    cloud_put_up(uint8_t type, const uint8_t *data, uint16_t len);
uint8_t cloud_state(void);                  /* CLOUD_STATE_... */

/* Ban tin ten (khung USER) can chuyen xuong STM32: moi / gui lai. 1: co, chep ra out */
int     cloud_take_name(CloudMsg *out);
/* STM32 vua bat / noi lai (ten trong RAM STM32 da mat): danh dau gui lai ca bang */
void    cloud_resend_names(void);
/* So nguoi co ten (doan tu do dai ban ma) + so giay tu lan nhan gan nhat. 0: chua nhan lan nao */
int     cloud_users_info(uint16_t *pusCount, uint32_t *pulAgeSec);

#endif /* CLOUD_H */
