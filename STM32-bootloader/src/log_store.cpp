/**
  ******************************************************************************
  * @file    log_store.cpp
  * @brief   Hàng đợi log trong LittleFS. Log chỉ bị xóa sau khi đã gửi lên MQTT.
  *          - /q2.bin: các bản ghi StoredLog nối tiếp nhau, chỉ ghi thêm vào cuối.
  *          - /q2.head: vị trí của bản ghi chưa gửi đầu tiên.
  *          File mới luôn được ghi ra file tạm rồi đổi tên, để mất điện không làm hỏng dữ liệu.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <Arduino.h>
#include <LittleFS.h>
#include "log_store.h"
#include "config.h"

/* Private define ------------------------------------------------------------*/
#define Q_FILE      "/q2.bin"      /*!< Các bản ghi */
#define HEAD_FILE   "/q2.head"     /*!< Vị trí bản ghi chưa gửi đầu tiên */
#define HEAD_TMP    "/q2.head.tmp" /*!< File tạm của HEAD_FILE */
#define Q_TMP       "/q2.bin.tmp"  /*!< File tạm khi dồn hàng đợi */
#define Q_COMPACT_AT 256U          /*!< Đã gửi được chừng này bản ghi thì dồn file */
#define SEEN_SIZE   32U            /*!< Số sự kiện gần nhất được nhớ để chống trùng */

/* Private variables ---------------------------------------------------------*/
static SemaphoreHandle_t xLogMutex = NULL; /*!< Hàng đợi được dùng từ loop() và task cloud */

static uint32_t ulTotal = 0; /*!< Tổng số bản ghi trong file */
static uint32_t ulHead  = 0; /*!< Số bản ghi đã gửi ở đầu file */

/* Bộ nhớ vòng các sự kiện đã nhận, chỉ dùng trong loop() */
static uint32_t ulSeenDev[SEEN_SIZE];
static uint64_t ullSeenEvt[SEEN_SIZE];
static uint8_t  ucSeenPos = 0;
static uint8_t  ucSeenUsed = 0;

/* Private macro -------------------------------------------------------------*/
#define LOCK()      xSemaphoreTake(xLogMutex, portMAX_DELAY)
#define UNLOCK()    xSemaphoreGive(xLogMutex)

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Đếm số log chưa gửi. Bên gọi phải giữ mutex.
  * @param  None
  * @retval Số log chưa gửi.
  */
static uint16_t prvCount(void)
{
    return (uint16_t)(ulTotal - ulHead);
}

/**
  * @brief  Lưu ulHead vào file. Bên gọi phải giữ mutex.
  * @param  None
  * @retval None
  */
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

/**
  * @brief  Tạo lại file hàng đợi, chỉ giữ các bản ghi chưa gửi.
  * @note   Bên gọi phải giữ mutex.
  * @param  None
  * @retval 1 nếu thành công, 0 nếu lỗi (file cũ vẫn còn nguyên).
  */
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
    /* Đã có đủ dữ liệu trong file tạm, giờ mới xóa file cũ */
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

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Mở LittleFS và khôi phục hàng đợi sau khi khởi động.
  * @param  None
  * @retval 1 nếu thành công, 0 nếu lỗi.
  */
int log_store_init(void)
{
    File    f;
    uint8_t ucTailGarbage = 0U;

    xLogMutex = xSemaphoreCreateMutex();
    if (xLogMutex == NULL) {
        Serial.println("[LOG] Khong tao duoc mutex");
        return 0;
    }
    if (!LittleFS.begin(true)) { /* true: tự định dạng nếu chưa có hệ thống file */
        Serial.println("[LOG] Khong mo duoc LittleFS");
        return 0;
    }

    /* Xóa file của phiên bản cũ */
    LittleFS.remove("/q.bin");
    LittleFS.remove("/q.head");
    ulTotal = 0;
    ulHead  = 0;
    /* Còn file tạm: lần trước mất điện khi đang dồn. File chính còn thì bỏ file tạm,
       file chính đã xóa thì file tạm là bản đầy đủ. */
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
        ucTailGarbage = (uxSize % sizeof(StoredLog) != 0U) ? 1U : 0U; /* Bản ghi cuối bị ghi dở */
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
    /* Không còn log nào: xóa sạch. Có bản ghi dở ở cuối: dồn lại để bỏ nó */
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

/**
  * @brief  Đếm số log chưa gửi.
  * @param  None
  * @retval Số log chưa gửi.
  */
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

/**
  * @brief  Ghi 1 log vào cuối hàng đợi.
  * @param  data: log đã mã hóa
  * @param  len: số byte, tối đa LOG_DATA_MAX
  * @param  rx_epoch: giờ ESP32 nhận log, 0 nếu chưa có giờ.
  * @retval 1 nếu đã lưu, 0 nếu hàng đợi đầy hoặc lỗi ghi.
  */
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
    /* Chừa lại 4 KB để LittleFS còn chỗ hoạt động */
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
    /* Ghi dở: phải bỏ phần thừa, nếu không các bản ghi sau sẽ bị lệch */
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

/**
  * @brief  Đọc các log cũ nhất mà chưa xóa khỏi hàng đợi.
  * @param  out: mảng nhận bản ghi
  * @param  max: số bản ghi tối đa cần đọc.
  * @retval Số bản ghi đọc được.
  */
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

/**
  * @brief  Xóa các log cũ nhất sau khi đã gửi thành công.
  * @param  count: số log cần xóa.
  * @retval None
  */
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
    /* Đã gửi hết thì xóa file, chưa hết thì chỉ lưu vị trí hoặc dồn file */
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

/**
  * @brief  Kiểm tra sự kiện đã được nhận gần đây hay chưa.
  * @note   STM32 gửi lại log khi không nhận được ACK, nên cùng 1 log có thể đến 2 lần.
  * @param  device: ID thiết bị
  * @param  event: ID sự kiện.
  * @retval 1 nếu đã nhận, 0 nếu chưa.
  */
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

/**
  * @brief  Ghi nhớ sự kiện đã lưu, thay cho sự kiện cũ nhất khi đầy.
  * @param  device: ID thiết bị
  * @param  event: ID sự kiện.
  * @retval None
  */
void log_store_mark_seen(uint32_t device, uint64_t event)
{
    ulSeenDev[ucSeenPos]  = device;
    ullSeenEvt[ucSeenPos] = event;
    ucSeenPos = (uint8_t)((ucSeenPos + 1U) % SEEN_SIZE);
    if (ucSeenUsed < SEEN_SIZE) {
        ucSeenUsed++;
    }
}
