/**
  ******************************************************************************
  * @file    task_comm.c
  * @brief   Task Comm: giao tiếp với ESP32 qua USART1.
  *          - Gửi log theo kiểu gửi lại đến khi có ACK, mỗi lúc chỉ 1 log đang chờ.
  *          - Gửi HELLO, trạng thái cửa và kết quả lệnh từ xa.
  *          - Nhận giờ UTC, tên người dùng, lệnh từ xa và yêu cầu cập nhật firmware.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "task_comm.h"
#include "comm_config.h"
#include "comm_identity.h"
#include "comm_seal.h"
#include "comm_key.h"
#include "comm_uart.h"
#include "task_led.h"
#include "task.h"
#include "queue.h"
#include <string.h>

/* Private typedef -----------------------------------------------------------*/
/**
  * @brief  Trả lời của task điều khiển gửi cho task Comm
  */
typedef struct {
    uint32_t id;   /*!< Số thứ tự khung OTA hoặc số thứ tự lệnh */
    uint8_t kind;  /*!< COMM_REPLY_OTA hoặc COMM_REPLY_CMD */
    uint8_t value; /*!< Đồng ý OTA (0/1) hoặc kết quả COMM_CMD_xxx */
} Comm_Reply;
#define COMM_REPLY_OTA 0U
#define COMM_REPLY_CMD 1U

/**
  * @brief  Các kết quả lệnh từ xa đang chờ gửi (tối đa 4)
  */
typedef struct {
    uint32_t counter[4]; /*!< Số thứ tự của lệnh */
    uint8_t status[4];   /*!< Kết quả của lệnh */
    uint8_t count;       /*!< Số kết quả đang chờ */
} Comm_Results;

/**
  * @brief  Bản sao trạng thái cửa do task điều khiển cập nhật
  */
typedef struct {
    TickType_t lock_end, door_end;      /*!< Lúc hết khóa tạm và lúc cửa tự đóng */
    uint16_t fingerprints;              /*!< Số mẫu vân tay */
    uint8_t lock, door_open, sensor_ok; /*!< Giống Comm_DoorStatus */
} Comm_DoorShadow;

/**
  * @brief  Các giai đoạn bắt tay cập nhật firmware
  */
typedef enum {
    OTA_IDLE,      /*!< Không cập nhật */
    OTA_WAIT_MAIN, /*!< Chờ task điều khiển đồng ý */
    OTA_QUIET,     /*!< Đã đồng ý, ngừng gửi để ESP32 nạp */
    OTA_CANCELLING /*!< Đang hủy, chờ báo xong cho các bên */
} Comm_OtaPhase;

/**
  * @brief  Dữ liệu của phiên cập nhật firmware
  */
typedef struct {
    Comm_OtaPhase phase;   /*!< Giai đoạn hiện tại */
    uint16_t sequence;     /*!< Số thứ tự của khung OTA_PREPARE */
    uint32_t size;         /*!< Kích thước firmware */
    TickType_t since;      /*!< Lúc bắt đầu giai đoạn */
    BaseType_t decision;   /*!< -1: chưa trả lời, pdTRUE: đồng ý, pdFALSE: từ chối */
    BaseType_t prepare;    /*!< Còn phải báo PREPARE cho task điều khiển */
    BaseType_t abort;      /*!< Còn phải báo ABORT cho task điều khiển */
    BaseType_t wire_abort; /*!< Còn phải gửi khung ABORT cho ESP32 */
} Comm_Ota;

/**
  * @brief  Các sự kiện chờ đưa vào hàng đợi của task điều khiển
  */
typedef struct {
    /* Mỗi loại chỉ giữ 1 sự kiện, hàng đợi đầy thì thử lại ở vòng sau */
    Comm_Event status;
    Comm_Event names;
    Comm_Event reject;
    Comm_Event command;
    BaseType_t has_status, has_names, has_reject;
    BaseType_t has_command;
} Comm_Notices;

/* Private variables ---------------------------------------------------------*/
static QueueHandle_t log_queue, event_queue, reply_queue; /*!< Log chờ gửi, sự kiện gửi đi, trả lời nhận về */

/**
  * @brief  Tên của 1 người dùng
  */
