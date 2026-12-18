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

typedef struct {
    uint32_t id;
    uint8_t kind;
    uint8_t value;
} Comm_Reply;
#define COMM_REPLY_OTA 0U
#define COMM_REPLY_CMD 1U

typedef struct {
    uint32_t counter[4];
    uint8_t status[4];
    uint8_t count;
} Comm_Results;

typedef struct {
    TickType_t lock_end, door_end;
    uint16_t fingerprints;
    uint8_t lock, door_open, sensor_ok;
} Comm_DoorShadow;

typedef enum {
    OTA_IDLE,
    OTA_WAIT_MAIN,
    OTA_QUIET,
    OTA_CANCELLING
} Comm_OtaPhase;

typedef struct {
    Comm_OtaPhase phase;
    uint16_t sequence;
    uint32_t size;
    TickType_t since;
    BaseType_t decision;
    BaseType_t prepare;
    BaseType_t abort;
    BaseType_t wire_abort;
} Comm_Ota;

typedef struct {
    Comm_Event status;
    Comm_Event names;
    Comm_Event reject;
    Comm_Event command;
    BaseType_t has_status, has_names, has_reject;
    BaseType_t has_command;
} Comm_Notices;

static QueueHandle_t log_queue, event_queue, reply_queue;
typedef struct {
    uint8_t length;
    char name[COMM_NAME_MAX + 1U];
} Comm_Name;
static Comm_Name names[COMM_USER_MAX];
static uint32_t names_t[COMM_USER_MAX];
static uint32_t cmd_last;
static Comm_DoorShadow door_shadow;
static uint32_t boot_id, event_counter;
static uint32_t clock_epoch;
static TickType_t clock_tick;
static BaseType_t clock_valid;
static volatile BaseType_t ota_quiet;
static void vTaskComm(void *argument);

static TickType_t prvTicks(uint32_t ms)
{
    TickType_t ticks = pdMS_TO_TICKS(ms);
    return ticks != 0 ? ticks : 1;
}

void vTaskCommInitHardware(void)
{
    CommUart_Init();
}

static void prvDeleteQueues(void)
{
    if (reply_queue != NULL) { vQueueDelete(reply_queue); }
    if (event_queue != NULL) { vQueueDelete(event_queue); }
    if (log_queue != NULL) { vQueueDelete(log_queue); }
    reply_queue = event_queue = log_queue = NULL;
}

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

BaseType_t xTaskCommLog(uint16_t user, uint8_t method, uint8_t result,
                       uint8_t door, uint8_t reason)
{
    Comm_Log record;
    if (prvMakeLog(&record, user, method, result, door, reason) != pdPASS) { return pdFAIL; }
    return xQueueSendToBack(log_queue, &record, 0);
}

UBaseType_t uxTaskCommPendingLogs(void)
{
    return (log_queue != NULL) ? uxQueueMessagesWaiting(log_queue) : 0;
}

BaseType_t xTaskCommGetEvent(Comm_Event *event, TickType_t wait)
{
    if (event_queue == NULL || event == NULL) { return pdFAIL; }
    return xQueueReceive(event_queue, event, wait);
}

QueueHandle_t xTaskCommEventQueue(void)
{
    return event_queue;
}

BaseType_t xTaskCommOtaRespond(uint16_t sequence, BaseType_t allow)
{
    Comm_Reply reply;
    if (reply_queue == NULL) { return pdFAIL; }
    reply.id = sequence;
    reply.kind = COMM_REPLY_OTA;
    reply.value = allow != pdFALSE;
    return xQueueSendToBack(reply_queue, &reply, 0);
}

BaseType_t xTaskCommCommandResult(uint32_t counter, uint8_t status)
{
    Comm_Reply reply;
    if (reply_queue == NULL) { return pdFAIL; }
    reply.id = counter;
    reply.kind = COMM_REPLY_CMD;
    reply.value = status;
    return xQueueSendToBack(reply_queue, &reply, 0);
}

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

static int prvSend(const Comm_Frame *frame)
{
    static uint8_t bytes[COMM_FRAME_MAX];
    size_t count = Comm_Encode(frame, bytes, sizeof(bytes));
    return count != 0 && CommUart_Send(bytes, count);
}

static void prvQueueResult(Comm_Results *results, uint32_t counter, uint8_t status)
{
    if (results->count < 4U) {
        results->counter[results->count] = counter;
        results->status[results->count++] = status;
    }
}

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

