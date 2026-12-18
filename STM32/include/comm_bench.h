#ifndef COMM_BENCH_H
#define COMM_BENCH_H

#include <stdint.h>

#define COMM_BENCH_RUNS  20U

typedef struct {
    uint16_t usPbBytes;
    uint16_t usJsonBytes;
    uint16_t usPbUs10;
    uint16_t usJsonUs10;
    uint16_t usSealBytes;
    uint16_t usSealUs10;
} CommBench;

void CommBench_Run(CommBench *pxOut);

#endif
