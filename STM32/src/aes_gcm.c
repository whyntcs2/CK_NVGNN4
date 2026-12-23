/**
  ******************************************************************************
  * @file    aes_gcm.c
  * @brief   AES-128-GCM chạy bằng phần mềm (NIST SP 800-38D), bản gọn cho STM32F103.
  *          GCM chỉ cần chiều mã hóa của AES cho cả mã hóa lẫn giải mã.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "aes_gcm.h"
#include <string.h>

/* Private variables ---------------------------------------------------------*/
/* Bảng thay thế S-box của AES */
static const uint8_t ucSbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16,
};

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Nhân 1 byte với 2 trong trường GF(2^8) của AES.
  * @param  x: byte cần nhân.
  * @retval Kết quả phép nhân.
  */
static uint8_t prvXtime(uint8_t x)
{
    return (uint8_t)((x << 1) ^ ((uint8_t)(0U - (x >> 7)) & 0x1BU));
}

/**
  * @brief  Mã hóa 1 khối 16 byte bằng AES-128.
  * @param  pucRk: 11 khóa vòng (176 byte)
  * @param  pucIn: khối cần mã hóa
  * @param  pucOut: khối kết quả, được phép trùng pucIn.
  * @retval None
  */
static void prvAesBlock(const uint8_t *pucRk, const uint8_t pucIn[16], uint8_t pucOut[16])
{
    uint8_t s[16], t[16];
    uint8_t r, c, i, a0, a1, a2, a3, u;

    /* Vòng 0: chỉ cộng khóa */
    for (i = 0U; i < 16U; i++) {
        s[i] = pucIn[i] ^ pucRk[i];
    }
    for (r = 1U; r <= 10U; r++) {
        /* SubBytes và ShiftRows */
        for (c = 0U; c < 4U; c++) {
            for (i = 0U; i < 4U; i++) {
                t[c * 4U + i] = ucSbox[s[((c + i) & 3U) * 4U + i]];
            }
        }
        /* MixColumns, vòng cuối không có bước này */
        if (r != 10U) {
            for (c = 0U; c < 16U; c += 4U) {
                a0 = t[c]; a1 = t[c + 1U]; a2 = t[c + 2U]; a3 = t[c + 3U];
                u = a0 ^ a1 ^ a2 ^ a3;
                t[c]      = a0 ^ u ^ prvXtime(a0 ^ a1);
                t[c + 1U] = a1 ^ u ^ prvXtime(a1 ^ a2);
                t[c + 2U] = a2 ^ u ^ prvXtime(a2 ^ a3);
                t[c + 3U] = a3 ^ u ^ prvXtime(a3 ^ a0);
            }
        }
        /* AddRoundKey */
        for (i = 0U; i < 16U; i++) {
            s[i] = t[i] ^ pucRk[r * 16U + i];
        }
    }
    memcpy(pucOut, s, 16U);
}

/**
  * @brief  Nhân khối y với khóa băm H trong trường GF(2^128).
  * @param  pxCtx: ngữ cảnh chứa khóa băm H
  * @param  y: khối cần nhân, kết quả ghi đè lên chính nó.
  * @retval None
  */
static void prvGfMulH(const AesGcm *pxCtx, uint8_t y[16])
{
    uint32_t x[4], z[4] = { 0U, 0U, 0U, 0U }, v[4], m;
    uint8_t  i;

    for (i = 0U; i < 4U; i++) {
        x[i] = ((uint32_t)y[4U * i] << 24) | ((uint32_t)y[4U * i + 1U] << 16) |
               ((uint32_t)y[4U * i + 2U] << 8) | y[4U * i + 3U];
        v[i] = pxCtx->h[i];
    }
    for (i = 0U; i < 128U; i++) {
        /* Dùng mặt nạ bit thay cho if để thời gian chạy không phụ thuộc dữ liệu */
        m = 0U - ((x[i >> 5] >> (31U - (i & 31U))) & 1U);
        z[0] ^= v[0] & m; z[1] ^= v[1] & m; z[2] ^= v[2] & m; z[3] ^= v[3] & m;
        m = 0U - (v[3] & 1U);
        v[3] = (v[3] >> 1) | (v[2] << 31);
        v[2] = (v[2] >> 1) | (v[1] << 31);
        v[1] = (v[1] >> 1) | (v[0] << 31);
        v[0] = (v[0] >> 1) ^ (0xE1000000UL & m);
    }
    for (i = 0U; i < 4U; i++) {
        y[4U * i]      = (uint8_t)(z[i] >> 24);
        y[4U * i + 1U] = (uint8_t)(z[i] >> 16);
        y[4U * i + 2U] = (uint8_t)(z[i] >> 8);
        y[4U * i + 3U] = (uint8_t)z[i];
    }
}

