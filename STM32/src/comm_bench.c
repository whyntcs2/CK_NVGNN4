/**
  ******************************************************************************
  * @file    comm_bench.c
  * @brief   Đo kích thước và thời gian đóng gói 1 sự kiện bằng bộ đếm chu kỳ DWT.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "comm_bench.h"
#ifdef COMM_BENCH
#include "comm_pb.h"
#include "comm_key.h"
#include "aes_gcm.h"
#include "stm32f10x.h"

/* Private define ------------------------------------------------------------*/
/* Bộ đếm chu kỳ CPU của Cortex-M3, CMSIS bản này chưa khai báo */
#define DWT_CTRL    (*(volatile uint32_t *)0xE0001000UL)
#define DWT_CYCCNT  (*(volatile uint32_t *)0xE0001004UL)

/* Private variables ---------------------------------------------------------*/
/* Sự kiện mẫu dùng để đo */
static const Comm_Log xSample = {
    .device = 1U, .event = ((uint64_t)5U << 32) | 123U, .epoch = 1765500000UL,
    .user = 2U, .method = 1U, .result = 1U, .door = 1U, .reason = 0U, .time_quality = 1U,
};

/* Đặt static để không tốn stack của task điều khiển */
static uint8_t ucPb[COMM_PB_MAX];
static char    cJson[COMM_JSON_MAX];
static AesGcm  xBenchAes;
/* Khóa chỉ dùng để đo, không phải khóa thật */
static const uint8_t ucBenchKey[AES_GCM_KEY_BYTES] = {
    0x00U, 0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U,
    0x08U, 0x09U, 0x0AU, 0x0BU, 0x0CU, 0x0DU, 0x0EU, 0x0FU
};

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Đóng gói Protobuf rồi mã hóa AES-GCM, giống CommSeal_Event().
  * @param  pxLog: sự kiện cần đóng gói
  * @param  pucOut: bộ đệm nhận kết quả
  * @param  uxCap: kích thước bộ đệm.
  * @retval Số byte kết quả, 0 nếu lỗi.
  */
static size_t prvBenchSeal(const Comm_Log *pxLog, uint8_t *pucOut, size_t uxCap)
{
    size_t uxLen;

    if (uxCap < COMM_SEAL_OVERHEAD) {
        return 0U;
    }
    uxLen = CommPb_EncodeEvent(pxLog, pucOut + COMM_SEAL_HDR, uxCap - COMM_SEAL_OVERHEAD);
    if (uxLen == 0U) {
        return 0U;
    }
    Comm_PutLe(pucOut, pxLog->device, 4);
    Comm_PutLe(pucOut + 4, pxLog->event >> 32, 4);
    Comm_PutLe(pucOut + 8, pxLog->event & 0xFFFFFFFFUL, 4);
    AesGcm_Encrypt(&xBenchAes, pucOut, NULL, 0U, pucOut + COMM_SEAL_HDR, pucOut + COMM_SEAL_HDR, uxLen,
                   pucOut + COMM_SEAL_HDR + uxLen);
    return uxLen + COMM_SEAL_OVERHEAD;
}

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Đo 3 cách đóng gói, mỗi cách COMM_BENCH_RUNS lần.
  * @note   Lấy thời gian nhỏ nhất để loại các lần bị ngắt chen vào.
  * @param  pxOut: nơi ghi kết quả đo.
  * @retval None
  */
void CommBench_Run(CommBench *pxOut)
{
    uint32_t ulStart, ulCycles, ulPbMin = 0xFFFFFFFFUL, ulJsonMin = 0xFFFFFFFFUL;
    uint32_t ulSealMin = 0xFFFFFFFFUL;
    uint32_t ulMhz = SystemCoreClock / 1000000UL;
    size_t   uxPb = 0U, uxJson = 0U, uxSeal = 0U;
    uint8_t  i;

    AesGcm_Init(&xBenchAes, ucBenchKey);
    /* Bật khối DWT và bộ đếm chu kỳ */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT_CTRL |= 1UL;

    for (i = 0U; i < COMM_BENCH_RUNS; i++) {
        ulStart = DWT_CYCCNT;
        uxPb = CommPb_EncodeEvent(&xSample, ucPb, sizeof(ucPb));
        ulCycles = DWT_CYCCNT - ulStart;
        if (ulCycles < ulPbMin) { ulPbMin = ulCycles; }

        ulStart = DWT_CYCCNT;
        uxJson = CommJson_EncodeEvent(&xSample, cJson, sizeof(cJson));
        ulCycles = DWT_CYCCNT - ulStart;
        if (ulCycles < ulJsonMin) { ulJsonMin = ulCycles; }

        ulStart = DWT_CYCCNT;
        uxSeal = prvBenchSeal(&xSample, ucPb, sizeof(ucPb));
        ulCycles = DWT_CYCCNT - ulStart;
        if (ulCycles < ulSealMin) { ulSealMin = ulCycles; }
    }
    /* Đổi số chu kỳ sang đơn vị 0,1 us */
    pxOut->usPbBytes = (uint16_t)uxPb;
    pxOut->usJsonBytes = (uint16_t)uxJson;
    pxOut->usPbUs10 = (uint16_t)(ulPbMin * 10UL / ulMhz);
    pxOut->usJsonUs10 = (uint16_t)(ulJsonMin * 10UL / ulMhz);
    pxOut->usSealBytes = (uint16_t)uxSeal;
    pxOut->usSealUs10 = (uint16_t)(ulSealMin * 10UL / ulMhz);
}

#endif
