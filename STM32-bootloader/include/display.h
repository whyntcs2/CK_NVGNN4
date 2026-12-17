#ifndef DISPLAY_H
#define DISPLAY_H

#include <stdint.h>

void display_init(void);

void display_update(uint8_t wifi, uint8_t stm, uint8_t cloud, uint32_t epoch, uint16_t pending,
                    const char *pcIp);

void display_ota(const char *pcStage, uint8_t ucPercent);

#endif
