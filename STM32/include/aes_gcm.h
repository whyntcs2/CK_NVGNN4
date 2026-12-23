/**
  ******************************************************************************
  * @file    aes_gcm.h
  * @brief   Khai báo thư viện AES-128-GCM chạy bằng phần mềm (F103 không có khối mã hóa).
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef AES_GCM_H
#define AES_GCM_H

/* Includes ------------------------------------------------------------------*/
#include <stddef.h>
#include <stdint.h>

/* Exported constants --------------------------------------------------------*/
#define AES_GCM_KEY_BYTES  16U /*!< Độ dài khóa AES-128 */
#define AES_GCM_IV_BYTES   12U /*!< Độ dài IV, không được dùng lại với cùng 1 khóa */
#define AES_GCM_TAG_BYTES  16U /*!< Độ dài mã xác thực */

/* Exported types ------------------------------------------------------------*/
/**
  * @brief  Dữ liệu tính sẵn từ khóa, chỉ đọc sau khi khởi tạo
  */
typedef struct {
    uint8_t  rk[176]; /*!< 11 khóa vòng, mỗi khóa 16 byte */
    uint32_t h[4];    /*!< Khóa băm H = AES(K, 0), big-endian theo word */
} AesGcm;

/* Exported functions --------------------------------------------------------*/
void AesGcm_Init(AesGcm *pxCtx, const uint8_t pucKey[AES_GCM_KEY_BYTES]);

void AesGcm_Encrypt(const AesGcm *pxCtx, const uint8_t pucIv[AES_GCM_IV_BYTES],
                    const uint8_t *pucAad, size_t uxAadLen,
                    const uint8_t *pucIn, uint8_t *pucOut, size_t uxLen,
                    uint8_t pucTag[AES_GCM_TAG_BYTES]);

int  AesGcm_Decrypt(const AesGcm *pxCtx, const uint8_t pucIv[AES_GCM_IV_BYTES],
                    const uint8_t *pucAad, size_t uxAadLen,
                    const uint8_t *pucIn, uint8_t *pucOut, size_t uxLen,
                    const uint8_t pucTag[AES_GCM_TAG_BYTES]);

#endif /* AES_GCM_H */
