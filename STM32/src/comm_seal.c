/* Protobuf + AES-128-GCM: khung LOG / ket qua / trang thai (chieu len), ten + lenh (chieu xuong). Xem comm_seal.h, comm_key.h. */
#include "comm_seal.h"
#include <string.h>
#include "comm_pb.h"
#include "comm_key.h"
#include "aes_gcm.h"
#include "comm_config.h"

_Static_assert(COMM_SEAL_HDR == AES_GCM_IV_BYTES && COMM_SEAL_TAG == AES_GCM_TAG_BYTES, "bo cuc khung");

static AesGcm xCtx;         /* chieu len: log */
static AesGcm xCtxDown;     /* chieu xuong: ten + lenh */

void CommSeal_Init(void)
{
    static const uint8_t ucKey[AES_GCM_KEY_BYTES] = COMM_AES_KEY;
    static const uint8_t ucKeyDown[AES_GCM_KEY_BYTES] = COMM_AES_KEY_DOWN;

    AesGcm_Init(&xCtx, ucKey);
    AesGcm_Init(&xCtxDown, ucKeyDown);
}

size_t CommSeal_Event(const Comm_Log *pxLog, uint8_t *pucOut, size_t uxCap)
{
    size_t uxLen;

    if (uxCap < COMM_SEAL_OVERHEAD) {
        return 0U;
    }
    /* Protobuf ghi thang vao cho cua no trong payload roi ma hoa tai cho: khong can bo dem rieng */
    uxLen = CommPb_EncodeEvent(pxLog, pucOut + COMM_SEAL_HDR, uxCap - COMM_SEAL_OVERHEAD);
    if (uxLen == 0U) {
        return 0U;
    }
    Comm_PutLe(pucOut, pxLog->device, 4);
    Comm_PutLe(pucOut + 4, pxLog->event >> 32, 4);          /* boot ID */
    Comm_PutLe(pucOut + 8, pxLog->event & 0xFFFFFFFFUL, 4); /* bo dem */
    AesGcm_Encrypt(&xCtx, pucOut, NULL, 0U, pucOut + COMM_SEAL_HDR, pucOut + COMM_SEAL_HDR, uxLen,
                   pucOut + COMM_SEAL_HDR + uxLen);
    return uxLen + COMM_SEAL_OVERHEAD;
}

size_t CommSeal_Up(uint8_t ucType, uint32_t ulBoot, uint32_t ulCounter, uint8_t *pucOut, size_t uxLen)
{
    if (uxLen == 0U || uxLen + COMM_SEAL_OVERHEAD > COMM_PAYLOAD_MAX) {
        return 0U;
    }
    Comm_PutLe(pucOut, COMM_DEVICE_ID, 4);
    Comm_PutLe(pucOut + 4, ulBoot, 4);
    Comm_PutLe(pucOut + 8, ulCounter, 4);
    AesGcm_Encrypt(&xCtx, pucOut, &ucType, 1U, pucOut + COMM_SEAL_HDR, pucOut + COMM_SEAL_HDR, uxLen,
                   pucOut + COMM_SEAL_HDR + uxLen);
    return uxLen + COMM_SEAL_OVERHEAD;
}

int CommSeal_OpenCommand(Comm_Frame *pxFrame, Comm_Command *pxCmd)
{
    uint8_t  *p = pxFrame->payload;
    uint32_t  ulDevice;
    size_t    n;

    if (pxFrame->length <= COMM_SEAL_OVERHEAD || p[11] != COMM_SEAL_CMD_INDEX ||
        Comm_GetLe(p, 4) != COMM_DEVICE_ID) {
        return 0;
    }
    n = pxFrame->length - COMM_SEAL_OVERHEAD;
    if (!AesGcm_Decrypt(&xCtxDown, p, NULL, 0U, p + COMM_SEAL_HDR, p + COMM_SEAL_HDR, n, p + COMM_SEAL_HDR + n)) {
        return 0;
    }
    memset(pxCmd, 0, sizeof(*pxCmd));
    pxCmd->boot    = (uint32_t)Comm_GetLe(p + 4, 4);
    pxCmd->counter = (uint32_t)Comm_GetLe(p + 8, 3);
    {
        Comm_Command xIn;
        if (!CommPb_DecodeCommand(p + COMM_SEAL_HDR, n, &ulDevice, &xIn) || ulDevice != COMM_DEVICE_ID ||
            xIn.boot != pxCmd->boot || xIn.counter != pxCmd->counter) {
            return -1;
        }
        *pxCmd = xIn;
    }
    return 1;
}

int CommSeal_OpenName(Comm_Frame *pxFrame, uint32_t ulBoot, uint8_t *pucId, uint32_t *pulT,
                      char pcName[COMM_NAME_MAX + 1U], uint8_t *pucLen)
{
    uint8_t *p = pxFrame->payload;
    uint16_t usId;
    size_t   n;

    /* Ten rong cua ID 0 ma hoa thanh 0 byte Protobuf: do dai dung bang COMM_SEAL_OVERHEAD van hop le */
    if (pxFrame->length < COMM_SEAL_OVERHEAD || p[11] >= COMM_USER_MAX ||
        Comm_GetLe(p, 4) != COMM_DEVICE_ID || Comm_GetLe(p + 4, 4) != ulBoot) {
        return 0;
    }
    n = pxFrame->length - COMM_SEAL_OVERHEAD;
    if (!AesGcm_Decrypt(&xCtxDown, p, NULL, 0U, p + COMM_SEAL_HDR, p + COMM_SEAL_HDR, n, p + COMM_SEAL_HDR + n) ||
        !CommPb_DecodeUserName(p + COMM_SEAL_HDR, n, &usId, pcName, pucLen) || usId != p[11]) {
        return 0;
    }
    *pucId = p[11];
    *pulT  = (uint32_t)Comm_GetLe(p + 8, 3);
    return 1;
}
