#include "comm_bench.h"
#ifdef COMM_BENCH
#include "comm_pb.h"
#include "comm_key.h"
#include "aes_gcm.h"
#include "stm32f10x.h"

#define DWT_CTRL    (*(volatile uint32_t *)0xE0001000UL)
#define DWT_CYCCNT  (*(volatile uint32_t *)0xE0001004UL)

static const Comm_Log xSample = {
    .device = 1U, .event = ((uint64_t)5U << 32) | 123U, .epoch = 1765500000UL,
    .user = 2U, .method = 1U, .result = 1U, .door = 1U, .reason = 0U, .time_quality = 1U,
};

static uint8_t ucPb[COMM_PB_MAX];
static char    cJson[COMM_JSON_MAX];
static AesGcm  xBenchAes;
static const uint8_t ucBenchKey[AES_GCM_KEY_BYTES] = {
    0x00U, 0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U,
    0x08U, 0x09U, 0x0AU, 0x0BU, 0x0CU, 0x0DU, 0x0EU, 0x0FU
};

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

void CommBench_Run(CommBench *pxOut)
{
    uint32_t ulStart, ulCycles, ulPbMin = 0xFFFFFFFFUL, ulJsonMin = 0xFFFFFFFFUL;
    uint32_t ulSealMin = 0xFFFFFFFFUL;
    uint32_t ulMhz = SystemCoreClock / 1000000UL;
    size_t   uxPb = 0U, uxJson = 0U, uxSeal = 0U;
    uint8_t  i;

    AesGcm_Init(&xBenchAes, ucBenchKey);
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
    pxOut->usPbBytes = (uint16_t)uxPb;
    pxOut->usJsonBytes = (uint16_t)uxJson;
    pxOut->usPbUs10 = (uint16_t)(ulPbMin * 10UL / ulMhz);
    pxOut->usJsonUs10 = (uint16_t)(ulJsonMin * 10UL / ulMhz);
    pxOut->usSealBytes = (uint16_t)uxSeal;
    pxOut->usSealUs10 = (uint16_t)(ulSealMin * 10UL / ulMhz);
}

#endif
