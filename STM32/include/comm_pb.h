#ifndef COMM_PB_H
#define COMM_PB_H

#include <stddef.h>
#include <stdint.h>
#include "comm_protocol.h"

#define COMM_PB_MAX      (COMM_PAYLOAD_MAX - 32U)

#ifdef COMM_BENCH
#define COMM_JSON_MAX    192U
#endif

#define COMM_CMD_OPEN_DOOR          1U
#define COMM_CMD_DELETE_USER        2U
#define COMM_CMD_DELETE_FINGER      3U
#define COMM_CMD_DONE               0U
#define COMM_CMD_REJECT_LOCKED      1U
#define COMM_CMD_REJECT_REPLAY      2U
#define COMM_CMD_REJECT_INVALID     3U
#define COMM_CMD_FAILED             4U
#define COMM_LOCK_NORMAL            0U
#define COMM_LOCK_LOCKED            1U
#define COMM_LOCK_OTA               2U

typedef struct {
    uint32_t boot;
    uint32_t counter;
    uint16_t user;
    uint8_t  type;
} Comm_Command;

typedef struct {
    uint32_t lock_seconds_left;
    uint16_t fingerprints;
    uint8_t  lock;
    uint8_t  door_open;
    uint8_t  sensor_ok;
} Comm_DoorStatus;

#ifdef __cplusplus
extern "C" {
#endif

size_t CommPb_EncodeEvent(const Comm_Log *pxLog, uint8_t *pucOut, size_t uxCap);

int    CommPb_DecodeUserName(const uint8_t *pucIn, size_t uxLen, uint16_t *pusId,
                             char pcName[COMM_NAME_MAX + 1U], uint8_t *pucNameLen);

int    CommPb_DecodeCommand(const uint8_t *pucIn, size_t uxLen, uint32_t *pulDevice, Comm_Command *pxCmd);

size_t CommPb_EncodeResult(uint32_t ulCounter, uint8_t ucStatus, uint8_t *pucOut, size_t uxCap);
size_t CommPb_EncodeStatus(const Comm_DoorStatus *pxStatus, uint8_t *pucOut, size_t uxCap);

#ifdef COMM_BENCH
size_t CommJson_EncodeEvent(const Comm_Log *pxLog, char *pcOut, size_t uxCap);
#endif

#ifdef __cplusplus
}
#endif

#endif
