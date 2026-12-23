/**
  ******************************************************************************
  * @file    comm_seal.c
  * @brief   Mã hóa bản tin gửi lên Edge và giải mã bản tin Edge gửi xuống (AES-128-GCM).
  *          Bố cục payload và IV được mô tả trong comm_key.h.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "comm_seal.h"
#include <string.h>
#include "comm_pb.h"
#include "comm_key.h"
#include "aes_gcm.h"
#include "comm_config.h"

_Static_assert(COMM_SEAL_HDR == AES_GCM_IV_BYTES && COMM_SEAL_TAG == AES_GCM_TAG_BYTES, "bo cuc khung");

/* Private variables ---------------------------------------------------------*/
static AesGcm xCtx;     /*!< Khóa chiều lên (STM32 -> Edge) */
static AesGcm xCtxDown; /*!< Khóa chiều xuống (Edge -> STM32) */

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Nạp 2 khóa AES. Gọi 1 lần trước khi tạo task.
  * @param  None
  * @retval None
  */
void CommSeal_Init(void)
{
    static const uint8_t ucKey[AES_GCM_KEY_BYTES] = COMM_AES_KEY;
    static const uint8_t ucKeyDown[AES_GCM_KEY_BYTES] = COMM_AES_KEY_DOWN;

    AesGcm_Init(&xCtx, ucKey);
    AesGcm_Init(&xCtxDown, ucKeyDown);
}

/**
  * @brief  Đóng gói và mã hóa 1 sự kiện ra vào thành payload khung LOG.
  * @param  pxLog: sự kiện cần gửi
  * @param  pucOut: bộ đệm nhận payload
  * @param  uxCap: kích thước bộ đệm.
  * @retval Số byte payload, 0 nếu lỗi.
  */
size_t CommSeal_Event(const Comm_Log *pxLog, uint8_t *pucOut, size_t uxCap)
{
    size_t uxLen;

    if (uxCap < COMM_SEAL_OVERHEAD) {
        return 0U;
    }
    /* Ghi Protobuf vào đúng vị trí trong payload rồi mã hóa tại chỗ */
    uxLen = CommPb_EncodeEvent(pxLog, pucOut + COMM_SEAL_HDR, uxCap - COMM_SEAL_OVERHEAD);
    if (uxLen == 0U) {
        return 0U;
    }
    /* IV = device
       boot ID
       bộ đếm, không trùng nhau giữa các sự kiện */
    Comm_PutLe(pucOut, pxLog->device, 4);
    Comm_PutLe(pucOut + 4, pxLog->event >> 32, 4);
    Comm_PutLe(pucOut + 8, pxLog->event & 0xFFFFFFFFUL, 4);
    AesGcm_Encrypt(&xCtx, pucOut, NULL, 0U, pucOut + COMM_SEAL_HDR, pucOut + COMM_SEAL_HDR, uxLen,
                   pucOut + COMM_SEAL_HDR + uxLen);
    return uxLen + COMM_SEAL_OVERHEAD;
}

/**
  * @brief  Mã hóa tại chỗ kết quả lệnh hoặc trạng thái cửa.
  * @note   Bản tin Protobuf phải được ghi sẵn ở pucOut + COMM_SEAL_HDR.
  * @param  ucType: loại khung, được xác thực kèm (AAD) để không thể đổi loại
  * @param  ulBoot: boot ID hiện tại
  * @param  ulCounter: bộ đếm, dùng chung với sự kiện nên không trùng IV
  * @param  pucOut: bộ đệm chứa bản tin và nhận payload
  * @param  uxLen: số byte của bản tin Protobuf.
  * @retval Số byte payload, 0 nếu độ dài không hợp lệ.
  */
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

/**
  * @brief  Giải mã và kiểm tra khung lệnh từ xa.
  * @note   Payload của khung bị ghi đè khi giải mã. Hàm này không chống phát lại,
  *   task Comm tự kiểm tra boot ID và số thứ tự.
  * @param  pxFrame: khung CMD nhận được
  * @param  pxCmd: lệnh đã giải mã.
  * @retval 1: hợp lệ; 0: sai header hoặc tag, phải bỏ im lặng;
  *   -1: tag đúng nhưng nội dung sai, pxCmd->counter dùng được để trả lời.
  */
int CommSeal_OpenCommand(Comm_Frame *pxFrame, Comm_Command *pxCmd)
{
    uint8_t  *p = pxFrame->payload;
    uint32_t  ulDevice;
    size_t    n;

    /* Kiểm tra header trước khi giải mã */
    if (pxFrame->length <= COMM_SEAL_OVERHEAD || p[11] != COMM_SEAL_CMD_INDEX ||
        Comm_GetLe(p, 4) != COMM_DEVICE_ID) {
        return 0;
    }
    n = pxFrame->length - COMM_SEAL_OVERHEAD;
    if (!AesGcm_Decrypt(&xCtxDown, p, NULL, 0U, p + COMM_SEAL_HDR, p + COMM_SEAL_HDR, n, p + COMM_SEAL_HDR + n)) {
        return 0;
    }
    memset(pxCmd, 0, sizeof(*pxCmd));
    /* Lấy boot ID và số thứ tự từ IV (đã được tag xác thực) */
    pxCmd->boot    = (uint32_t)Comm_GetLe(p + 4, 4);
    pxCmd->counter = (uint32_t)Comm_GetLe(p + 8, 3);
    {
        Comm_Command xIn;
        /* Nội dung bên trong phải khớp với IV */
        if (!CommPb_DecodeCommand(p + COMM_SEAL_HDR, n, &ulDevice, &xIn) || ulDevice != COMM_DEVICE_ID ||
            xIn.boot != pxCmd->boot || xIn.counter != pxCmd->counter) {
            return -1;
        }
        *pxCmd = xIn;
    }
    return 1;
}

/**
  * @brief  Giải mã và kiểm tra khung tên người dùng.
  * @note   Payload của khung bị ghi đè khi giải mã.
  * @param  pxFrame: khung USER nhận được
  * @param  ulBoot: boot ID hiện tại, khung của lần khởi động khác bị bỏ
  * @param  pucId: ID người dùng
  * @param  pulT: số phiên bản của tên (24 bit), bên gọi dùng để bỏ tên cũ
  * @param  pcName: tên, có '\0' ở cuối
  * @param  pucLen: số ký tự của tên, 0 nghĩa là xóa tên.
  * @retval 1 nếu hợp lệ, 0 nếu phải bỏ khung.
  */
int CommSeal_OpenName(Comm_Frame *pxFrame, uint32_t ulBoot, uint8_t *pucId, uint32_t *pulT,
                      char pcName[COMM_NAME_MAX + 1U], uint8_t *pucLen)
{
    uint8_t *p = pxFrame->payload;
    uint16_t usId;
    size_t   n;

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
