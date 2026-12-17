#ifndef NET_H
#define NET_H

#include <stdint.h>
#include <stddef.h>

void     net_init(void);
void     net_poll(void);
uint8_t  net_wifi_ok(void);
uint32_t net_epoch(void);
void     net_ip(char *pcOut, size_t uxCap);

#endif
