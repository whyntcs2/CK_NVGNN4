/**
  ******************************************************************************
  * @file    comm_pb.c
  * @brief   Đóng gói / giải mã bản tin Protobuf bằng nanopb, và bản JSON để so sánh.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "comm_pb.h"
#include <string.h>
#include "pb_encode.h"
#include "pb_decode.h"
#include "door.pb.h"
#include "comm_config.h"
#include "comm_key.h"

/* Private define ------------------------------------------------------------*/
#define COMM_USER_NONE   0xFFFFU /*!< Giá trị user khi không xác định được người */

/* Kiểm tra kích thước bản tin ngay lúc biên dịch */
_Static_assert(door_AccessEvent_size <= COMM_PB_MAX, "AccessEvent khong vua khung USART1");
_Static_assert(door_AccessEvent_size + COMM_SEAL_OVERHEAD <= COMM_LOG_SEAL_MAX,
               "AccessEvent ma hoa vuot COMM_LOG_SEAL_MAX cua ESP32");

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Đóng gói 1 sự kiện ra vào thành bản tin AccessEvent.
  * @param  pxLog: sự kiện cần đóng gói
  * @param  pucOut: bộ đệm nhận kết quả
  * @param  uxCap: kích thước bộ đệm.
  * @retval Số byte của bản tin, 0 nếu lỗi.
  */
size_t CommPb_EncodeEvent(const Comm_Log *pxLog, uint8_t *pucOut, size_t uxCap)
{
    door_AccessEvent xMsg = door_AccessEvent_init_zero;
    pb_ostream_t     xStream = pb_ostream_from_buffer(pucOut, uxCap);

    xMsg.device     = pxLog->device;
    /* event gồm boot ID ở 32 bit cao và bộ đếm ở 32 bit thấp */
    xMsg.boot_id    = (uint32_t)(pxLog->event >> 32);
    xMsg.counter    = (uint32_t)pxLog->event;
    xMsg.epoch      = pxLog->epoch;
    xMsg.time_valid = (pxLog->time_quality != 0U);
    xMsg.has_user   = (pxLog->user != COMM_USER_NONE);
    xMsg.user       = pxLog->user;
    xMsg.method     = (door_Method)pxLog->method;
    xMsg.result     = (door_Result)pxLog->result;
    xMsg.door       = (door_DoorAction)pxLog->door;
    xMsg.reason     = pxLog->reason;

    return pb_encode(&xStream, door_AccessEvent_fields, &xMsg) ? xStream.bytes_written : 0U;
}

_Static_assert(sizeof(((door_UserName *)0)->name) == COMM_NAME_MAX + 1U, "door.options: name max_size = COMM_NAME_MAX + 1");

/**
  * @brief  Giải mã bản tin UserName (tên của 1 người dùng).
  * @param  pucIn: dữ liệu Protobuf
  * @param  uxLen: số byte dữ liệu
  * @param  pusId: ID người dùng
  * @param  pcName: tên, có '\0' ở cuối; rỗng nghĩa là xóa tên
  * @param  pucNameLen: số ký tự của tên.
  * @retval 1 nếu hợp lệ, 0 nếu sai định dạng hoặc tên có ký tự không in được.
  */
int CommPb_DecodeUserName(const uint8_t *pucIn, size_t uxLen, uint16_t *pusId,
                          char pcName[COMM_NAME_MAX + 1U], uint8_t *pucNameLen)
{
    door_UserName xMsg = door_UserName_init_zero;
    pb_istream_t  xStream = pb_istream_from_buffer(pucIn, uxLen);
    size_t        i, n;

    if (!pb_decode(&xStream, door_UserName_fields, &xMsg) || xMsg.id >= COMM_USER_NONE) {
        return 0;
    }
    n = strlen(xMsg.name);
    /* Màn hình OLED chỉ vẽ được ký tự ASCII in được */
    for (i = 0U; i < n; i++) {
        if (xMsg.name[i] < 0x20 || xMsg.name[i] > 0x7E) {
            return 0;
        }
    }
    *pusId = (uint16_t)xMsg.id;
    memcpy(pcName, xMsg.name, n + 1U);
    *pucNameLen = (uint8_t)n;
    return 1;
}

_Static_assert(door_CommandResult_size + 28U <= COMM_PAYLOAD_MAX && door_DoorStatus_size + 28U <= COMM_PAYLOAD_MAX,
               "ban tin khong vua khung USART1");

/**
  * @brief  Giải mã bản tin Command (lệnh từ xa).
  * @note   Chỉ kiểm tra loại lệnh và ID. Bên gọi tự so device, boot, counter với IV.
  * @param  pucIn: dữ liệu Protobuf
  * @param  uxLen: số byte dữ liệu
  * @param  pulDevice: ID thiết bị ghi trong lệnh
  * @param  pxCmd: lệnh đã giải mã.
  * @retval 1 nếu giải mã được, 0 nếu không hợp lệ.
  */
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

