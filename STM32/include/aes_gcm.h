#ifndef AES_GCM_H
#define AES_GCM_H

/* AES-128-GCM chay phan mem (STM32F103 khong co khoi ma hoa phan cung).
 * Ban gon: AES chi chieu ma hoa (GCM ca 2 chieu deu chi can AES-encrypt), GHASH nhan tung bit.
 * IV 12 byte, tag 16 byte. Da doi chieu voi test vector NIST va thu vien cryptography cua Python. */

#include <stddef.h>
#include <stdint.h>

#define AES_GCM_KEY_BYTES  16U
#define AES_GCM_IV_BYTES   12U
#define AES_GCM_TAG_BYTES  16U

typedef struct {
    uint8_t  rk[176];       /* 11 khoa vong */
    uint32_t h[4];          /* H = AES(K, 0^128), big-endian theo word */
} AesGcm;

void AesGcm_Init(AesGcm *pxCtx, const uint8_t pucKey[AES_GCM_KEY_BYTES]);

/* pucOut duoc phep trung pucIn (ma hoa tai cho) */
void AesGcm_Encrypt(const AesGcm *pxCtx, const uint8_t pucIv[AES_GCM_IV_BYTES],
                    const uint8_t *pucAad, size_t uxAadLen,
                    const uint8_t *pucIn, uint8_t *pucOut, size_t uxLen,
                    uint8_t pucTag[AES_GCM_TAG_BYTES]);

/* Tra 1 neu tag dung; sai tag: xoa pucOut ve 0 va tra 0 */
int  AesGcm_Decrypt(const AesGcm *pxCtx, const uint8_t pucIv[AES_GCM_IV_BYTES],
                    const uint8_t *pucAad, size_t uxAadLen,
                    const uint8_t *pucIn, uint8_t *pucOut, size_t uxLen,
                    const uint8_t pucTag[AES_GCM_TAG_BYTES]);

#endif /* AES_GCM_H */
