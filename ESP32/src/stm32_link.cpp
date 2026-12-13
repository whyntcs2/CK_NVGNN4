/* Lien ket UART voi STM32 (task Comm cua ban cung nhom).
 * Dung chung comm_protocol.c voi STM32 nen cach dong khung + CRC giong het 2 ben.
 * Payload LOG = header ro 12 byte (thiet bi, boot ID, bo dem) + AccessEvent Protobuf ma hoa
 * AES-128-GCM + tag 16 byte. Khoa chi STM32 va Edge giu (ma hoa dau cuoi). ACK_STORED rong, khop sequence.
 *
 * STM32 -> ESP32: HELLO (1), LOG (2), OTA_READY (11), OTA_ABORT (12),
 *                 CMD_RESULT (14) / LOCK_STATUS (15) (ma hoa, chuyen nguyen len MQTT)
 * ESP32 -> STM32: ACK_STORED (3), REJECT (4), STATUS (5), TIME (6),
 *                 USER (8, ten 1 nguoi ma hoa, chuyen nguyen tu Edge), OTA_PREPARE (10, buoc 9c-3),
 *                 CMD (13, lenh tu xa ma hoa, chuyen nguyen tu Edge)
 * File .cpp vi Serial1 cua Arduino la C++; code viet theo kieu C. */
#include <Arduino.h>
#include "stm32_link.h"
#include "comm_protocol.h"
#include "log_store.h"
#include "net.h"
#include "config.h"
#include "cloud.h"

/* Bo cuc khung LOG ma hoa (= comm_key.h phia STM32, file do chua khoa nen khong chep sang day) */
#define SEAL_HDR            12U
#define SEAL_OVERHEAD       (SEAL_HDR + 16U)

/* Ma REJECT (giong task_comm.h phia STM32) */
#define REJECT_BAD_DATA     1U
#define REJECT_FULL         2U
#define REJECT_STORE_ERROR  3U

static Comm_Parser xParser;
static uint16_t    usTxSeq = 0;         /* sequence cho khung ESP32 tu phat (STATUS, TIME) */
static uint32_t    ulLastRx = 0;        /* millis() luc nhan khung hop le gan nhat */
static uint8_t     ucEverRx = 0;
static uint32_t    ulRxBytes = 0;       /* tong so byte nhan tu STM32 (de chan doan day noi) */
static uint32_t    ulRxFrames = 0;      /* so khung hop le (dung CRC) */
static uint8_t     ucNeedUsers = 0;     /* STM32 vua bat / vua noi lai: bang ten trong RAM STM32 da mat */
static uint8_t     ucWasAlive = 0;
static uint8_t     ucSuspended = 0;     /* 1: UART dang dung de nap firmware (bootloader 8E1) */
static uint8_t     ucHelloShown = 0;
static uint32_t    ulStmVersion = 0;    /* version firmware STM32 trong HELLO */
static uint8_t     ucOtaReplyType = 0;  /* OTA_READY / OTA_ABORT vua nhan (0: chua co) */
static uint16_t    usOtaReplySeq = 0;

static void prvSend(uint8_t ucType, uint16_t usSeq, const uint8_t *pucPayload, uint16_t usLen);
static void prvHandleFrame(const Comm_Frame *pxFrame);
static void prvHandleLog(const Comm_Frame *pxFrame);

void link_init(void)
{
    memset(&xParser, 0, sizeof(xParser));
    Serial1.setRxBufferSize(1024);      /* goi truoc begin() */
    Serial1.begin(STM_BAUD, SERIAL_8N1, STM_UART_RX_PIN, STM_UART_TX_PIN);
    Serial.printf("[STM] UART1 %d baud, TX GPIO%d -> PA10, RX GPIO%d <- PA9\n",
                  STM_BAUD, STM_UART_TX_PIN, STM_UART_RX_PIN);
}

void link_poll(void)
{
    Comm_Frame xFrame;

    if (ucSuspended) {
        return;                             /* Serial1 dang thuoc bootloader */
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

    /* Vua thay STM32 (bat nguon / noi lai): gui lai bang ten */
    if (link_stm32_alive() && !ucWasAlive) {
        ucNeedUsers = 1;
    }
    ucWasAlive = link_stm32_alive();
}

/* Bat dau nap: ngung doc / gui tren Serial1 (stm32_boot.cpp doi sang 8E1) */
void link_suspend(void)
{
    ucSuspended = 1;
}

/* Nap xong: tra Serial1 ve 8N1 cho giao thuc Comm, STM32 vua reset nen coi nhu chua thay */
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
    ucOtaReplyType = 0;
    ucSuspended   = 0;
}

uint32_t link_stm32_version(void)
{
    return ulStmVersion;
}

/* OTA_PREPARE: size (4) + 32 byte (STM32 chua dung; o day: CRC32 cua file + 0). Tra seq da gui */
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

/* 1 (roi tu xoa) neu vua nhan OTA_READY / OTA_ABORT tu STM32 */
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

/* Ban tin tu Edge (ten 1 nguoi / lenh tu xa), da ma hoa: ESP32 khong doc duoc, chuyen nguyen */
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

/* ================== Noi bo ================== */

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

/* LOG: ghi vao LittleFS ROI moi ACK (STM32 chi xoa log khi nhan ACK).
 * Log gui lai (ACK truoc bi mat) thi khong ghi lan nua, chi ACK lai.
 * ESP32 khong co khoa AES: chi doc header ro de chong trung, luu nguyen khoi cho task cloud day len MQTT.
 * Noi dung sai (sua header, sai khoa) do Edge phat hien bang tag. */
static void prvHandleLog(const Comm_Frame *pxFrame)
{
    static uint32_t ulLastBoot = 0;
    const uint8_t  *p = pxFrame->payload;
    uint32_t        ulDevice, ulBoot, ulCounter;
    uint8_t         ucCode;

    if (pxFrame->length <= SEAL_OVERHEAD || pxFrame->length > LOG_DATA_MAX) {
        ucCode = REJECT_BAD_DATA;
        prvSend(COMM_REJECT, pxFrame->sequence, &ucCode, 1);
        return;
    }
    ulDevice  = (uint32_t)Comm_GetLe(p, 4);
    ulBoot    = (uint32_t)Comm_GetLe(p + 4, 4);
    ulCounter = (uint32_t)Comm_GetLe(p + 8, 4);

    if (!log_store_seen(ulDevice, ((uint64_t)ulBoot << 32) | ulCounter)) {
        if (log_store_count() >= LOG_STORE_MAX) {
            ucCode = REJECT_FULL;
            prvSend(COMM_REJECT, pxFrame->sequence, &ucCode, 1);
            return;
        }
        if (!log_store_append(p, (uint8_t)pxFrame->length, net_epoch())) {
            ucCode = REJECT_STORE_ERROR;
            prvSend(COMM_REJECT, pxFrame->sequence, &ucCode, 1);
            return;
        }
        log_store_mark_seen(ulDevice, ((uint64_t)ulBoot << 32) | ulCounter);
        Serial.printf("[LOG] thiet bi %lu, boot %lu, su kien %lu: %u byte ma hoa -> hang doi MQTT\n",
                      (unsigned long)ulDevice, (unsigned long)ulBoot, (unsigned long)ulCounter,
                      (unsigned)pxFrame->length);
        if (ulBoot != ulLastBoot) {
            ulLastBoot  = ulBoot;
            ucNeedUsers = 1;                    /* boot ID moi: STM32 vua reset, bang ten trong RAM da mat */
        }
    }

    prvSend(COMM_ACK_STORED, pxFrame->sequence, NULL, 0);
}
