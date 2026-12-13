#ifndef COMM_PROTOCOL_H
#define COMM_PROTOCOL_H

#include <stddef.h>
#include <stdint.h>

/* Giao th?c ?ng d?ng STM32 <-> ESP32; d?c l?p v?i SPL và FreeRTOS. */
#define COMM_PAYLOAD_MAX 192U
#define COMM_FRAME_MAX   (COMM_PAYLOAD_MAX + 10U)
#define COMM_LOG_BYTES   24U
#define COMM_USER_MAX    32U /* ID co ten: 0..31 (= so o PIN); moi ID 1 topic door/01/users/<id> */
#define COMM_NAME_MAX    16U /* Sua 24/11 (48 -> 16): OLED 21 ky tu, chu HOA khong dau; tiet kiem ~2KB RAM */

typedef enum {
    COMM_HELLO = 1, COMM_LOG = 2, COMM_ACK_STORED = 3, COMM_REJECT = 4,
    COMM_STATUS = 5, COMM_TIME = 6, COMM_USER = 8, /* 7, 9: bang ten ca khoi cu, da bo */
    COMM_OTA_PREPARE = 10, COMM_OTA_READY = 11, COMM_OTA_ABORT = 12,
    /* Dieu khien tu xa: payload ma hoa dau cuoi (STM32 <-> Edge), ESP32 chi chuyen tiep */
    COMM_CMD = 13,          /* ESP32 -> STM32: Command tu Edge (khoa chieu xuong) */
    COMM_CMD_RESULT = 14,   /* STM32 -> ESP32: CommandResult (door/01/cmd_result) */
    COMM_LOCK_STATUS = 15   /* STM32 -> ESP32: DoorStatus (door/01/status, retained) */
} Comm_Message;

typedef struct {
    uint8_t type;
    uint16_t sequence;
    uint16_t length;
    uint8_t payload[COMM_PAYLOAD_MAX];
} Comm_Frame;

typedef struct {
    uint32_t device;
    uint64_t event;
    uint32_t epoch;
    uint16_t user;       /* FFFF: không xác d?nh du?c ID, ví d? vân tay không h?p l?. */
    uint8_t method;      /* 1: vân tay, 2: PIN, 3: s? ki?n h? th?ng. */
    uint8_t result;      /* 0: sai, 1: dúng, 2: c?nh báo. */
    uint8_t door;        /* 0: l?nh dóng, 1: l?nh m?, 2: chua rõ; không ph?i c?m bi?n c?a. */
    uint8_t reason;
    uint8_t time_quality; /* 0: chua có gi? UTC, 1: dã d?ng b?. */
} Comm_Log;

typedef struct {
    uint8_t bytes[COMM_FRAME_MAX];
    uint16_t used;
} Comm_Parser;


#ifdef __cplusplus
extern "C" {
#endif
void Comm_PutLe(uint8_t *out, uint64_t value, size_t bytes);
uint64_t Comm_GetLe(const uint8_t *in, size_t bytes);
uint16_t Comm_Crc16(const uint8_t *data, size_t length);
uint32_t Comm_Crc32Update(uint32_t crc, const uint8_t *data, size_t length);
size_t Comm_Encode(const Comm_Frame *frame, uint8_t *out, size_t capacity);
void Comm_ParserFeed(Comm_Parser *parser, uint8_t byte);
int Comm_ParserNext(Comm_Parser *parser, Comm_Frame *frame);
void Comm_EncodeLog(const Comm_Log *record, uint8_t out[COMM_LOG_BYTES]);
#ifdef __cplusplus
}
#endif
#endif
