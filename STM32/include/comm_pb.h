#ifndef COMM_PB_H
#define COMM_PB_H

/* Dong goi ban tin dau cuoi (door.proto) bang nanopb, va ban JSON tu viet de so sanh.
 * Doc lap voi SPL / FreeRTOS (chay duoc tren may tinh de test). */

#include <stddef.h>
#include <stdint.h>
#include "comm_protocol.h"

/* Ban tin Protobuf toi da trong 1 khung USART1: chua lai 32 byte cua COMM_PAYLOAD_MAX (192)
 * cho buoc AES-128-GCM (header boot ID + bo dem ~12 byte, tag 16 byte). */
#define COMM_PB_MAX      (COMM_PAYLOAD_MAX - 32U)

/* JSON cua 1 AccessEvent dai nhat (moi so 10 chu so) ~ 170 ky tu + NUL */
#define COMM_JSON_MAX    192U

/* Gia tri enum trong door.proto (CommandType, CommandStatus, LockState) */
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

/* Lenh tu xa da giai ma */
typedef struct {
    uint32_t boot;              /* boot ID STM32 ma Edge nham toi */
    uint32_t counter;           /* so thu tu lenh (24 bit), tang ngat */
    uint16_t user;              /* ID cho xoa nguoi / xoa van tay */
    uint8_t  type;              /* COMM_CMD_OPEN_DOOR ... */
} Comm_Command;

typedef struct {
    uint32_t lock_seconds_left;
    uint16_t fingerprints;
    uint8_t  lock;              /* COMM_LOCK_... */
    uint8_t  door_open;
    uint8_t  sensor_ok;
} Comm_DoorStatus;

#ifdef __cplusplus
extern "C" {
#endif

/* Comm_Log -> AccessEvent Protobuf. Tra so byte, 0 neu loi */
size_t CommPb_EncodeEvent(const Comm_Log *pxLog, uint8_t *pucOut, size_t uxCap);

/* AccessEvent Protobuf -> Comm_Log, kiem tra mien gia tri. Tra 1 neu hop le */
int    CommPb_DecodeEvent(const uint8_t *pucIn, size_t uxLen, Comm_Log *pxLog);

/* UserName Protobuf -> id + ten (chu in duoc 0x20..0x7E, 0..COMM_NAME_MAX ky tu, them NUL; rong = xoa ten).
 * Tra 1 neu hop le */
int    CommPb_DecodeUserName(const uint8_t *pucIn, size_t uxLen, uint16_t *pusId,
                             char pcName[COMM_NAME_MAX + 1U], uint8_t *pucNameLen);

/* Command Protobuf -> pxCmd (chi kiem tra loai lenh; device / boot / counter do ben goi so voi IV).
 * Tra 1 neu giai duoc */
int    CommPb_DecodeCommand(const uint8_t *pucIn, size_t uxLen, uint32_t *pulDevice, Comm_Command *pxCmd);

/* CommandResult / DoorStatus -> Protobuf. Tra so byte, 0 neu loi */
size_t CommPb_EncodeResult(uint32_t ulCounter, uint8_t ucStatus, uint8_t *pucOut, size_t uxCap);
size_t CommPb_EncodeStatus(const Comm_DoorStatus *pxStatus, uint8_t *pucOut, size_t uxCap);

/* Comm_Log -> JSON cung ten truong voi door.proto (de so sanh kich thuoc / thoi gian).
 * Khong dung printf. Tra do dai chuoi (khong gom NUL), 0 neu khong du cho */
size_t CommJson_EncodeEvent(const Comm_Log *pxLog, char *pcOut, size_t uxCap);

#ifdef __cplusplus
}
#endif

#endif /* COMM_PB_H */
