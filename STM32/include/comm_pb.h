/**
  ******************************************************************************
  * @file    comm_pb.h
  * @brief   Khai báo hàm đóng gói / giải mã các bản tin Protobuf (proto/door.proto).
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef COMM_PB_H
#define COMM_PB_H

/* Includes ------------------------------------------------------------------*/
#include <stddef.h>
#include <stdint.h>
#include "comm_protocol.h"

/* Exported constants --------------------------------------------------------*/
#define COMM_PB_MAX      (COMM_PAYLOAD_MAX - 32U) /*!< Bản tin lớn nhất, chừa 32 byte cho header và tag */

#ifdef COMM_BENCH
#define COMM_JSON_MAX    192U /*!< Bộ đệm cho 1 AccessEvent dạng JSON */
#endif

/* Loại lệnh từ xa (CommandType) */
#define COMM_CMD_OPEN_DOOR          1U /*!< Mở cửa */
#define COMM_CMD_DELETE_USER        2U /*!< Xóa người: cả vân tay và PIN */
#define COMM_CMD_DELETE_FINGER      3U /*!< Chỉ xóa vân tay, giữ PIN */
/* Kết quả của lệnh từ xa (CommandStatus) */
#define COMM_CMD_DONE               0U /*!< Đã thực hiện */
#define COMM_CMD_REJECT_LOCKED      1U /*!< Từ chối vì khóa đang bị khóa tạm */
#define COMM_CMD_REJECT_REPLAY      2U /*!< Từ chối vì lệnh cũ bị phát lại */
#define COMM_CMD_REJECT_INVALID     3U /*!< Nội dung lệnh không hợp lệ */
#define COMM_CMD_FAILED             4U /*!< Đang bận hoặc thực hiện bị lỗi */
/* Trạng thái khóa (LockState) */
#define COMM_LOCK_NORMAL            0U /*!< Bình thường */
#define COMM_LOCK_LOCKED            1U /*!< Đang khóa tạm vì nhập sai nhiều lần */
#define COMM_LOCK_OTA               2U /*!< Đang cập nhật firmware */

/* Exported types ------------------------------------------------------------*/
/**
  * @brief  Lệnh từ xa sau khi giải mã
  */
typedef struct {
    uint32_t boot;    /*!< Boot ID của STM32 mà lệnh nhắm tới */
    uint32_t counter; /*!< Số thứ tự lệnh (24 bit), chỉ tăng */
    uint16_t user;    /*!< ID cần xóa (với lệnh xóa) */
    uint8_t  type;    /*!< Loại lệnh COMM_CMD_xxx */
} Comm_Command;

/**
  * @brief  Trạng thái khóa gửi lên Edge
  */
typedef struct {
    uint32_t lock_seconds_left; /*!< Số giây còn lại của lần khóa tạm */
    uint16_t fingerprints;      /*!< Số mẫu vân tay trong AS608 */
    uint8_t  lock;              /*!< Trạng thái COMM_LOCK_xxx */
    uint8_t  door_open;         /*!< 1: servo đang mở cửa */
    uint8_t  sensor_ok;         /*!< 1: AS608 giao tiếp tốt */
} Comm_DoorStatus;

#ifdef __cplusplus
extern "C" {
#endif

/* Exported functions --------------------------------------------------------*/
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

#endif /* COMM_PB_H */