typedef struct {
    uint8_t length;                /*!< Số ký tự, 0: chưa có tên */
    char name[COMM_NAME_MAX + 1U]; /*!< Tên, có '\0' ở cuối */
} Comm_Name;
static Comm_Name names[COMM_USER_MAX];  /*!< Bảng tên theo ID */
static uint32_t names_t[COMM_USER_MAX]; /*!< Phiên bản của từng tên, dùng để bỏ tên cũ */
static uint32_t cmd_last;               /*!< Số thứ tự của lệnh từ xa mới nhất đã nhận */
static Comm_DoorShadow door_shadow;     /*!< Trạng thái cửa, truy cập trong vùng găng */
static uint32_t boot_id, event_counter; /*!< Boot ID và bộ đếm, cùng tạo thành IV */
static uint32_t clock_epoch;            /*!< Giờ UTC tại thời điểm clock_tick */
static TickType_t clock_tick;           /*!< Tick ứng với clock_epoch */
static BaseType_t clock_valid;          /*!< pdTRUE: đã nhận được giờ từ ESP32 */
static volatile BaseType_t ota_quiet;   /*!< pdTRUE: ngừng gửi và không nhận log mới */
static void vTaskComm(void *argument);

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Đổi ms sang tick, ít nhất là 1 tick.
  * @param  ms: thời gian, đơn vị ms.
  * @retval Số tick.
  */
static TickType_t prvTicks(uint32_t ms)
{
    TickType_t ticks = pdMS_TO_TICKS(ms);
    return ticks != 0 ? ticks : 1;
}

/**
  * @brief  Cấu hình USART1. Gọi trong main(), trước khi tạo task.
  * @param  None
  * @retval None
  */
void vTaskCommInitHardware(void)
{
    CommUart_Init();
}

/**
  * @brief  Xóa các hàng đợi khi tạo task không thành công.
  * @param  None
  * @retval None
  */
static void prvDeleteQueues(void)
{
    if (reply_queue != NULL) { vQueueDelete(reply_queue); }
    if (event_queue != NULL) { vQueueDelete(event_queue); }
    if (log_queue != NULL) { vQueueDelete(log_queue); }
    reply_queue = event_queue = log_queue = NULL;
}

/**
  * @brief  Tạo hàng đợi, lấy boot ID mới và tạo task Comm.
  * @param  priority: mức ưu tiên của task.
  * @retval pdPASS nếu thành công, pdFAIL nếu hết heap, lỗi flash hoặc đã tạo rồi.
  */
BaseType_t xTaskCommCreate(UBaseType_t priority)
{
    if (log_queue != NULL) { return pdFAIL; }
    log_queue = xQueueCreate(COMM_LOG_QUEUE_LEN, sizeof(Comm_Log));
    event_queue = xQueueCreate(COMM_EVENT_QUEUE_LEN, sizeof(Comm_Event));
    reply_queue = xQueueCreate(3, sizeof(Comm_Reply));
    if (log_queue == NULL || event_queue == NULL || reply_queue == NULL ||
        !CommIdentity_ReserveBoot(&boot_id)) {
        prvDeleteQueues();
        return pdFAIL;
    }
    if (xTaskCreate(vTaskComm, "COMM", COMM_TASK_STACK, NULL, priority, NULL) != pdPASS) {
        prvDeleteQueues();
        return pdFAIL;
    }
    return pdPASS;
}

/**
  * @brief  Tạo 1 bản ghi log, gắn giờ và số thứ tự.
  * @param  record: bản ghi cần điền
  * @param  user: ID người dùng, 0xFFFF nếu không xác định
  * @param  method: 1: vân tay, 2: PIN, 3: hệ thống
  * @param  result: 0: sai, 1: đúng, 2: cảnh báo
  * @param  door: 0: đóng, 1: mở, 2: chưa rõ
  * @param  reason: mã lý do LOG_R_xxx.
  * @retval pdPASS nếu thành công, pdFAIL nếu tham số sai hoặc đang OTA.
  */
static BaseType_t prvMakeLog(Comm_Log *record, uint16_t user, uint8_t method,
                            uint8_t result, uint8_t door, uint8_t reason)
{
    uint32_t counter;

    if (log_queue == NULL || ota_quiet ||
        method < 1U || method > 3U || result > 2U || door > 2U) {
        return pdFAIL;
    }
    memset(record, 0, sizeof(*record));
    record->device = COMM_DEVICE_ID;
    /* Bộ đếm là 1 phần của IV: mỗi bản tin phải lấy 1 số riêng */
    taskENTER_CRITICAL();
    counter = (event_counter != UINT32_MAX) ? ++event_counter : 0U;
    record->time_quality = clock_valid ? 1U : 0U;
    if (clock_valid) {
        record->epoch = clock_epoch +
            (uint32_t)((TickType_t)(xTaskGetTickCount() - clock_tick) / configTICK_RATE_HZ);
    }
    taskEXIT_CRITICAL();
    if (counter == 0U) {
        return pdFAIL;
    }
    record->event = ((uint64_t)boot_id << 32) | counter;
    record->user = user;
    record->method = method;
    record->result = result;
    record->door = door;
    record->reason = reason;
    return pdPASS;
}

