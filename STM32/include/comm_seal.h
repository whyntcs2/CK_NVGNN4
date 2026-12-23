/**
  ******************************************************************************
  * @file    comm_seal.h
  * @brief   Khai báo hàm mã hóa / giải mã bản tin đầu cuối giữa STM32 và Edge.
  *          ESP32 chỉ chuyển tiếp, không có khóa nên không đọc được nội dung.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef COMM_SEAL_H
#define COMM_SEAL_H

/* Includes ------------------------------------------------------------------*/
#include <stddef.h>
#include <stdint.h>
#include "comm_protocol.h"
#include "comm_pb.h"

/* Exported functions --------------------------------------------------------*/
void   CommSeal_Init(void);

size_t CommSeal_Event(const Comm_Log *pxLog, uint8_t *pucOut, size_t uxCap);

int    CommSeal_OpenName(Comm_Frame *pxFrame, uint32_t ulBoot, uint8_t *pucId, uint32_t *pulT,
                         char pcName[COMM_NAME_MAX + 1U], uint8_t *pucLen);

size_t CommSeal_Up(uint8_t ucType, uint32_t ulBoot, uint32_t ulCounter, uint8_t *pucOut, size_t uxLen);

int    CommSeal_OpenCommand(Comm_Frame *pxFrame, Comm_Command *pxCmd);

#endif /* COMM_SEAL_H */
