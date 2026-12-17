#ifndef TASK_COMM_H
#define TASK_COMM_H
#include "FreeRTOS.h"
#include "queue.h"
#include "comm_protocol.h"
#include "comm_pb.h"

typedef enum {
    COMM_EVT_LINK,
    COMM_EVT_STATUS,
    COMM_EVT_NAMES,
    COMM_EVT_OTA_PREPARE,
    COMM_EVT_OTA_ABORT,
    COMM_EVT_REJECT,
    COMM_EVT_COMMAND,
    COMM_EVT_LOG_QUEUE
} Comm_EventType;
typedef struct {
    Comm_EventType type;
    uint32_t value;
    uint16_t sequence;
    uint8_t link, wifi, cloud;
    uint8_t cmd;
    uint16_t user;
} Comm_Event;

void vTaskCommInitHardware(void);
BaseType_t xTaskCommCreate(UBaseType_t priority);
BaseType_t xTaskCommLog(uint16_t user, uint8_t method, uint8_t result, uint8_t door, uint8_t reason);
BaseType_t xTaskCommGetEvent(Comm_Event *event, TickType_t wait);
QueueHandle_t xTaskCommEventQueue(void);
BaseType_t xTaskCommOtaRespond(uint16_t sequence, BaseType_t allow);
BaseType_t xTaskCommCommandResult(uint32_t counter, uint8_t status);
void vTaskCommSetDoor(uint8_t lock, TickType_t lock_end, uint8_t door_open, TickType_t door_end,
                      uint8_t sensor_ok, uint16_t fingerprints);
BaseType_t xTaskCommCopyName(uint16_t user, char *out, size_t capacity);
UBaseType_t uxTaskCommPendingLogs(void);
#endif
