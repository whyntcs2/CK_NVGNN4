#include <Arduino.h>
#include <LittleFS.h>
#include "log_store.h"
#include "config.h"

#define Q_FILE      "/q2.bin"
#define HEAD_FILE   "/q2.head"
#define HEAD_TMP    "/q2.head.tmp"
#define Q_TMP       "/q2.bin.tmp"
#define Q_COMPACT_AT 256U
#define SEEN_SIZE   32U

static SemaphoreHandle_t xLogMutex = NULL;

static uint32_t ulTotal = 0;
static uint32_t ulHead  = 0;

static uint32_t ulSeenDev[SEEN_SIZE];
static uint64_t ullSeenEvt[SEEN_SIZE];
static uint8_t  ucSeenPos = 0;
static uint8_t  ucSeenUsed = 0;

#define LOCK()      xSemaphoreTake(xLogMutex, portMAX_DELAY)
#define UNLOCK()    xSemaphoreGive(xLogMutex)

static uint16_t prvCount(void)
{
    return (uint16_t)(ulTotal - ulHead);
}

static void prvSaveHead(void)
{
    File   f = LittleFS.open(HEAD_TMP, "w");
    size_t n = 0;

    if (f) {
        n = f.write((const uint8_t *)&ulHead, sizeof(ulHead));
        f.close();
    }
    if (n == sizeof(ulHead)) {
        LittleFS.remove(HEAD_FILE);
        LittleFS.rename(HEAD_TMP, HEAD_FILE);
    }
}

static int prvCompact(void)
{
    File      xSrc = LittleFS.open(Q_FILE, "r");
    File      xDst = LittleFS.open(Q_TMP, "w");
    StoredLog xRec;
    uint32_t  ulLeft = ulTotal - ulHead;
    uint32_t  i;
    int       iOk = (xSrc && xDst && xSrc.seek(ulHead * sizeof(StoredLog))) ? 1 : 0;

    for (i = 0; iOk && i < ulLeft; i++) {
        iOk = (xSrc.read((uint8_t *)&xRec, sizeof(xRec)) == sizeof(xRec) &&
               xDst.write((const uint8_t *)&xRec, sizeof(xRec)) == sizeof(xRec)) ? 1 : 0;
    }
    if (xSrc) { xSrc.close(); }
    if (xDst) { xDst.close(); }
    if (!iOk) {
        LittleFS.remove(Q_TMP);
        return 0;
    }
    LittleFS.remove(Q_FILE);
    LittleFS.remove(HEAD_FILE);
    LittleFS.remove(HEAD_TMP);
    if (!LittleFS.rename(Q_TMP, Q_FILE)) {
        Serial.println("[LOG] Doi ten q2.bin.tmp loi");
    }
    ulTotal = ulLeft;
    ulHead  = 0;
    return 1;
}

int log_store_init(void)
{
    File    f;
    uint8_t ucTailGarbage = 0U;

    xLogMutex = xSemaphoreCreateMutex();
    if (xLogMutex == NULL) {
        Serial.println("[LOG] Khong tao duoc mutex");
        return 0;
    }
    if (!LittleFS.begin(true)) {
        Serial.println("[LOG] Khong mo duoc LittleFS");
        return 0;
    }

    LittleFS.remove("/q.bin");
    LittleFS.remove("/q.head");
    ulTotal = 0;
    ulHead  = 0;
    if (LittleFS.exists(Q_TMP)) {
        if (LittleFS.exists(Q_FILE)) {
            LittleFS.remove(Q_TMP);
        } else {
            LittleFS.remove(HEAD_FILE);
            LittleFS.remove(HEAD_TMP);
            LittleFS.rename(Q_TMP, Q_FILE);
        }
    }
    f = LittleFS.open(Q_FILE, "r");
    if (f) {
        size_t uxSize = f.size();
        ulTotal       = uxSize / sizeof(StoredLog);
        ucTailGarbage = (uxSize % sizeof(StoredLog) != 0U) ? 1U : 0U;
        f.close();
    }
    f = LittleFS.open(HEAD_FILE, "r");
    if (!f && LittleFS.exists(HEAD_TMP)) {
        LittleFS.rename(HEAD_TMP, HEAD_FILE);
        f = LittleFS.open(HEAD_FILE, "r");
    }
    if (f) {
        if (f.read((uint8_t *)&ulHead, sizeof(ulHead)) != sizeof(ulHead) || ulHead > ulTotal) {
            ulHead = 0;
        }
        f.close();
    }
    if (ulTotal == 0U || ulHead >= ulTotal) {
        LittleFS.remove(Q_FILE);
        LittleFS.remove(HEAD_FILE);
        LittleFS.remove(HEAD_TMP);
        ulTotal = 0U;
        ulHead  = 0U;
    } else if (ucTailGarbage != 0U) {
        (void)prvCompact();
    }
    Serial.printf("[LOG] LittleFS OK, %u log cho gui\n", (unsigned)prvCount());
    return 1;
}

