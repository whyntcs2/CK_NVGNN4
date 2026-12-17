#ifndef LOG_STORE_H
#define LOG_STORE_H

#include <stdint.h>
#include "comm_protocol.h"

#define LOG_DATA_MAX    COMM_LOG_SEAL_MAX

typedef struct {
    uint8_t  len;
    uint8_t  data[LOG_DATA_MAX];
    uint8_t  reserved[3];
    uint32_t rx_epoch;
} StoredLog;

int      log_store_init(void);
uint16_t log_store_count(void);
int      log_store_append(const uint8_t *data, uint8_t len, uint32_t rx_epoch);
uint16_t log_store_peek(StoredLog *out, uint16_t max);
void     log_store_drop(uint16_t count);

int      log_store_seen(uint32_t device, uint64_t event);
void     log_store_mark_seen(uint32_t device, uint64_t event);

#endif