/**
  * @brief  Đóng gói kết quả của 1 lệnh từ xa (CommandResult).
  * @param  ulCounter: số thứ tự của lệnh
  * @param  ucStatus: kết quả COMM_CMD_DONE, COMM_CMD_FAILED hoặc COMM_CMD_REJECT_xxx
  * @param  pucOut: bộ đệm nhận kết quả
  * @param  uxCap: kích thước bộ đệm.
  * @retval Số byte của bản tin, 0 nếu lỗi.
  */
size_t CommPb_EncodeResult(uint32_t ulCounter, uint8_t ucStatus, uint8_t *pucOut, size_t uxCap)
{
    door_CommandResult xMsg = door_CommandResult_init_zero;
    pb_ostream_t       xStream = pb_ostream_from_buffer(pucOut, uxCap);

    xMsg.device  = COMM_DEVICE_ID;
    xMsg.counter = ulCounter;
    xMsg.status  = (door_CommandStatus)ucStatus;
    return pb_encode(&xStream, door_CommandResult_fields, &xMsg) ? xStream.bytes_written : 0U;
}

/**
  * @brief  Đóng gói trạng thái khóa cửa (DoorStatus).
  * @param  pxStatus: trạng thái hiện tại
  * @param  pucOut: bộ đệm nhận kết quả
  * @param  uxCap: kích thước bộ đệm.
  * @retval Số byte của bản tin, 0 nếu lỗi.
  */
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

#ifdef COMM_BENCH

/* JSON (only for benchmark) -------------------------------------------------*/
/**
  * @brief  Bộ đệm ghi chuỗi JSON
  */
typedef struct {
    char  *pcBuf; /*!< Vùng nhớ chứa chuỗi */
    size_t uxPos; /*!< Vị trí ghi tiếp theo */
    size_t uxCap; /*!< Kích thước vùng nhớ */
    int    iOk;   /*!< 0: đã bị tràn */
} JsonOut;

/**
  * @brief  Nối 1 chuỗi vào bộ đệm JSON.
  * @param  pxOut: bộ đệm JSON
  * @param  pcText: chuỗi cần nối.
  * @retval None
  */
static void prvPut(JsonOut *pxOut, const char *pcText)
{
    while (*pcText != '\0') {
        if (pxOut->uxPos + 1U >= pxOut->uxCap) { /* Chừa 1 byte cho '\0' */
            pxOut->iOk = 0;
            return;
        }
        pxOut->pcBuf[pxOut->uxPos++] = *pcText++;
    }
}

/**
  * @brief  Nối 1 trường dạng "tên":số vào bộ đệm JSON.
  * @param  pxOut: bộ đệm JSON
  * @param  pcName: tên trường
  * @param  ulValue: giá trị của trường.
  * @retval None
  */
static void prvField(JsonOut *pxOut, const char *pcName, uint32_t ulValue)
{
    char    cDigits[11];
    uint8_t ucPos = sizeof(cDigits) - 1U;

    cDigits[ucPos] = '\0';
    /* Tách từng chữ số, ghi từ cuối lên */
    do {
        cDigits[--ucPos] = (char)('0' + (ulValue % 10U));
        ulValue /= 10U;
    } while (ulValue != 0U);

    prvPut(pxOut, (pxOut->uxPos == 0U) ? "{\"" : ",\"");
    prvPut(pxOut, pcName);
    prvPut(pxOut, "\":");
    prvPut(pxOut, &cDigits[ucPos]);
}

/**
  * @brief  Đóng gói 1 sự kiện thành JSON, cùng tên trường với door.proto.
  * @param  pxLog: sự kiện cần đóng gói
  * @param  pcOut: bộ đệm nhận chuỗi
  * @param  uxCap: kích thước bộ đệm.
  * @retval Số ký tự của chuỗi (không tính '\0'), 0 nếu không đủ chỗ.
  */
size_t CommJson_EncodeEvent(const Comm_Log *pxLog, char *pcOut, size_t uxCap)
{
    JsonOut xOut = { pcOut, 0U, uxCap, (uxCap > 0U) };

    prvField(&xOut, "device", pxLog->device);
    prvField(&xOut, "boot_id", (uint32_t)(pxLog->event >> 32));
    prvField(&xOut, "counter", (uint32_t)pxLog->event);
    prvField(&xOut, "epoch", pxLog->epoch);
    prvPut(&xOut, (pxLog->time_quality != 0U) ? ",\"time_valid\":true" : ",\"time_valid\":false");
    if (pxLog->user != COMM_USER_NONE) {
        prvField(&xOut, "user", pxLog->user);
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
#endif
