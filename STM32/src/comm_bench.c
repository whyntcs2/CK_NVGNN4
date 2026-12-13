/* Do Protobuf vs JSON cho 1 AccessEvent. Xem comm_bench.h. */
#include "comm_bench.h"
#include "comm_pb.h"
#include "comm_seal.h"
#include "stm32f10x.h"

/* CMSIS 1.30 khong co struct DWT: dung dia chi thanh ghi truc tiep (ARMv7-M) */
#define DWT_CTRL    (*(volatile uint32_t *)0xE0001000UL)
#define DWT_CYCCNT  (*(volatile uint32_t *)0xE0001004UL)

/* Su kien mau: van tay, nguoi 2, mo cua, gio da dong bo */
static const Comm_Log xSample = {
    .device = 1U, .event = ((uint64_t)5U << 32) | 123U, .epoch = 1765500000UL,
    .user = 2U, .method = 1U, .result = 1U, .door = 1U, .reason = 0U, .time_quality = 1U,
};

/* static: khong chiem stack task CTRL (1 KB) */
static uint8_t ucPb[COMM_PB_MAX];
static char    cJson[COMM_JSON_MAX];

void CommBench_Run(CommBench *pxOut)
{
    uint32_t ulStart, ulCycles, ulPbMin = 0xFFFFFFFFUL, ulJsonMin = 0xFFFFFFFFUL;
    uint32_t ulSealMin = 0xFFFFFFFFUL;
    uint32_t ulMhz = SystemCoreClock / 1000000UL;
    size_t   uxPb = 0U, uxJson = 0U, uxSeal = 0U;
    uint8_t  i;

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT_CTRL |= 1UL;                        /* CYCCNTENA */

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
        uxSeal = CommSeal_Event(&xSample, ucPb, sizeof(ucPb));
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
