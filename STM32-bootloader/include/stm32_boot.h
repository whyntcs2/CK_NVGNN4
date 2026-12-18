#ifndef STM32_BOOT_H
#define STM32_BOOT_H

#include <stdint.h>

#define BOOT_OK             0
#define BOOT_ERR_SYNC       1
#define BOOT_ERR_ID         2
#define BOOT_ERR_CMD        3
#define BOOT_ERR_ERASE      4
#define BOOT_ERR_WRITE      5
#define BOOT_ERR_VERIFY     6
#define BOOT_ERR_SIZE       7

typedef void (*BootProgress)(uint8_t ucPercent, const char *pcStage);

void        boot_init(void);
int         boot_flash(const char *pcFilePath, uint32_t ulLen, BootProgress pfProgress);
void        boot_run_app(void);
const char *boot_error_text(int iErr);

#endif