/**
  * @brief  Cập nhật giá trị băm GHASH với một đoạn dữ liệu.
  * @note   Khối cuối thiếu byte thì coi như được đệm 0.
  * @param  pxCtx: ngữ cảnh chứa khóa băm H
  * @param  y: giá trị băm hiện tại, được cập nhật tại chỗ
  * @param  pucData: dữ liệu cần băm
  * @param  uxLen: số byte dữ liệu.
  * @retval None
  */
static void prvGhash(const AesGcm *pxCtx, uint8_t y[16], const uint8_t *pucData, size_t uxLen)
{
    size_t i;

    for (i = 0U; i < uxLen; i++) {
        y[i & 15U] ^= pucData[i];
        if ((i & 15U) == 15U || i + 1U == uxLen) {
            prvGfMulH(pxCtx, y);
        }
    }
}

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Tính sẵn 11 khóa vòng và khóa băm H từ khóa AES.
  * @param  pxCtx: ngữ cảnh cần khởi tạo
  * @param  pucKey: khóa AES 16 byte.
  * @retval None
  */
void AesGcm_Init(AesGcm *pxCtx, const uint8_t pucKey[AES_GCM_KEY_BYTES])
{
    static const uint8_t ucRcon[10] = { 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1B, 0x36 };
    uint8_t *rk = pxCtx->rk;
    uint8_t  t[4], u, h[16];
    uint8_t  i, j;

    memcpy(rk, pucKey, 16U);
    /* Mở rộng khóa */
    for (i = 16U; i < 176U; i += 4U) {
        memcpy(t, &rk[i - 4U], 4U);
        /* Đầu mỗi khóa vòng: RotWord, SubWord rồi cộng Rcon */
        if ((i & 15U) == 0U) {
            u = t[0];
            t[0] = ucSbox[t[1]] ^ ucRcon[(i >> 4) - 1U];
            t[1] = ucSbox[t[2]];
            t[2] = ucSbox[t[3]];
            t[3] = ucSbox[u];
        }
        for (j = 0U; j < 4U; j++) {
            rk[i + j] = rk[i - 16U + j] ^ t[j];
        }
    }

    /* H = AES(K, khối toàn 0) */
    memset(h, 0, sizeof(h));
    prvAesBlock(rk, h, h);
    for (i = 0U; i < 4U; i++) {
        pxCtx->h[i] = ((uint32_t)h[4U * i] << 24) | ((uint32_t)h[4U * i + 1U] << 16) |
                      ((uint32_t)h[4U * i + 2U] << 8) | h[4U * i + 3U];
    }
}

/**
  * @brief  Phần chung của mã hóa và giải mã: AES-CTR kết hợp GHASH.
  * @param  pxCtx: ngữ cảnh đã khởi tạo
  * @param  pucIv: IV 12 byte
  * @param  pucAad: dữ liệu chỉ xác thực, không mã hóa
  * @param  uxAadLen: số byte của AAD
  * @param  pucIn: dữ liệu vào
  * @param  pucOut: dữ liệu ra, được phép trùng pucIn
  * @param  uxLen: số byte dữ liệu
  * @param  iEncrypt: 1: mã hóa, 0: giải mã
  * @param  pucTag: nơi ghi tag 16 byte tính được.
  * @retval None
  */
