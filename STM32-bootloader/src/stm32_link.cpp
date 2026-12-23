/**
  ******************************************************************************
  * @file    stm32_link.cpp
  * @brief   Giao tiếp UART với STM32: nhận log, trả ACK, gửi trạng thái, giờ, tên và lệnh.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <Arduino.h>
#include "stm32_link.h"
#include "comm_protocol.h"
#include "log_store.h"
#include "net.h"
#include "config.h"
#include "cloud.h"

/* Private define ------------------------------------------------------------*/
#define SEAL_HDR            12U              /*!< Header của payload mã hóa: device | boot | bộ đếm */
#define SEAL_OVERHEAD       (SEAL_HDR + 16U) /*!< Cộng thêm tag 16 byte */

/* Private variables ---------------------------------------------------------*/
static Comm_Parser xParser;            /*!< Bộ đệm tìm khung */
static uint16_t    usTxSeq = 0;        /*!< Số thứ tự khung gửi đi */
static uint32_t    ulLastRx = 0;       /*!< Lần nhận khung hợp lệ gần nhất */
static uint8_t     ucEverRx = 0;       /*!< 1: đã từng nhận khung */
static uint32_t    ulRxBytes = 0;      /*!< Tổng số byte đã nhận */
static uint32_t    ulRxFrames = 0;     /*!< Tổng số khung hợp lệ đã nhận */
static uint8_t     ucNeedUsers = 0;    /*!< 1: cần gửi lại bảng tên */
static uint8_t     ucWasAlive = 0;     /*!< Trạng thái kết nối ở vòng trước */
static uint8_t     ucSuspended = 0;    /*!< 1: UART đang dùng để nạp firmware */
static uint8_t     ucHelloShown = 0;   /*!< 1: đã in version của STM32 */
static uint32_t    ulStmVersion = 0;   /*!< Version firmware STM32, 0: chưa biết */
static uint32_t    ulLastBoot = 0;     /*!< Boot ID của STM32, 0: chưa biết */
static uint8_t     ucOtaReplyType = 0; /*!< Trả lời OTA chưa xử lý, 0: không có */
static uint16_t    usOtaReplySeq = 0;  /*!< Số thứ tự của trả lời OTA */

/* Private function prototypes -----------------------------------------------*/
static void prvSend(uint8_t ucType, uint16_t usSeq, const uint8_t *pucPayload, uint16_t usLen);
static void prvHandleFrame(const Comm_Frame *pxFrame);
static void prvHandleLog(const Comm_Frame *pxFrame);

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Khởi tạo UART1 nối với STM32.
  * @param  None
  * @retval None
  */
void link_init(void)
{
    memset(&xParser, 0, sizeof(xParser));
    Serial1.setRxBufferSize(1024);
    Serial1.begin(STM_BAUD, SERIAL_8N1, STM_UART_RX_PIN, STM_UART_TX_PIN);
    Serial.printf("[STM] UART1 %d baud, TX GPIO%d -> PA10, RX GPIO%d <- PA9\n",
                  STM_BAUD, STM_UART_TX_PIN, STM_UART_RX_PIN);
}

/**
  * @brief  Đọc UART, xử lý các khung nhận được và theo dõi kết nối.
  * @param  None
  * @retval None
  */
void link_poll(void)
{
    Comm_Frame xFrame;

    if (ucSuspended) {
        return;
    }
    while (Serial1.available() > 0) {
        Comm_ParserFeed(&xParser, (uint8_t)Serial1.read());
        ulRxBytes++;
        while (Comm_ParserNext(&xParser, &xFrame)) {
            ulRxFrames++;
            ulLastRx = millis();
            ucEverRx = 1;
            prvHandleFrame(&xFrame);
        }
    }

    /* STM32 vừa kết nối lại: cần gửi lại bảng tên */
    if (link_stm32_alive() && !ucWasAlive) {
        ucNeedUsers = 1;
    }
    ucWasAlive = link_stm32_alive();
}

/**
  * @brief  Ngừng dùng UART để nhường cho bootloader.
  * @param  None
  * @retval None
  */
void link_suspend(void)
{
    ucSuspended = 1;
}

/**
  * @brief  Dùng lại UART sau khi nạp firmware, coi như STM32 mới khởi động.
  * @param  None
  * @retval None
  */
void link_resume(void)
{
    Serial1.end();
    Serial1.setRxBufferSize(1024);
    Serial1.begin(STM_BAUD, SERIAL_8N1, STM_UART_RX_PIN, STM_UART_TX_PIN);
    memset(&xParser, 0, sizeof(xParser));
    ucEverRx      = 0;
    ucWasAlive    = 0;
    ucHelloShown  = 0;
    ulStmVersion  = 0;
    ulLastBoot    = 0;
    ucOtaReplyType = 0;
    ucSuspended   = 0;
}

