#ifndef FLASH_STORE_H
#define FLASH_STORE_H

#include "FreeRTOS.h"
#include <stdint.h>

#define FLASH_STORE_MAX_PIN     32
#define FLASH_STORE_PIN_LEN     4
#define FLASH_STORE_PIN_EMPTY   ((char)0xFF)

#define FLASH_PIN_OK            1
#define FLASH_PIN_VIRGIN        0
#define FLASH_PIN_CORRUPT       (-1)

BaseType_t xFlashStoreIsLocked(void);
BaseType_t xFlashStoreSetLocked(BaseType_t xLocked);

uint8_t    ucFlashStoreGetPinFails(void);
BaseType_t xFlashStoreSetPinFails(uint8_t ucCount);

BaseType_t xFlashStoreLoadPins(char pcPins[][FLASH_STORE_PIN_LEN]);
BaseType_t xFlashStoreSavePins(char pcPins[][FLASH_STORE_PIN_LEN]);

#endif