/**
  * @brief  Đưa 1 log vào hàng đợi, không chờ. Gọi được từ mọi task.
  * @param  user: ID người dùng, 0xFFFF nếu không xác định
  * @param  method: 1: vân tay, 2: PIN, 3: hệ thống
  * @param  result: 0: sai, 1: đúng, 2: cảnh báo
  * @param  door: 0: đóng, 1: mở, 2: chưa rõ
  * @param  reason: mã lý do LOG_R_xxx.
  * @retval pdPASS nếu thành công, giá trị khác nếu bị bỏ.
  */
BaseType_t xTaskCommLog(uint16_t user, uint8_t method, uint8_t result,
                       uint8_t door, uint8_t reason)
{
    Comm_Log record;
    if (prvMakeLog(&record, user, method, result, door, reason) != pdPASS) { return pdFAIL; }
    return xQueueSendToBack(log_queue, &record, 0);
}

/**
  * @brief  Lấy số log chưa được ESP32 xác nhận.
  * @param  None
  * @retval Số log trong hàng đợi.
  */
UBaseType_t uxTaskCommPendingLogs(void)
{
    return (log_queue != NULL) ? uxQueueMessagesWaiting(log_queue) : 0;
}

/**
  * @brief  Lấy 1 sự kiện của task Comm.
  * @param  event: nơi ghi sự kiện
  * @param  wait: thời gian chờ tối đa.
  * @retval pdPASS nếu có sự kiện, pdFAIL nếu không.
  */
BaseType_t xTaskCommGetEvent(Comm_Event *event, TickType_t wait)
{
    if (event_queue == NULL || event == NULL) { return pdFAIL; }
    return xQueueReceive(event_queue, event, wait);
}

/**
  * @brief  Lấy hàng đợi sự kiện để đưa vào Queue Set.
  * @param  None
  * @retval Hàng đợi sự kiện, NULL nếu chưa tạo task.
  */
QueueHandle_t xTaskCommEventQueue(void)
{
    return event_queue;
}

/**
  * @brief  Task điều khiển trả lời yêu cầu cập nhật firmware.
  * @param  sequence: số thứ tự nhận trong COMM_EVT_OTA_PREPARE
  * @param  allow: pdTRUE: đồng ý, pdFALSE: từ chối.
  * @retval pdPASS nếu đã gửi, giá trị khác nếu lỗi.
  */
BaseType_t xTaskCommOtaRespond(uint16_t sequence, BaseType_t allow)
{
    Comm_Reply reply;
    if (reply_queue == NULL) { return pdFAIL; }
    reply.id = sequence;
    reply.kind = COMM_REPLY_OTA;
    reply.value = allow != pdFALSE;
    return xQueueSendToBack(reply_queue, &reply, 0);
}

/**
  * @brief  Task điều khiển trả kết quả của lệnh từ xa.
  * @param  counter: số thứ tự của lệnh
  * @param  status: kết quả COMM_CMD_xxx.
  * @retval pdPASS nếu đã gửi, giá trị khác nếu lỗi.
  */
BaseType_t xTaskCommCommandResult(uint32_t counter, uint8_t status)
{
    Comm_Reply reply;
    if (reply_queue == NULL) { return pdFAIL; }
    reply.id = counter;
    reply.kind = COMM_REPLY_CMD;
    reply.value = status;
    return xQueueSendToBack(reply_queue, &reply, 0);
}

/**
  * @brief  Task điều khiển cập nhật trạng thái cửa.
  * @param  lock: trạng thái COMM_LOCK_xxx
  * @param  lock_end: lúc hết khóa tạm
  * @param  door_open: 1: cửa đang mở
  * @param  door_end: lúc cửa tự đóng
  * @param  sensor_ok: 1: AS608 giao tiếp tốt
  * @param  fingerprints: số mẫu vân tay.
  * @retval None
  */