/**
  * @brief  Lấy version firmware đang chạy trên STM32.
  * @param  None
  * @retval Version, 0 nếu chưa nhận được HELLO.
  */
uint32_t link_stm32_version(void)
{
    return ulStmVersion;
}

/**
  * @brief  Lấy boot ID của STM32, lấy từ log gần nhất.
  * @param  None
  * @retval Boot ID, 0 nếu chưa biết.
  */
uint32_t link_stm32_boot(void)
{
    return ulLastBoot;
}

/**
  * @brief  Hỏi STM32 có cho phép nạp firmware không.
  * @param  ulSize: kích thước firmware
  * @param  ulCrc: CRC32 của firmware.
  * @retval Số thứ tự của khung, dùng để so với trả lời.
  */
uint16_t link_send_ota_prepare(uint32_t ulSize, uint32_t ulCrc)
{
    uint8_t p[36];

    memset(p, 0, sizeof(p));
    Comm_PutLe(p, ulSize, 4);
    Comm_PutLe(p + 4, ulCrc, 4);
    ucOtaReplyType = 0;
    ++usTxSeq;
    prvSend(COMM_OTA_PREPARE, usTxSeq, p, 36);
    return usTxSeq;
}

/**
  * @brief  Báo STM32 hủy phiên nạp firmware.
  * @param  usSeq: số thứ tự của khung OTA_PREPARE.
  * @retval None
  */
void link_send_ota_abort(uint16_t usSeq)
{
    prvSend(COMM_OTA_ABORT, usSeq, NULL, 0);
}

/**
  * @brief  Lấy trả lời của STM32 cho yêu cầu nạp firmware.
  * @param  pucType: COMM_OTA_READY hoặc COMM_OTA_ABORT
  * @param  pusSeq: số thứ tự của trả lời.
  * @retval 1 nếu có trả lời, 0 nếu chưa.
  */
int link_take_ota_reply(uint8_t *pucType, uint16_t *pusSeq)
{
    if (ucOtaReplyType == 0U) {
        return 0;
    }
    *pucType = ucOtaReplyType;
    *pusSeq  = usOtaReplySeq;
    ucOtaReplyType = 0;
    return 1;
}

/**
  * @brief  Kiểm tra và xóa yêu cầu gửi lại bảng tên.
  * @param  None
  * @retval 1 nếu cần gửi lại, 0 nếu không.
  */
uint8_t link_take_need_users(void)
{
    uint8_t r = ucNeedUsers;

    ucNeedUsers = 0;
    return r;
}

/**
  * @brief  Chuyển tiếp bản tin mã hóa từ MQTT xuống STM32.
  * @param  pxMsg: bản tin cần chuyển.
  * @retval None
  */
void link_forward(const CloudMsg *pxMsg)
{
    if (ucSuspended) {
        return;
    }
    prvSend(pxMsg->type, ++usTxSeq, pxMsg->data, pxMsg->len);
}

/**
  * @brief  Lấy tổng số byte đã nhận.
  * @param  None
  * @retval Số byte.
  */
uint32_t link_rx_bytes(void)
{
    return ulRxBytes;
}

/**
  * @brief  Lấy tổng số khung hợp lệ đã nhận.
  * @param  None
  * @retval Số khung.
  */
uint32_t link_rx_frames(void)
{
    return ulRxFrames;
}

/**
  * @brief  Kiểm tra STM32 còn gửi khung hay không.
  * @param  None
  * @retval 1 nếu có khung trong STM_ALIVE_MS gần đây, 0 nếu không.
  */
uint8_t link_stm32_alive(void)
{
    return (ucEverRx && (millis() - ulLastRx) < STM_ALIVE_MS) ? 1 : 0;
}

/**
  * @brief  Gửi trạng thái kết nối cho STM32.
  * @param  wifi: 1: có WiFi
  * @param  cloud: 1: có MQTT
  * @param  pending: số log chờ gửi.
  * @retval None
  */
void link_send_status(uint8_t wifi, uint8_t cloud, uint16_t pending)
{
    uint8_t p[4];

    if (ucSuspended) {
        return;
    }
    p[0] = wifi;
    p[1] = cloud;
    Comm_PutLe(p + 2, pending, 2);
    prvSend(COMM_STATUS, ++usTxSeq, p, 4);
}

/**
  * @brief  Gửi giờ UTC cho STM32.
  * @param  epoch: giờ UTC, đơn vị giây.
  * @retval None
  */
