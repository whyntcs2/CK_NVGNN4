#ifndef OTA_H
#define OTA_H

#include <stdint.h>
#include <stddef.h>

#define OTA_ST_IDLE         0U
#define OTA_ST_HANDSHAKE    1U
#define OTA_ST_FLASHING     2U
#define OTA_ST_DONE         3U
#define OTA_ST_FAIL         4U

void    ota_init(void);
void    ota_poll(void);
uint8_t ota_uart_busy(void);

int     ota_screen(char *pcStage, size_t uxCap, uint8_t *pucPercent);

#endif