static void prvCrypt(const AesGcm *pxCtx, const uint8_t *pucIv, const uint8_t *pucAad, size_t uxAadLen,
                     const uint8_t *pucIn, uint8_t *pucOut, size_t uxLen, int iEncrypt, uint8_t pucTag[16])
{
    uint8_t  cb[16], ks[16], y[16];
    uint64_t ullBits;
    size_t   uxOff, i, n;

    memset(y, 0, sizeof(y));
    prvGhash(pxCtx, y, pucAad, uxAadLen);

    /* Khối đếm ban đầu J0 = IV
       00000001 */
    memcpy(cb, pucIv, 12U);
    cb[12] = 0U; cb[13] = 0U; cb[14] = 0U; cb[15] = 1U;
    for (uxOff = 0U; uxOff < uxLen; uxOff += 16U) {
        n = (uxLen - uxOff < 16U) ? (uxLen - uxOff) : 16U;
        /* Tăng bộ đếm 32 bit ở cuối khối */
        for (i = 15U; i >= 12U; i--) {
            if (++cb[i] != 0U) { break; }
        }
        prvAesBlock(pxCtx->rk, cb, ks);
        /* GHASH luôn tính trên bản mã, nên khi giải mã phải băm trước khi ghi đè */
        if (!iEncrypt) { prvGhash(pxCtx, y, pucIn + uxOff, n); }
        for (i = 0U; i < n; i++) {
            pucOut[uxOff + i] = pucIn[uxOff + i] ^ ks[i];
        }
        if (iEncrypt) { prvGhash(pxCtx, y, pucOut + uxOff, n); }
    }

    /* Khối cuối của GHASH: độ dài AAD và độ dài dữ liệu, tính bằng bit */
    ullBits = (uint64_t)uxAadLen * 8U;
    for (i = 0U; i < 8U; i++) { y[i] ^= (uint8_t)(ullBits >> (56U - 8U * i)); }
    ullBits = (uint64_t)uxLen * 8U;
    for (i = 0U; i < 8U; i++) { y[8U + i] ^= (uint8_t)(ullBits >> (56U - 8U * i)); }
    prvGfMulH(pxCtx, y);

    /* tag = GHASH xor AES(K, J0) */
    cb[12] = 0U; cb[13] = 0U; cb[14] = 0U; cb[15] = 1U;
    prvAesBlock(pxCtx->rk, cb, ks);
    for (i = 0U; i < 16U; i++) {
        pucTag[i] = y[i] ^ ks[i];
    }
}

/**
  * @brief  Mã hóa dữ liệu và tạo tag xác thực.
  * @note   Không được dùng lại cùng 1 IV với cùng 1 khóa.
  * @param  pxCtx: ngữ cảnh đã khởi tạo
  * @param  pucIv: IV 12 byte
  * @param  pucAad: dữ liệu chỉ xác thực, NULL nếu không có
  * @param  uxAadLen: số byte của AAD
  * @param  pucIn: bản rõ
  * @param  pucOut: bản mã, được phép trùng pucIn
  * @param  uxLen: số byte dữ liệu
  * @param  pucTag: nơi ghi tag 16 byte.
  * @retval None
  */
void AesGcm_Encrypt(const AesGcm *pxCtx, const uint8_t pucIv[AES_GCM_IV_BYTES],
                    const uint8_t *pucAad, size_t uxAadLen,
                    const uint8_t *pucIn, uint8_t *pucOut, size_t uxLen,
                    uint8_t pucTag[AES_GCM_TAG_BYTES])
{
    prvCrypt(pxCtx, pucIv, pucAad, uxAadLen, pucIn, pucOut, uxLen, 1, pucTag);
}

/**
  * @brief  Giải mã dữ liệu và kiểm tra tag xác thực.
  * @param  pxCtx: ngữ cảnh đã khởi tạo
  * @param  pucIv: IV 12 byte
  * @param  pucAad: dữ liệu chỉ xác thực, NULL nếu không có
  * @param  uxAadLen: số byte của AAD
  * @param  pucIn: bản mã
  * @param  pucOut: bản rõ, được phép trùng pucIn
  * @param  uxLen: số byte dữ liệu
  * @param  pucTag: tag 16 byte nhận được.
  * @retval 1 nếu tag đúng, 0 nếu tag sai (khi đó pucOut bị xóa về 0).
  */
int AesGcm_Decrypt(const AesGcm *pxCtx, const uint8_t pucIv[AES_GCM_IV_BYTES],
                   const uint8_t *pucAad, size_t uxAadLen,
                   const uint8_t *pucIn, uint8_t *pucOut, size_t uxLen,
                   const uint8_t pucTag[AES_GCM_TAG_BYTES])
{
    uint8_t ucCalc[16], ucDiff = 0U, i;

    prvCrypt(pxCtx, pucIv, pucAad, uxAadLen, pucIn, pucOut, uxLen, 0, ucCalc);
    /* So sánh đủ 16 byte để thời gian chạy không lộ vị trí byte sai */
    for (i = 0U; i < 16U; i++) {
        ucDiff |= ucCalc[i] ^ pucTag[i];
    }
    if (ucDiff != 0U) {
        /* Không để lộ bản rõ chưa được xác thực */
        memset(pucOut, 0, uxLen);
        return 0;
    }
    return 1;
}
