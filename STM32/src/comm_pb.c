/* Dong goi AccessEvent bang nanopb + ban JSON tu viet. Xem comm_pb.h. */
#include "comm_pb.h"
#include <string.h>
#include "pb_encode.h"
#include "pb_decode.h"
#include "door.pb.h"
#include "comm_config.h"

#define COMM_USER_NONE   0xFFFFU    /* Comm_Log.user khi khong xac dinh duoc nguoi */

_Static_assert(door_AccessEvent_size <= COMM_PB_MAX, "AccessEvent khong vua khung USART1");

size_t CommPb_EncodeEvent(const Comm_Log *pxLog, uint8_t *pucOut, size_t uxCap)
{
    door_AccessEvent xMsg = door_AccessEvent_init_zero;
    pb_ostream_t     xStream = pb_ostream_from_buffer(pucOut, uxCap);

    xMsg.device     = pxLog->device;
    xMsg.boot_id    = (uint32_t)(pxLog->event >> 32);   /* event = boot ID (32 bit cao) | bo dem */
    xMsg.counter    = (uint32_t)pxLog->event;
    xMsg.epoch      = pxLog->epoch;
    xMsg.time_valid = (pxLog->time_quality != 0U);
    xMsg.has_user   = (pxLog->user != COMM_USER_NONE);
    xMsg.user       = pxLog->user;
    xMsg.method     = (door_Method)pxLog->method;       /* cung gia tri: 1 van tay, 2 PIN, 3 he thong */
    xMsg.result     = (door_Result)pxLog->result;
    xMsg.door       = (door_DoorAction)pxLog->door;
    xMsg.reason     = pxLog->reason;

    return pb_encode(&xStream, door_AccessEvent_fields, &xMsg) ? xStream.bytes_written : 0U;
}

int CommPb_DecodeEvent(const uint8_t *pucIn, size_t uxLen, Comm_Log *pxLog)
{
    door_AccessEvent xMsg = door_AccessEvent_init_zero;
    pb_istream_t     xStream = pb_istream_from_buffer(pucIn, uxLen);

    if (!pb_decode(&xStream, door_AccessEvent_fields, &xMsg)) {
        return 0;
    }
    /* Cung mien gia tri ESP32 da kiem tra voi log 24 byte cu */
    if ((int)xMsg.method < 1 || (int)xMsg.method > 3 || (int)xMsg.result > 2 ||
        (int)xMsg.door > 2 || xMsg.reason > 255U ||
        (xMsg.has_user && xMsg.user >= COMM_USER_NONE)) {
        return 0;
    }

    memset(pxLog, 0, sizeof(*pxLog));
    pxLog->device       = xMsg.device;
    pxLog->event        = ((uint64_t)xMsg.boot_id << 32) | xMsg.counter;
    pxLog->epoch        = xMsg.epoch;
    pxLog->time_quality = xMsg.time_valid ? 1U : 0U;
    pxLog->user         = xMsg.has_user ? (uint16_t)xMsg.user : (uint16_t)COMM_USER_NONE;
    pxLog->method       = (uint8_t)xMsg.method;
    pxLog->result       = (uint8_t)xMsg.result;
    pxLog->door         = (uint8_t)xMsg.door;
    pxLog->reason       = (uint8_t)xMsg.reason;
    return 1;
}

_Static_assert(sizeof(((door_UserName *)0)->name) == COMM_NAME_MAX + 1U, "door.options: name max_size = COMM_NAME_MAX + 1");

int CommPb_DecodeUserName(const uint8_t *pucIn, size_t uxLen, uint16_t *pusId,
                          char pcName[COMM_NAME_MAX + 1U], uint8_t *pucNameLen)
{
    door_UserName xMsg = door_UserName_init_zero;
    pb_istream_t  xStream = pb_istream_from_buffer(pucIn, uxLen);
    size_t        i, n;

    if (!pb_decode(&xStream, door_UserName_fields, &xMsg) || xMsg.id >= COMM_USER_NONE) {
        return 0;                                   /* ten dai hon 16 ky tu: nanopb tu bao loi */
    }
    n = strlen(xMsg.name);                          /* 0: Edge xoa ten ID nay */
    for (i = 0U; i < n; i++) {
        if (xMsg.name[i] < 0x20 || xMsg.name[i] > 0x7E) {
            return 0;                               /* OLED chi ve duoc ASCII */
        }
    }
    *pusId = (uint16_t)xMsg.id;
    memcpy(pcName, xMsg.name, n + 1U);
    *pucNameLen = (uint8_t)n;
    return 1;
}

_Static_assert(door_CommandResult_size + 28U <= COMM_PAYLOAD_MAX && door_DoorStatus_size + 28U <= COMM_PAYLOAD_MAX,
               "ban tin khong vua khung USART1");

