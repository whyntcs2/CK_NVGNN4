#ifndef COMM_PROTOCOL_H
#define COMM_PROTOCOL_H

#include <stddef.h>
#include <stdint.h>

#define COMM_PAYLOAD_MAX 192U
#define COMM_FRAME_MAX   (COMM_PAYLOAD_MAX + 10U)
#define COMM_LOG_SEAL_MAX 96U
#define COMM_USER_MAX    32U
#define COMM_NAME_MAX    21U

#define COMM_REJECT_BAD_DATA    1U
#define COMM_REJECT_FULL        2U
#define COMM_REJECT_STORE_ERROR 3U

typedef enum {
    COMM_HELLO = 1, COMM_LOG = 2, COMM_ACK_STORED = 3, COMM_REJECT = 4,
    COMM_STATUS = 5, COMM_TIME = 6, COMM_USER = 8,
    COMM_OTA_PREPARE = 10, COMM_OTA_READY = 11, COMM_OTA_ABORT = 12,
    COMM_CMD = 13,
    COMM_CMD_RESULT = 14,
    COMM_LOCK_STATUS = 15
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
    uint16_t user;
    uint8_t method;
    uint8_t result;
    uint8_t door;
    uint8_t reason;
    uint8_t time_quality;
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
#ifdef __cplusplus
}
#endif
#endif