static int prvSendUp(Comm_Frame *out, uint8_t type, uint16_t sequence, size_t pb_length)
{
    uint32_t counter;
    if (pb_length == 0U) { return 0; }
    taskENTER_CRITICAL();
    counter = event_counter != UINT32_MAX ? ++event_counter : 0U;
    taskEXIT_CRITICAL();
    if (counter == 0U) { return 0; }
    out->type = type;
    out->sequence = sequence;
    out->length = (uint16_t)CommSeal_Up(type, boot_id, counter, out->payload, pb_length);
    return out->length != 0U && prvSend(out);
}

static void prvCancelOta(Comm_Ota *ota, BaseType_t send_abort)
{
    ota->phase = OTA_CANCELLING;
    ota->prepare = pdFALSE;
    ota->abort = pdTRUE;
    ota->wire_abort = send_abort;
    ota_quiet = pdFALSE;
}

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

static void vTaskComm(void *argument)
{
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
        taskENTER_CRITICAL();
        if (clock_valid) {
            seconds = (uint32_t)((TickType_t)(now - clock_tick) / configTICK_RATE_HZ);
            clock_epoch += seconds;
            clock_tick += (TickType_t)(seconds * configTICK_RATE_HZ);
        }
        taskEXIT_CRITICAL();
        if (CommUart_Dropped() != dropped) {
            dropped = CommUart_Dropped();
            parser.used = 0;
        }
        if ((TickType_t)(now - last_byte) >= prvTicks(250)) { parser.used = 0; }
        for (budget = 0; budget < 256 && CommUart_Read(&byte); ++budget) {
            last_byte = xTaskGetTickCount();
            Comm_ParserFeed(&parser, byte);
            while (Comm_ParserNext(&parser, &frame)) {
                last_peer = xTaskGetTickCount();
                seen_peer = pdTRUE;
                if (frame.type == COMM_ACK_STORED && has_pending && frame.length == 0 &&
                    frame.sequence == pending_sequence) {
                    xQueueReceive(log_queue, &removed, 0);
                    has_pending = pdFALSE;
                    attempts = 0;
                } else if (frame.type == COMM_REJECT && has_pending && frame.length == 1 &&
                           frame.sequence == pending_sequence) {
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
                    ota.phase = OTA_WAIT_MAIN;
                    ota.sequence = frame.sequence;
                    ota.size = (uint32_t)Comm_GetLe(frame.payload, 4);
                    ota.since = last_peer;
                    ota.decision = -1;
                    ota.prepare = pdTRUE;
                } else if (frame.type == COMM_OTA_ABORT && frame.length == 0 &&
                           (ota.phase == OTA_WAIT_MAIN || ota.phase == OTA_QUIET) &&
                           frame.sequence == ota.sequence) {
                    prvCancelOta(&ota, pdFALSE);
                }
            }
        }
        now = xTaskGetTickCount();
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
        if (ota.phase == OTA_WAIT_MAIN &&
            (ota.decision == pdFALSE || (TickType_t)(now - ota.since) >= prvTicks(COMM_OTA_MAIN_MS))) {
            prvCancelOta(&ota, pdTRUE);
        }
        if (ota.phase == OTA_QUIET && (TickType_t)(now - ota.since) >= prvTicks(COMM_OTA_HOLD_MS)) {
            prvCancelOta(&ota, pdTRUE);
        }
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
        if (ota.phase == OTA_CANCELLING && ota.wire_abort) {
            memset(&outgoing, 0, sizeof(outgoing));
            outgoing.type = COMM_OTA_ABORT;
            outgoing.sequence = ota.sequence;
            if (prvSend(&outgoing)) { ota.wire_abort = pdFALSE; }
        }
        link = seen_peer && (TickType_t)(now - last_peer) < prvTicks(COMM_LINK_TIMEOUT_MS);
        prvPublish(&ota, &notices, link, &reported_link, &reported_full);
        if (ota.phase == OTA_CANCELLING && !ota.abort && !ota.wire_abort) {
            ota.phase = OTA_IDLE;
        }
        door_key = prvDoorStatus(&door, now);
        if (!link) { door_sent = UINT32_MAX; }
        if (!ota_quiet) {
            if (results.count != 0U) {
                memset(&outgoing, 0, sizeof(outgoing));
                if (prvSendUp(&outgoing, COMM_CMD_RESULT, sequence + 1U,
                              CommPb_EncodeResult(results.counter[0], results.status[0],
                                                  outgoing.payload + COMM_SEAL_HDR, COMM_PAYLOAD_MAX - COMM_SEAL_OVERHEAD))) {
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
                if (!has_pending && xQueuePeek(log_queue, &pending, 0) == pdPASS) {
                    has_pending = pdTRUE;
                    pending_sequence = ++sequence;
                    attempts = 0;
                }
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
        ulTaskNotifyTake(pdTRUE, prvTicks(20));
    }
}