void vTaskCommSetDoor(uint8_t lock, TickType_t lock_end, uint8_t door_open, TickType_t door_end,
                      uint8_t sensor_ok, uint16_t fingerprints)
{
    taskENTER_CRITICAL();
    door_shadow.lock = lock;
    door_shadow.lock_end = lock_end;
    door_shadow.door_open = door_open;
    door_shadow.door_end = door_end;
    door_shadow.sensor_ok = sensor_ok;
    door_shadow.fingerprints = fingerprints;
    taskEXIT_CRITICAL();
}

/**
  * @brief  Lấy tên của 1 người dùng.
  * @param  user: ID người dùng
  * @param  out: bộ đệm nhận tên, luôn có '\0' ở cuối
  * @param  capacity: kích thước bộ đệm.
  * @retval pdTRUE nếu có tên, pdFALSE nếu chưa có.
  */
BaseType_t xTaskCommCopyName(uint16_t user, char *out, size_t capacity)
{
    size_t count;
    BaseType_t found = pdFALSE;
    if (out == NULL || capacity == 0) { return pdFALSE; }
    out[0] = '\0';
    taskENTER_CRITICAL();
    if (user < COMM_USER_MAX && names[user].length != 0U) {
        count = names[user].length < capacity - 1U ? names[user].length : capacity - 1U;
        memcpy(out, names[user].name, count);
        out[count] = '\0';
        found = pdTRUE;
    }
    taskEXIT_CRITICAL();
    return found;
}

/**
  * @brief  Đóng gói và gửi 1 khung cho ESP32.
  * @param  frame: khung cần gửi.
  * @retval 1 nếu đã nhận gửi, 0 nếu UART đang bận.
  */
static int prvSend(const Comm_Frame *frame)
{
    static uint8_t bytes[COMM_FRAME_MAX];
    size_t count = Comm_Encode(frame, bytes, sizeof(bytes));
    return count != 0 && CommUart_Send(bytes, count);
}

/**
  * @brief  Thêm 1 kết quả lệnh vào danh sách chờ gửi, đầy thì bỏ.
  * @param  results: danh sách kết quả
  * @param  counter: số thứ tự của lệnh
  * @param  status: kết quả COMM_CMD_xxx.
  * @retval None
  */
static void prvQueueResult(Comm_Results *results, uint32_t counter, uint8_t status)
{
    if (results->count < 4U) {
        results->counter[results->count] = counter;
        results->status[results->count++] = status;
    }
}

/**
  * @brief  Lấy trạng thái cửa tại thời điểm hiện tại.
  * @param  status: nơi ghi trạng thái
  * @param  now: thời điểm hiện tại.
  * @retval Giá trị gộp các trường, dùng để phát hiện thay đổi (không gồm số giây còn lại).
  */
static uint32_t prvDoorStatus(Comm_DoorStatus *status, TickType_t now)
{
    Comm_DoorShadow shadow;
    TickType_t left;
    taskENTER_CRITICAL();
    shadow = door_shadow;
    taskEXIT_CRITICAL();
    memset(status, 0, sizeof(*status));
    status->lock = shadow.lock;
    status->sensor_ok = shadow.sensor_ok;
    status->fingerprints = shadow.fingerprints;
    status->door_open = (shadow.door_open != 0U && (int32_t)(shadow.door_end - now) > 0) ? 1U : 0U;
    left = shadow.lock_end - now;
    if (shadow.lock == COMM_LOCK_LOCKED && (int32_t)left > 0) {
        status->lock_seconds_left = (left + configTICK_RATE_HZ - 1U) / configTICK_RATE_HZ;
    }
    return status->lock | ((uint32_t)status->door_open << 2) | ((uint32_t)status->sensor_ok << 3) |
           ((uint32_t)status->fingerprints << 16);
}

/**
  * @brief  Mã hóa và gửi kết quả lệnh hoặc trạng thái cửa.
  * @param  out: khung có bản tin Protobuf ghi sẵn sau phần header
  * @param  type: loại khung
  * @param  sequence: số thứ tự của khung
  * @param  pb_length: số byte của bản tin Protobuf.
  * @retval 1 nếu đã gửi, 0 nếu lỗi hoặc UART đang bận.
  */