void link_send_time(uint32_t epoch)
{
    uint8_t p[4];

    if (ucSuspended) {
        return;
    }
    Comm_PutLe(p, epoch, 4);
    prvSend(COMM_TIME, ++usTxSeq, p, 4);
}

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Đóng gói và gửi 1 khung qua UART.
  * @param  ucType: loại khung
  * @param  usSeq: số thứ tự
  * @param  pucPayload: nội dung, NULL nếu không có
  * @param  usLen: số byte nội dung.
  * @retval None
  */
static void prvSend(uint8_t ucType, uint16_t usSeq, const uint8_t *pucPayload, uint16_t usLen)
{
    Comm_Frame xFrame;
    uint8_t    ucBytes[COMM_FRAME_MAX];
    size_t     n;

    xFrame.type     = ucType;
    xFrame.sequence = usSeq;
    xFrame.length   = usLen;
    if (usLen > 0U && pucPayload != NULL) {
        memcpy(xFrame.payload, pucPayload, usLen);
    }
    n = Comm_Encode(&xFrame, ucBytes, sizeof(ucBytes));
    if (n > 0U) {
        Serial1.write(ucBytes, n);
    }
}

/**
  * @brief  Phân loại và xử lý 1 khung nhận từ STM32.
  * @param  pxFrame: khung nhận được.
  * @retval None
  */
static void prvHandleFrame(const Comm_Frame *pxFrame)
{
    switch (pxFrame->type) {
    case COMM_HELLO:
        if (pxFrame->length == 4U) {
            ulStmVersion = (uint32_t)Comm_GetLe(pxFrame->payload, 4);
            if (!ucHelloShown) {
                ucHelloShown = 1;
                Serial.printf("[STM] Da nhan HELLO, firmware STM32 v%lu\n", (unsigned long)ulStmVersion);
            }
        }
        break;
    case COMM_LOG:
        prvHandleLog(pxFrame);
        break;
    case COMM_CMD_RESULT:
    case COMM_LOCK_STATUS:
        cloud_put_up(pxFrame->type, pxFrame->payload, pxFrame->length);
        break;
    case COMM_OTA_READY:
    case COMM_OTA_ABORT:
        ucOtaReplyType = pxFrame->type;
        usOtaReplySeq  = pxFrame->sequence;
        Serial.printf("[STM] %s (seq %u)\n",
                      (pxFrame->type == COMM_OTA_READY) ? "OTA_READY" : "OTA_ABORT",
                      (unsigned)pxFrame->sequence);
        break;
    default:
        break;
    }
}

/**
  * @brief  Lưu log vào LittleFS rồi mới trả ACK, để không mất log khi mất điện.
  * @param  pxFrame: khung LOG nhận được.
  * @retval None
  */
static void prvHandleLog(const Comm_Frame *pxFrame)
{
    const uint8_t  *p = pxFrame->payload;
    uint32_t        ulDevice, ulBoot, ulCounter;
    uint8_t         ucCode;

    if (pxFrame->length <= SEAL_OVERHEAD || pxFrame->length > LOG_DATA_MAX) {
        ucCode = COMM_REJECT_BAD_DATA;
        prvSend(COMM_REJECT, pxFrame->sequence, &ucCode, 1);
        return;
    }
    /* Header không mã hóa, dùng để nhận biết log bị gửi trùng */
    ulDevice  = (uint32_t)Comm_GetLe(p, 4);
    ulBoot    = (uint32_t)Comm_GetLe(p + 4, 4);
    ulCounter = (uint32_t)Comm_GetLe(p + 8, 4);

    if (!log_store_seen(ulDevice, ((uint64_t)ulBoot << 32) | ulCounter)) {
        if (log_store_count() >= LOG_STORE_MAX) {
            ucCode = COMM_REJECT_FULL;
            prvSend(COMM_REJECT, pxFrame->sequence, &ucCode, 1);
            return;
        }
        if (!log_store_append(p, (uint8_t)pxFrame->length, net_epoch())) {
            ucCode = COMM_REJECT_STORE_ERROR;
            prvSend(COMM_REJECT, pxFrame->sequence, &ucCode, 1);
            return;
        }
        log_store_mark_seen(ulDevice, ((uint64_t)ulBoot << 32) | ulCounter);
        Serial.printf("[LOG] thiet bi %lu, boot %lu, su kien %lu: %u byte ma hoa -> hang doi MQTT\n",
                      (unsigned long)ulDevice, (unsigned long)ulBoot, (unsigned long)ulCounter,
                      (unsigned)pxFrame->length);
        /* STM32 đã khởi động lại: tên phải được gửi lại */
        if (ulBoot != ulLastBoot) {
            ulLastBoot  = ulBoot;
            ucNeedUsers = 1;
        }
    }

    /* Log trùng cũng trả ACK, vì ACK lần trước có thể đã bị mất */
    prvSend(COMM_ACK_STORED, pxFrame->sequence, NULL, 0);
}
