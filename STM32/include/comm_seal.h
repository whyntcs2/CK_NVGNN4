#ifndef COMM_SEAL_H
#define COMM_SEAL_H

#include <stddef.h>
#include <stdint.h>
#include "comm_protocol.h"
#include "comm_pb.h"

void   CommSeal_Init(void);

size_t CommSeal_Event(const Comm_Log *pxLog, uint8_t *pucOut, size_t uxCap);

int    CommSeal_OpenName(Comm_Frame *pxFrame, uint32_t ulBoot, uint8_t *pucId, uint32_t *pulT,
                         char pcName[COMM_NAME_MAX + 1U], uint8_t *pucLen);

size_t CommSeal_Up(uint8_t ucType, uint32_t ulBoot, uint32_t ulCounter, uint8_t *pucOut, size_t uxLen);

int    CommSeal_OpenCommand(Comm_Frame *pxFrame, Comm_Command *pxCmd);

#endif