static int prvSendUp(Comm_Frame *out, uint8_t type, uint16_t sequence, size_t pb_length)
{
    uint32_t counter;
    if (pb_length == 0U) { return 0; }
    /* Mỗi lần mã hóa lấy 1 số mới, kể cả khi gửi lại, để không trùng IV */
    taskENTER_CRITICAL();
    counter = event_counter != UINT32_MAX ? ++event_counter : 0U;
    taskEXIT_CRITICAL();
    if (counter == 0U) { return 0; }
    out->type = type;
    out->sequence = sequence;
    out->length = (uint16_t)CommSeal_Up(type, boot_id, counter, out->payload, pb_length);
    return out->length != 0U && prvSend(out);
}

/**
  * @brief  Bắt đầu hủy phiên cập nhật firmware.
  * @param  ota: phiên cập nhật
  * @param  send_abort: pdTRUE: báo cả cho ESP32, pdFALSE: ESP32 là bên hủy.
  * @retval None
  */
static void prvCancelOta(Comm_Ota *ota, BaseType_t send_abort)
{
    ota->phase = OTA_CANCELLING;
    ota->prepare = pdFALSE;
    ota->abort = pdTRUE;
    ota->wire_abort = send_abort;
    ota_quiet = pdFALSE;
}

/**
  * @brief  Chuyển các sự kiện đang chờ sang hàng đợi của task điều khiển.
  * @note   Hàng đợi đầy thì giữ lại sự kiện và thử lại ở vòng sau.
  * @param  ota: phiên cập nhật
  * @param  notices: các sự kiện đang chờ
  * @param  link: pdTRUE: đang có kết nối với ESP32
  * @param  reported_link: trạng thái kết nối đã báo lần trước
  * @param  reported_full: trạng thái đầy hàng đợi log đã báo lần trước.
  * @retval None
  */
static void prvPublish(Comm_Ota *ota, Comm_Notices *notices, BaseType_t link,
                       BaseType_t *reported_link, BaseType_t *reported_full)
{
    Comm_Event event = {0};
    event.sequence = ota->sequence;
    if (ota->abort || ota->prepare) {
        event.type = ota->abort ? COMM_EVT_OTA_ABORT : COMM_EVT_OTA_PREPARE;
        event.value = ota->size;
        if (xQueueSendToBack(event_queue, &event, 0) != pdPASS) { return; }
        ota->abort = ota->prepare = pdFALSE;
    }
    if (link != *reported_link) {
        event.type = COMM_EVT_LINK;
        event.link = link;
        event.value = 0;
        event.sequence = 0;
        if (xQueueSendToBack(event_queue, &event, 0) != pdPASS) { return; }
        *reported_link = link;
    }
    {
        UBaseType_t count = uxQueueMessagesWaiting(log_queue);
        BaseType_t full = count >= COMM_LOG_QUEUE_LEN;
        if (full != *reported_full) {
            memset(&event, 0, sizeof(event));
            event.type = COMM_EVT_LOG_QUEUE;
            event.value = count;
            if (xQueueSendToBack(event_queue, &event, 0) != pdPASS) { return; }
            *reported_full = full;
        }
    }
    if (notices->has_status &&
        xQueueSendToBack(event_queue, &notices->status, 0) == pdPASS) {
        notices->has_status = pdFALSE;
    }
    if (notices->has_names &&
        xQueueSendToBack(event_queue, &notices->names, 0) == pdPASS) {
        notices->has_names = pdFALSE;
    }
    if (notices->has_reject &&
        xQueueSendToBack(event_queue, &notices->reject, 0) == pdPASS) {
        notices->has_reject = pdFALSE;
    }
    if (notices->has_command &&
        xQueueSendToBack(event_queue, &notices->command, 0) == pdPASS) {
        notices->has_command = pdFALSE;
    }
}

/**
  * @brief  Vòng lặp của task: nhận khung, xử lý OTA rồi gửi tối đa 1 khung.
  * @param  argument: không sử dụng.
  * @retval None
  */