int CommPb_DecodeCommand(const uint8_t *pucIn, size_t uxLen, uint32_t *pulDevice, Comm_Command *pxCmd)
{
    door_Command xMsg = door_Command_init_zero;
    pb_istream_t xStream = pb_istream_from_buffer(pucIn, uxLen);

    if (!pb_decode(&xStream, door_Command_fields, &xMsg) || xMsg.user >= COMM_USER_NONE ||
        (int)xMsg.type < (int)COMM_CMD_OPEN_DOOR || (int)xMsg.type > (int)COMM_CMD_DELETE_FINGER) {
        return 0;
    }
    *pulDevice     = xMsg.device;
    pxCmd->boot    = xMsg.boot_id;
    pxCmd->counter = xMsg.counter;
    pxCmd->user    = (uint16_t)xMsg.user;
    pxCmd->type    = (uint8_t)xMsg.type;
    return 1;
}

size_t CommPb_EncodeResult(uint32_t ulCounter, uint8_t ucStatus, uint8_t *pucOut, size_t uxCap)
{
    door_CommandResult xMsg = door_CommandResult_init_zero;
    pb_ostream_t       xStream = pb_ostream_from_buffer(pucOut, uxCap);

    xMsg.device  = COMM_DEVICE_ID;
    xMsg.counter = ulCounter;
    xMsg.status  = (door_CommandStatus)ucStatus;
    return pb_encode(&xStream, door_CommandResult_fields, &xMsg) ? xStream.bytes_written : 0U;
}

size_t CommPb_EncodeStatus(const Comm_DoorStatus *pxStatus, uint8_t *pucOut, size_t uxCap)
{
    door_DoorStatus xMsg = door_DoorStatus_init_zero;
    pb_ostream_t    xStream = pb_ostream_from_buffer(pucOut, uxCap);

    xMsg.device            = COMM_DEVICE_ID;
    xMsg.lock              = (door_LockState)pxStatus->lock;
    xMsg.lock_seconds_left = pxStatus->lock_seconds_left;
    xMsg.door_open         = (pxStatus->door_open != 0U);
    xMsg.sensor_ok         = (pxStatus->sensor_ok != 0U);
    xMsg.fingerprints      = pxStatus->fingerprints;
    xMsg.firmware          = COMM_FIRMWARE_VERSION;
    return pb_encode(&xStream, door_DoorStatus_fields, &xMsg) ? xStream.bytes_written : 0U;
}

/* ================== JSON ================== */

typedef struct {
    char  *pcBuf;
    size_t uxPos;
    size_t uxCap;
    int    iOk;
} JsonOut;

static void prvPut(JsonOut *pxOut, const char *pcText)
{
    while (*pcText != '\0') {
        if (pxOut->uxPos + 1U >= pxOut->uxCap) {     /* chua 1 byte cho NUL */
            pxOut->iOk = 0;
            return;
        }
        pxOut->pcBuf[pxOut->uxPos++] = *pcText++;
    }
}

/* ,"ten":so  (ky tu dau la '{' cho truong dau tien) */
static void prvField(JsonOut *pxOut, const char *pcName, uint32_t ulValue)
{
    char    cDigits[11];
    uint8_t ucPos = sizeof(cDigits) - 1U;

    cDigits[ucPos] = '\0';
    do {
        cDigits[--ucPos] = (char)('0' + (ulValue % 10U));
        ulValue /= 10U;
    } while (ulValue != 0U);

    prvPut(pxOut, (pxOut->uxPos == 0U) ? "{\"" : ",\"");
    prvPut(pxOut, pcName);
    prvPut(pxOut, "\":");
    prvPut(pxOut, &cDigits[ucPos]);
}

size_t CommJson_EncodeEvent(const Comm_Log *pxLog, char *pcOut, size_t uxCap)
{
    JsonOut xOut = { pcOut, 0U, uxCap, (uxCap > 0U) };

    prvField(&xOut, "device", pxLog->device);
    prvField(&xOut, "boot_id", (uint32_t)(pxLog->event >> 32));
    prvField(&xOut, "counter", (uint32_t)pxLog->event);
    prvField(&xOut, "epoch", pxLog->epoch);
    prvPut(&xOut, (pxLog->time_quality != 0U) ? ",\"time_valid\":true" : ",\"time_valid\":false");
    if (pxLog->user != COMM_USER_NONE) {
        prvField(&xOut, "user", pxLog->user);       /* giong Protobuf: khong co nguoi thi bo truong */
    }
    prvField(&xOut, "method", pxLog->method);
    prvField(&xOut, "result", pxLog->result);
    prvField(&xOut, "door", pxLog->door);
    prvField(&xOut, "reason", pxLog->reason);
    prvPut(&xOut, "}");

    if (!xOut.iOk) {
        return 0U;
    }
    pcOut[xOut.uxPos] = '\0';
    return xOut.uxPos;
}
