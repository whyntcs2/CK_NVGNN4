#ifndef COMM_SEAL_H
#define COMM_SEAL_H

/* Dong goi su kien thanh payload khung LOG: Protobuf -> AES-128-GCM (bo cuc trong comm_key.h),
 * va mo khung bang ten chieu xuong (khoa rieng). */

#include <stddef.h>
#include <stdint.h>
#include "comm_protocol.h"
#include "comm_pb.h"

/* Goi 1 lan truoc khi tao task (mo rong 2 khoa, tinh H) */
void   CommSeal_Init(void);

/* Tra so byte payload, 0 neu loi. Goi duoc tu nhieu task (chi doc context) */
size_t CommSeal_Event(const Comm_Log *pxLog, uint8_t *pucOut, size_t uxCap);

/* Khung USER (ten 1 nguoi, bo cuc trong comm_key.h): kiem tra device, boot ID = ulBoot (ban tin cua
 * lan khoi dong truoc bi bo), id 0..31, tag, UserName.id = id cua IV. Ten rong (*pucLen = 0) = xoa ten.
 * Tra 1 neu hop le; 0: bo khung (payload co the da bi giai ma tai cho). Chong phat lai theo T: ben goi */
int    CommSeal_OpenName(Comm_Frame *pxFrame, uint32_t ulBoot, uint8_t *pucId, uint32_t *pulT,
                         char pcName[COMM_NAME_MAX + 1U], uint8_t *pucLen);

/* CMD_RESULT / LOCK_STATUS: Protobuf (uxLen byte) da nam san o pucOut + COMM_SEAL_HDR.
 * Ghi IV (device, ulBoot, ulCounter), ma hoa tai cho voi AAD = ucType. Tra do dai payload */
size_t CommSeal_Up(uint8_t ucType, uint32_t ulBoot, uint32_t ulCounter, uint8_t *pucOut, size_t uxLen);

/* Khung CMD -> pxCmd (boot / counter lay tu IV, da xac thuc). Khong xet boot ID / phat lai (task_comm lam).
 *  1: hop le.  0: sai header / tag -> bo im lang (khong tin duoc counter).
 * -1: tag dung nhung noi dung sai (pxCmd->counter dung de tra REJECT_INVALID). */
int    CommSeal_OpenCommand(Comm_Frame *pxFrame, Comm_Command *pxCmd);

#endif /* COMM_SEAL_H */
