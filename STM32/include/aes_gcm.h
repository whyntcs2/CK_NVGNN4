#ifndef AES_GCM_H
#define AES_GCM_H

#include <stddef.h>
#include <stdint.h>

#define AES_GCM_KEY_BYTES  16U
#define AES_GCM_IV_BYTES   12U
#define AES_GCM_TAG_BYTES  16U

typedef struct {
    uint8_t  rk[176];
    uint32_t h[4];
} AesGcm;

void AesGcm_Init(AesGcm *pxCtx, const uint8_t pucKey[AES_GCM_KEY_BYTES]);

void AesGcm_Encrypt(const AesGcm *pxCtx, const uint8_t pucIv[AES_GCM_IV_BYTES],
                    const uint8_t *pucAad, size_t uxAadLen,
                    const uint8_t *pucIn, uint8_t *pucOut, size_t uxLen,
                    uint8_t pucTag[AES_GCM_TAG_BYTES]);

int  AesGcm_Decrypt(const AesGcm *pxCtx, const uint8_t pucIv[AES_GCM_IV_BYTES],
                    const uint8_t *pucAad, size_t uxAadLen,
                    const uint8_t *pucIn, uint8_t *pucOut, size_t uxLen,
                    const uint8_t pucTag[AES_GCM_TAG_BYTES]);

#endif
