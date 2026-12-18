#include <Arduino.h>
#include "stm32_link.h"
#include "comm_protocol.h"
#include "log_store.h"
#include "net.h"
#include "config.h"
#include "cloud.h"

#define SEAL_HDR            12U
#define SEAL_OVERHEAD       (SEAL_HDR + 16U)

static Comm_Parser xParser;
static uint16_t    usTxSeq = 0;
static uint32_t    ulLastRx = 0;
static uint8_t     ucEverRx = 0;
static uint32_t    ulRxBytes = 0;
static uint32_t    ulRxFrames = 0;
static uint8_t     ucNeedUsers = 0;
static uint8_t     ucWasAlive = 0;
static uint8_t     ucSuspended = 0;
static uint8_t     ucHelloShown = 0;
static uint32_t    ulStmVersion = 0;
static uint32_t    ulLastBoot = 0;
static uint8_t     ucOtaReplyType = 0;
static uint16_t    usOtaReplySeq = 0;

static void prvSend(uint8_t ucType, uint16_t usSeq, const uint8_t *pucPayload, uint16_t usLen);
static void prvHandleFrame(const Comm_Frame *pxFrame);
static void prvHandleLog(const Comm_Frame *pxFrame);

void link_init(void)
{
    memset(&xParser, 0, sizeof(xParser));
    Serial1.setRxBufferSize(1024);
    Serial1.begin(STM_BAUD, SERIAL_8N1, STM_UART_RX_PIN, STM_UART_TX_PIN);
    Serial.printf("[STM] UART1 %d baud, TX GPIO%d -> PA10, RX GPIO%d <- PA9\n",
                  STM_BAUD, STM_UART_TX_PIN, STM_UART_RX_PIN);
}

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

    if (link_stm32_alive() && !ucWasAlive) {
        ucNeedUsers = 1;
    }
    ucWasAlive = link_stm32_alive();
}

void link_suspend(void)
{
    ucSuspended = 1;
}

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

uint32_t link_stm32_version(void)
{
    return ulStmVersion;
}

uint32_t link_stm32_boot(void)
{
    return ulLastBoot;
}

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

void link_send_ota_abort(uint16_t usSeq)
{
    prvSend(COMM_OTA_ABORT, usSeq, NULL, 0);
}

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

uint8_t link_take_need_users(void)
{
    uint8_t r = ucNeedUsers;

    ucNeedUsers = 0;
    return r;
}

void link_forward(const CloudMsg *pxMsg)
{
    if (ucSuspended) {
        return;
    }
    prvSend(pxMsg->type, ++usTxSeq, pxMsg->data, pxMsg->len);
}

uint32_t link_rx_bytes(void)
{
    return ulRxBytes;
}

uint32_t link_rx_frames(void)
{
    return ulRxFrames;
}

uint8_t link_stm32_alive(void)
{
    return (ucEverRx && (millis() - ulLastRx) < STM_ALIVE_MS) ? 1 : 0;
}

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

void link_send_time(uint32_t epoch)
{
    uint8_t p[4];

    if (ucSuspended) {
        return;
    }
    Comm_PutLe(p, epoch, 4);
    prvSend(COMM_TIME, ++usTxSeq, p, 4);
}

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
        if (ulBoot != ulLastBoot) {
            ulLastBoot  = ulBoot;
            ucNeedUsers = 1;
        }
    }

    prvSend(COMM_ACK_STORED, pxFrame->sequence, NULL, 0);
}
