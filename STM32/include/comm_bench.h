#ifndef COMM_BENCH_H
#define COMM_BENCH_H

/* Do kich thuoc va thoi gian dong goi 1 su kien: Protobuf (nanopb), JSON tu viet,
 * Protobuf + AES-128-GCM (payload khung LOG that).
 * Dem chu ky bang DWT CYCCNT, lay gia tri nho nhat cua COMM_BENCH_RUNS lan (bo qua lan bi ngat chen). */

#include <stdint.h>

#define COMM_BENCH_RUNS  20U

typedef struct {
    uint16_t usPbBytes;     /* 0 = loi dong goi */
    uint16_t usJsonBytes;
    uint16_t usPbUs10;      /* thoi gian, don vi 0.1 us */
    uint16_t usJsonUs10;
    uint16_t usSealBytes;
    uint16_t usSealUs10;
} CommBench;

void CommBench_Run(CommBench *pxOut);

#endif /* COMM_BENCH_H */