uint16_t log_store_count(void)
{
    uint16_t n;

    if (xLogMutex == NULL) {
        return 0;
    }
    LOCK();
    n = prvCount();
    UNLOCK();
    return n;
}

int log_store_append(const uint8_t *data, uint8_t len, uint32_t rx_epoch)
{
    StoredLog rec;
    File      f;
    size_t    n;

    if (xLogMutex == NULL || len > LOG_DATA_MAX) {
        return 0;
    }
    memset(&rec, 0, sizeof(rec));
    rec.len = len;
    memcpy(rec.data, data, len);
    rec.rx_epoch = rx_epoch;

    LOCK();
    if (prvCount() >= LOG_STORE_MAX ||
        LittleFS.totalBytes() - LittleFS.usedBytes() < sizeof(rec) + 4096U) {
        UNLOCK();
        return 0;
    }
    f = LittleFS.open(Q_FILE, "a");
    if (!f) {
        UNLOCK();
        return 0;
    }
    n = f.write((const uint8_t *)&rec, sizeof(rec));
    f.close();
    if (n == sizeof(rec)) {
        ulTotal++;
        UNLOCK();
        return 1;
    }
    if (n > 0U) {
        if (prvCount() == 0U) {
            LittleFS.remove(Q_FILE);
            LittleFS.remove(HEAD_FILE);
            LittleFS.remove(HEAD_TMP);
            ulTotal = 0U;
            ulHead  = 0U;
        } else {
            (void)prvCompact();
        }
    }
    UNLOCK();
    return 0;
}

uint16_t log_store_peek(StoredLog *out, uint16_t max)
{
    File     f;
    uint16_t n = 0;

    if (xLogMutex == NULL) {
        return 0;
    }
    LOCK();
    if (max > prvCount()) {
        max = prvCount();
    }
    if (max > 0U) {
        f = LittleFS.open(Q_FILE, "r");
        if (f) {
            if (f.seek(ulHead * sizeof(StoredLog))) {
                while (n < max &&
                       f.read((uint8_t *)&out[n], sizeof(StoredLog)) == sizeof(StoredLog)) {
                    n++;
                }
            }
            f.close();
        }
    }
    UNLOCK();
    return n;
}

void log_store_drop(uint16_t count)
{
    if (xLogMutex == NULL) {
        return;
    }
    LOCK();
    if (count > prvCount()) {
        count = prvCount();
    }
    ulHead += count;
    if (ulHead >= ulTotal) {
        LittleFS.remove(Q_FILE);
        LittleFS.remove(HEAD_FILE);
        LittleFS.remove(HEAD_TMP);
        ulTotal = 0;
        ulHead  = 0;
    } else if (ulHead < Q_COMPACT_AT || !prvCompact()) {
        prvSaveHead();
    }
    UNLOCK();
}

int log_store_seen(uint32_t device, uint64_t event)
{
    uint8_t i;

    for (i = 0; i < ucSeenUsed; i++) {
        if (ulSeenDev[i] == device && ullSeenEvt[i] == event) {
            return 1;
        }
    }
    return 0;
}

void log_store_mark_seen(uint32_t device, uint64_t event)
{
    ulSeenDev[ucSeenPos]  = device;
    ullSeenEvt[ucSeenPos] = event;
    ucSeenPos = (uint8_t)((ucSeenPos + 1U) % SEEN_SIZE);
    if (ucSeenUsed < SEEN_SIZE) {
        ucSeenUsed++;
    }
}