static void vTaskComm(void *argument)
{
    /* Đặt static vì quá lớn so với stack của task */
    static Comm_Parser parser;
    static Comm_Frame frame, outgoing;
    Comm_Log pending, removed;
    Comm_Ota ota = {0};
    Comm_Notices notices = {0};
    Comm_Reply reply;
    Comm_Results results = {{0}, {0}, 0};
    Comm_Command command;
    Comm_DoorStatus door;
    TickType_t now, last_peer = 0, last_byte = 0, last_send = 0, last_hello = 0, last_status = 0;
    uint32_t door_key, door_sent = UINT32_MAX;
    uint32_t name_t;
    uint8_t name_id, name_length;
    char name_text[COMM_NAME_MAX + 1U];
    int opened;
    uint32_t dropped = 0, seconds;
    uint16_t sequence = 0, pending_sequence = 0;
    uint8_t byte, attempts = 0;
    unsigned budget;
    BaseType_t has_pending = pdFALSE, reported_link = pdFALSE, seen_peer = pdFALSE, link;
    BaseType_t reported_full = pdFALSE;
    memset(&parser, 0, sizeof(parser));
    (void)argument;
    CommUart_Start(xTaskGetCurrentTaskHandle());
    vTaskLedWatch(LED_WDT_COMM);
    for (;;) {
        vTaskLedHeartbeat(LED_WDT_COMM);
        now = xTaskGetTickCount();
        /* Cộng dồn số giây đã trôi qua vào giờ UTC để bộ đếm tick tràn cũng không sai */
        taskENTER_CRITICAL();
        if (clock_valid) {
            seconds = (uint32_t)((TickType_t)(now - clock_tick) / configTICK_RATE_HZ);
            clock_epoch += seconds;
            clock_tick += (TickType_t)(seconds * configTICK_RATE_HZ);
        }
        taskEXIT_CRITICAL();
        /* Bị mất byte, hoặc quá 250 ms không có byte mới: bỏ khung đang nhận dở */
        if (CommUart_Dropped() != dropped) {
            dropped = CommUart_Dropped();
            parser.used = 0;
        }
        if ((TickType_t)(now - last_byte) >= prvTicks(250)) { parser.used = 0; }
        /* Giới hạn 256 byte mỗi vòng để các phần sau không bị chậm */
        for (budget = 0; budget < 256 && CommUart_Read(&byte); ++budget) {
            last_byte = xTaskGetTickCount();
            Comm_ParserFeed(&parser, byte);
            while (Comm_ParserNext(&parser, &frame)) {
                last_peer = xTaskGetTickCount();
                seen_peer = pdTRUE;
                /* ESP32 đã lưu log: bây giờ mới xóa khỏi hàng đợi */
                if (frame.type == COMM_ACK_STORED && has_pending && frame.length == 0 &&
                    frame.sequence == pending_sequence) {
                    xQueueReceive(log_queue, &removed, 0);
                    has_pending = pdFALSE;
                    attempts = 0;
                } else if (frame.type == COMM_REJECT && has_pending && frame.length == 1 &&
                           frame.sequence == pending_sequence) {
                    /* ESP32 từ chối: log sai định dạng thì bỏ, các lỗi khác thì gửi lại sau */
                    notices.reject.type = COMM_EVT_REJECT;
                    notices.reject.sequence = frame.sequence;
                    notices.reject.value = frame.payload[0];
                    notices.has_reject = pdTRUE;
                    if (frame.payload[0] == COMM_REJECT_BAD_DATA) {
                        xQueueReceive(log_queue, &removed, 0);
                        has_pending = pdFALSE;
                        attempts = 0;
                    }
                } else if (frame.type == COMM_TIME && frame.length == 4 &&
                           Comm_GetLe(frame.payload, 4) >= 1577836800UL) {
                    /* Nhận giờ UTC (chỉ nhận giờ từ năm 2020 trở đi) */
                    taskENTER_CRITICAL();
                    clock_epoch = (uint32_t)Comm_GetLe(frame.payload, 4);
                    clock_tick = xTaskGetTickCount();
                    clock_valid = pdTRUE;
                    taskEXIT_CRITICAL();
                } else if (frame.type == COMM_STATUS && frame.length == 4) {
                    notices.status.type = COMM_EVT_STATUS;
                    notices.status.sequence = frame.sequence;
                    notices.status.wifi = frame.payload[0] != 0;
                    notices.status.cloud = frame.payload[1] != 0;
                    notices.status.value = (uint32_t)Comm_GetLe(frame.payload + 2, 2);
                    notices.has_status = pdTRUE;
                } else if (frame.type == COMM_USER) {
                    /* Chỉ nhận tên có phiên bản mới hơn, để chống phát lại */
                    if (CommSeal_OpenName(&frame, boot_id, &name_id, &name_t, name_text, &name_length) &&
                        name_t > names_t[name_id]) {
                        names_t[name_id] = name_t;
                        taskENTER_CRITICAL();
                        names[name_id].length = name_length;
                        memcpy(names[name_id].name, name_text, name_length + 1U);
                        taskEXIT_CRITICAL();
                        notices.names.type = COMM_EVT_NAMES;
                        notices.names.sequence = frame.sequence;
                        notices.names.value = name_id;
                        notices.has_names = pdTRUE;
                    }
                } else if (frame.type == COMM_CMD && !ota_quiet) {
                    /* Lệnh từ xa: sai tag thì bỏ im lặng, các trường hợp khác đều trả kết quả */
                    opened = CommSeal_OpenCommand(&frame, &command);
                    if (opened < 0) {
                        prvQueueResult(&results, command.counter, COMM_CMD_REJECT_INVALID);
                    } else if (opened > 0 && COMM_REPLAY_CHECK &&
                               (command.boot != boot_id || command.counter <= cmd_last)) {
                        prvQueueResult(&results, command.counter, COMM_CMD_REJECT_REPLAY);
                    } else if (opened > 0 && ota.phase != OTA_IDLE) {
                        prvQueueResult(&results, command.counter, COMM_CMD_FAILED);
                    } else if (opened > 0 && notices.has_command) {
                        prvQueueResult(&results, command.counter, COMM_CMD_FAILED);
                    } else if (opened > 0) {
                        /* Lệnh hợp lệ: ghi nhớ số thứ tự rồi chuyển cho task điều khiển */
                        if (command.counter > cmd_last) { cmd_last = command.counter; }
                        memset(&notices.command, 0, sizeof(notices.command));
                        notices.command.type = COMM_EVT_COMMAND;
                        notices.command.sequence = frame.sequence;
                        notices.command.value = command.counter;
                        notices.command.user = command.user;
                        notices.command.cmd = command.type;
                        notices.has_command = pdTRUE;
                    }
                } else if (frame.type == COMM_OTA_PREPARE && frame.length == 36 && ota.phase == OTA_IDLE) {
                    /* ESP32 xin nạp firmware: hỏi task điều khiển */
                    ota.phase = OTA_WAIT_MAIN;
                    ota.sequence = frame.sequence;
                    ota.size = (uint32_t)Comm_GetLe(frame.payload, 4);
                    ota.since = last_peer;
                    ota.decision = -1;
                    ota.prepare = pdTRUE;
                } else if (frame.type == COMM_OTA_ABORT && frame.length == 0 &&
                           (ota.phase == OTA_WAIT_MAIN || ota.phase == OTA_QUIET) &&
                           frame.sequence == ota.sequence) {
                    /* ESP32 hủy cập nhật */
                    prvCancelOta(&ota, pdFALSE);
                }
            }
        }
        now = xTaskGetTickCount();
        /* Nhận trả lời của task điều khiển */
        while (xQueueReceive(reply_queue, &reply, 0) == pdPASS) {
            if (reply.kind == COMM_REPLY_CMD) {
                prvQueueResult(&results, reply.id, reply.value);
            } else if (ota.phase == OTA_WAIT_MAIN && (uint16_t)reply.id == ota.sequence) {
                if (!reply.value || ota.decision != pdFALSE) {
                    ota.decision = reply.value;
                }
            } else if (ota.phase == OTA_QUIET && (uint16_t)reply.id == ota.sequence && !reply.value) {
                prvCancelOta(&ota, pdTRUE);
            }
        }
        /* Task điều khiển từ chối hoặc không trả lời kịp */
        if (ota.phase == OTA_WAIT_MAIN &&
            (ota.decision == pdFALSE || (TickType_t)(now - ota.since) >= prvTicks(COMM_OTA_MAIN_MS))) {
            prvCancelOta(&ota, pdTRUE);
        }
        /* ESP32 không nạp: hoạt động trở lại */
        if (ota.phase == OTA_QUIET && (TickType_t)(now - ota.since) >= prvTicks(COMM_OTA_HOLD_MS)) {
            prvCancelOta(&ota, pdTRUE);
        }
        /* Chỉ báo READY khi đã gửi hết log và kết quả lệnh */
        if (ota.phase == OTA_WAIT_MAIN && ota.decision == pdTRUE && !has_pending &&
            uxTaskCommPendingLogs() == 0 && results.count == 0U) {
            memset(&outgoing, 0, sizeof(outgoing));
            outgoing.type = COMM_OTA_READY;
            outgoing.sequence = ota.sequence;
            if (prvSend(&outgoing)) {
                ota.phase = OTA_QUIET;
                ota.since = now;
                ota_quiet = pdTRUE;
            }
        }
        /* Gửi ABORT cho ESP32, UART bận thì thử lại ở vòng sau */
        if (ota.phase == OTA_CANCELLING && ota.wire_abort) {
            memset(&outgoing, 0, sizeof(outgoing));
            outgoing.type = COMM_OTA_ABORT;
            outgoing.sequence = ota.sequence;
            if (prvSend(&outgoing)) { ota.wire_abort = pdFALSE; }
        }
        /* Còn nhận được khung trong COMM_LINK_TIMEOUT_MS là còn kết nối */
        link = seen_peer && (TickType_t)(now - last_peer) < prvTicks(COMM_LINK_TIMEOUT_MS);
        prvPublish(&ota, &notices, link, &reported_link, &reported_full);
        if (ota.phase == OTA_CANCELLING && !ota.abort && !ota.wire_abort) {
            ota.phase = OTA_IDLE;
        }
        door_key = prvDoorStatus(&door, now);
        /* Mất kết nối: có lại thì gửi trạng thái cửa ngay */
        if (!link) { door_sent = UINT32_MAX; }
        /* Mỗi vòng gửi tối đa 1 khung, theo thứ tự ưu tiên:
           kết quả lệnh, HELLO, trạng thái cửa, log */
        if (!ota_quiet) {
            if (results.count != 0U) {
                memset(&outgoing, 0, sizeof(outgoing));
                if (prvSendUp(&outgoing, COMM_CMD_RESULT, sequence + 1U,
                              CommPb_EncodeResult(results.counter[0], results.status[0],
                                                  outgoing.payload + COMM_SEAL_HDR, COMM_PAYLOAD_MAX - COMM_SEAL_OVERHEAD))) {
                    /* Gửi được rồi mới bỏ kết quả khỏi danh sách */
                    sequence++;
                    results.count--;
                    memmove(results.counter, results.counter + 1, results.count * sizeof(results.counter[0]));
                    memmove(results.status, results.status + 1, results.count);
                }
            } else if ((TickType_t)(now - last_hello) >= prvTicks(COMM_HEARTBEAT_MS)) {
                memset(&outgoing, 0, sizeof(outgoing));
                outgoing.type = COMM_HELLO;
                outgoing.sequence = sequence + 1U;
                outgoing.length = 4;
                Comm_PutLe(outgoing.payload, COMM_FIRMWARE_VERSION, 4);
                if (prvSend(&outgoing)) { sequence++; last_hello = now; }
            } else if (link && (door_key != door_sent ||
                                (TickType_t)(now - last_status) >= prvTicks(COMM_STATUS_MS))) {
                memset(&outgoing, 0, sizeof(outgoing));
                if (prvSendUp(&outgoing, COMM_LOCK_STATUS, sequence + 1U,
                              CommPb_EncodeStatus(&door, outgoing.payload + COMM_SEAL_HDR,
                                                  COMM_PAYLOAD_MAX - COMM_SEAL_OVERHEAD))) {
                    sequence++;
                    last_status = now;
                    door_sent = door_key;
                }
            } else {
                /* Chỉ xem trước log ở đầu hàng đợi, chưa lấy ra */
                if (!has_pending && xQueuePeek(log_queue, &pending, 0) == pdPASS) {
                    has_pending = pdTRUE;
                    pending_sequence = ++sequence;
                    attempts = 0;
                }
                /* Gửi lần đầu, hoặc gửi lại khi quá hạn mà chưa có ACK */
                if (has_pending && (attempts == 0 || (TickType_t)(now - last_send) >=
                    prvTicks(attempts < 3 ? COMM_ACK_MS : COMM_RETRY_SLOW_MS))) {
                    memset(&outgoing, 0, sizeof(outgoing));
                    outgoing.type = COMM_LOG;
                    outgoing.sequence = pending_sequence;
                    outgoing.length = (uint16_t)CommSeal_Event(&pending, outgoing.payload, COMM_PAYLOAD_MAX);
                    if (outgoing.length != 0U && prvSend(&outgoing)) {
                        if (attempts < 255) { attempts++; }
                        last_send = now;
                    }
                }
            }
        }
        /* Ngủ đến khi có byte mới, tối đa 20 ms */
        ulTaskNotifyTake(pdTRUE, prvTicks(20));
    }
}
