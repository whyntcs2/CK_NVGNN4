#include "flash_store.h"
#include "comm_protocol.h"
#include "stm32f10x.h"
#include "stm32f10x_flash.h"
#include <string.h>

#define FS_PAGE_BYTES       1024UL
#define FS_PIN_PAGE0_ADDR   ((uint32_t)0x0800F800UL)
#define FS_PIN_PAGE1_ADDR   ((uint32_t)0x0800EC00UL)
#define FS_LOCK_PAGE_ADDR   ((uint32_t)0x0800FC00UL)

#define FS_PIN_DATA_BYTES   (FLASH_STORE_MAX_PIN * FLASH_STORE_PIN_LEN)
#define FS_PIN_HDR_BYTES    8U
#define FS_PIN_CRC_OFFSET   (FS_PIN_HDR_BYTES + FS_PIN_DATA_BYTES)
#define FS_PIN_COMMIT_OFF   (FS_PIN_CRC_OFFSET + 2U)
#define FS_PIN_COMMIT_MAGIC ((uint16_t)0xA55AU)
#define FS_PIN_V1_MAGIC     ((uint16_t)0x5049U)

#define FS_LOCK_SLOTS       256U
#define FS_LOCK_STRIDE      4UL
#define FS_LOCK_TAG_ON      0xA5U
#define FS_LOCK_TAG_OFF     0x5AU
#define FS_LOCK_V1_MAGIC    ((uint16_t)0xA5A5U)
#define FS_FAIL_SLOTS       8U
#define FS_ERASED           ((uint16_t)0xFFFFU)
#define FS_ERASED32         ((uint32_t)0xFFFFFFFFUL)

#define FS_READ32(addr)     (*(volatile const uint32_t *)(addr))
#define FS_READ16(addr)     (*(volatile const uint16_t *)(addr))
#define FS_READ8(addr)      (*(volatile const uint8_t *)(addr))

static uint8_t ucPinImg[FS_PIN_CRC_OFFSET];

static BaseType_t prvWrite16Raw(uint32_t ulAddr, uint16_t usData)
{
    FLASH_Status eStatus;

    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);
    eStatus = FLASH_ProgramHalfWord(ulAddr, usData);
    if (eStatus != FLASH_COMPLETE) {
        return pdFAIL;
    }
    return (FS_READ16(ulAddr) == usData) ? pdPASS : pdFAIL;
}

static uint8_t prvPageBlank(uint32_t ulPage, uint32_t ulBytes)
{
    uint32_t ulOff;

    for (ulOff = 0U; ulOff < ulBytes; ulOff += 4U) {
        if (FS_READ32(ulPage + ulOff) != FS_ERASED32) {
            return 0U;
        }
    }
    return 1U;
}

static uint8_t prvPinPageValid(uint32_t ulPage, uint32_t *pulSeq)
{
    uint32_t ulSeq;
    uint32_t ulInv;
    uint16_t usCrc;

    if (FS_READ16(ulPage + FS_PIN_COMMIT_OFF) != FS_PIN_COMMIT_MAGIC) {
        return 0U;
    }
    ulSeq = FS_READ32(ulPage);
    ulInv = FS_READ32(ulPage + 4U);
    if (ulSeq == 0UL || ulSeq == FS_ERASED32 || ulInv != ~ulSeq) {
        return 0U;
    }
    usCrc = Comm_Crc16((const uint8_t *)ulPage, FS_PIN_CRC_OFFSET);
    if (FS_READ16(ulPage + FS_PIN_CRC_OFFSET) != usCrc) {
        return 0U;
    }
    *pulSeq = ulSeq;
    return 1U;
}

static uint8_t prvLegacyV1Valid(void)
{
    return (FS_READ16(FS_PIN_PAGE0_ADDR) == FS_PIN_V1_MAGIC &&
            FS_READ16(FS_PIN_PAGE0_ADDR + 2U) == FS_ERASED) ? 1U : 0U;
}

static uint8_t prvFindPinBank(uint8_t *pucActive, uint32_t *pulSeq, uint8_t *pucLegacy)
{
    uint32_t ulSeq0 = 0UL;
    uint32_t ulSeq1 = 0UL;
    uint8_t  ucV0   = prvPinPageValid(FS_PIN_PAGE0_ADDR, &ulSeq0);
    uint8_t  ucV1   = prvPinPageValid(FS_PIN_PAGE1_ADDR, &ulSeq1);

    *pucLegacy = 0U;
    if (ucV0 != 0U && ucV1 != 0U) {
        if (ulSeq1 > ulSeq0) {
            *pucActive = 1U;
            *pulSeq    = ulSeq1;
        } else {
            *pucActive = 0U;
            *pulSeq    = ulSeq0;
        }
        return 1U;
    }
    if (ucV0 != 0U) {
        *pucActive = 0U;
        *pulSeq    = ulSeq0;
        return 1U;
    }
    if (ucV1 != 0U) {
        *pucActive = 1U;
        *pulSeq    = ulSeq1;
        return 1U;
    }
    if (prvLegacyV1Valid() != 0U) {
        *pucActive = 0U;
        *pulSeq    = 0UL;
        *pucLegacy = 1U;
        return 1U;
    }
    *pucActive = 1U;
    *pulSeq    = 0UL;
    return 0U;
}

BaseType_t xFlashStoreLoadPins(char pcPins[][FLASH_STORE_PIN_LEN])
{
    uint8_t  ucActive = 0U;
    uint8_t  ucLegacy = 0U;
    uint32_t ulSeq    = 0UL;
    uint32_t ulBase;
    uint16_t i;
    uint8_t  j;

    if (prvFindPinBank(&ucActive, &ulSeq, &ucLegacy) != 0U) {
        ulBase = (ucActive == 0U) ? FS_PIN_PAGE0_ADDR : FS_PIN_PAGE1_ADDR;
        ulBase += (ucLegacy != 0U) ? 4UL : (uint32_t)FS_PIN_HDR_BYTES;
        for (i = 0U; i < FLASH_STORE_MAX_PIN; i++) {
            for (j = 0U; j < FLASH_STORE_PIN_LEN; j++) {
                pcPins[i][j] = (char)FS_READ8(ulBase + (uint32_t)i * FLASH_STORE_PIN_LEN + j);
            }
        }
        return FLASH_PIN_OK;
    }

    for (i = 0U; i < FLASH_STORE_MAX_PIN; i++) {
        for (j = 0U; j < FLASH_STORE_PIN_LEN; j++) {
            pcPins[i][j] = FLASH_STORE_PIN_EMPTY;
        }
    }
    if (prvPageBlank(FS_PIN_PAGE0_ADDR, FS_PAGE_BYTES) != 0U &&
        prvPageBlank(FS_PIN_PAGE1_ADDR, FS_PAGE_BYTES) != 0U) {
        return FLASH_PIN_VIRGIN;
    }
    return FLASH_PIN_CORRUPT;
}

BaseType_t xFlashStoreSavePins(char pcPins[][FLASH_STORE_PIN_LEN])
{
    uint8_t      ucActive = 0U;
    uint8_t      ucLegacy = 0U;
    uint32_t     ulBestSeq = 0UL;
    uint32_t     ulTarget;
    uint32_t     ulNewSeq;
    uint16_t     usCrc;
    uint16_t     usData;
    uint16_t     i;
    BaseType_t   xOk = pdPASS;

    if (prvFindPinBank(&ucActive, &ulBestSeq, &ucLegacy) != 0U) {
        ulTarget = (ucActive == 0U) ? FS_PIN_PAGE1_ADDR : FS_PIN_PAGE0_ADDR;
    } else {
        ulTarget = FS_PIN_PAGE0_ADDR;
    }
    ulNewSeq = (ulBestSeq < 0xFFFFFFFEUL) ? (ulBestSeq + 1UL) : 1UL;

    Comm_PutLe(ucPinImg, ulNewSeq, 4U);
    Comm_PutLe(ucPinImg + 4U, ~ulNewSeq, 4U);
    memcpy(ucPinImg + FS_PIN_HDR_BYTES, pcPins, FS_PIN_DATA_BYTES);
    usCrc = Comm_Crc16(ucPinImg, FS_PIN_CRC_OFFSET);

    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);
    if (FLASH_ErasePage(ulTarget) != FLASH_COMPLETE) {
        FLASH_Lock();
        return pdFAIL;
    }
    for (i = 0U; i < FS_PIN_CRC_OFFSET && xOk == pdPASS; i += 2U) {
        usData = (uint16_t)(ucPinImg[i] | ((uint16_t)ucPinImg[i + 1U] << 8));
        xOk = prvWrite16Raw(ulTarget + i, usData);
    }
    if (xOk == pdPASS) {
        xOk = prvWrite16Raw(ulTarget + FS_PIN_CRC_OFFSET, usCrc);
    }
    if (xOk == pdPASS) {
        xOk = prvWrite16Raw(ulTarget + FS_PIN_COMMIT_OFF, FS_PIN_COMMIT_MAGIC);
    }
    FLASH_Lock();
    return xOk;
}

static void prvReadLockJournal(uint8_t *pucLocked, uint8_t *pucFails,
                               uint16_t *pusNextFree, uint8_t *pucNeedsErase)
{
    uint16_t i;
    int32_t  lLastUsed = -1;
    uint8_t  ucFound     = 0U;
    uint8_t  ucLocked    = 0U;
    uint8_t  ucFails     = 0U;
    uint16_t usState;
    uint16_t usInv;
    uint8_t  ucTag;
    uint8_t  ucF;

    for (i = 0U; i < FS_LOCK_SLOTS; i++) {
        usState = FS_READ16(FS_LOCK_PAGE_ADDR + (uint32_t)i * FS_LOCK_STRIDE);
        usInv   = FS_READ16(FS_LOCK_PAGE_ADDR + (uint32_t)i * FS_LOCK_STRIDE + 2U);
        if (usState != FS_ERASED || usInv != FS_ERASED) {
            lLastUsed = (int32_t)i;
        }
        ucTag = (uint8_t)(usState >> 8);
        ucF   = (uint8_t)(usState & 0xFFU);
        if ((ucTag == FS_LOCK_TAG_ON || ucTag == FS_LOCK_TAG_OFF) &&
            usInv == (uint16_t)(~usState)) {
            ucLocked = (ucTag == FS_LOCK_TAG_ON) ? 1U : 0U;
            ucFails  = (ucF > FS_FAIL_SLOTS) ? (uint8_t)FS_FAIL_SLOTS : ucF;
            ucFound  = 1U;
        }
    }

    if (ucFound != 0U) {
        *pucLocked     = ucLocked;
        *pucFails      = ucFails;
        *pusNextFree   = (uint16_t)(lLastUsed + 1);
        *pucNeedsErase = 0U;
        return;
    }

    if (lLastUsed < 0) {
        *pucLocked     = 0U;
        *pucFails      = 0U;
        *pusNextFree   = 0U;
        *pucNeedsErase = 0U;
        return;
    }

    ucF = 0U;
    while (ucF < FS_FAIL_SLOTS && FS_READ16(FS_LOCK_PAGE_ADDR + 2U + 2U * ucF) != FS_ERASED) {
        ucF++;
    }
    *pucLocked     = (FS_READ16(FS_LOCK_PAGE_ADDR) == FS_LOCK_V1_MAGIC) ? 1U : 0U;
    *pucFails      = ucF;
    *pusNextFree   = 0U;
    *pucNeedsErase = 1U;
}

static BaseType_t prvWriteLockJournal(uint8_t ucLocked, uint8_t ucFails)
{
    uint8_t    ucCurLocked = 0U;
    uint8_t    ucCurFails  = 0U;
    uint16_t   usNextFree  = 0U;
    uint8_t    ucNeedsErase = 0U;
    uint16_t   usState;
    uint32_t   ulAddr;
    BaseType_t xOk = pdPASS;

    if (ucFails > FS_FAIL_SLOTS) {
        ucFails = FS_FAIL_SLOTS;
    }
    prvReadLockJournal(&ucCurLocked, &ucCurFails, &usNextFree, &ucNeedsErase);
    if (ucNeedsErase == 0U && ucCurLocked == ucLocked && ucCurFails == ucFails) {
        return pdPASS;
    }

    usState = (uint16_t)(((uint16_t)(ucLocked ? FS_LOCK_TAG_ON : FS_LOCK_TAG_OFF) << 8) | ucFails);
    FLASH_Unlock();
    if (ucNeedsErase != 0U || usNextFree >= FS_LOCK_SLOTS) {
        FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);
        if (FLASH_ErasePage(FS_LOCK_PAGE_ADDR) != FLASH_COMPLETE) {
            FLASH_Lock();
            return pdFAIL;
        }
        usNextFree = 0U;
    }
    ulAddr = FS_LOCK_PAGE_ADDR + (uint32_t)usNextFree * FS_LOCK_STRIDE;
    xOk = prvWrite16Raw(ulAddr, usState);
    if (xOk == pdPASS) {
        xOk = prvWrite16Raw(ulAddr + 2U, (uint16_t)(~usState));
    }
    FLASH_Lock();
    return xOk;
}

BaseType_t xFlashStoreIsLocked(void)
{
    uint8_t  ucLocked, ucFails, ucNeedsErase;
    uint16_t usNextFree;

    prvReadLockJournal(&ucLocked, &ucFails, &usNextFree, &ucNeedsErase);
    return (ucLocked != 0U) ? pdTRUE : pdFALSE;
}

BaseType_t xFlashStoreSetLocked(BaseType_t xLocked)
{
    uint8_t  ucCurLocked, ucFails, ucNeedsErase;
    uint16_t usNextFree;

    if (xLocked == pdTRUE) {
        prvReadLockJournal(&ucCurLocked, &ucFails, &usNextFree, &ucNeedsErase);
        return prvWriteLockJournal(1U, ucFails);
    }
    return prvWriteLockJournal(0U, 0U);
}

uint8_t ucFlashStoreGetPinFails(void)
{
    uint8_t  ucLocked, ucFails, ucNeedsErase;
    uint16_t usNextFree;

    prvReadLockJournal(&ucLocked, &ucFails, &usNextFree, &ucNeedsErase);
    return ucFails;
}

BaseType_t xFlashStoreSetPinFails(uint8_t ucCount)
{
    uint8_t  ucLocked, ucCurFails, ucNeedsErase;
    uint16_t usNextFree;

    prvReadLockJournal(&ucLocked, &ucCurFails, &usNextFree, &ucNeedsErase);
    return prvWriteLockJournal(ucLocked, ucCount);
}
