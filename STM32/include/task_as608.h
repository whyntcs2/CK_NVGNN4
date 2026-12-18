#ifndef TASK_AS608_H
#define TASK_AS608_H

#include "FreeRTOS.h"
#include "queue.h"
#include <stdint.h>

#define AS608_MAX_ID        300U
#define AS608_INDEX_BYTES   ((AS608_MAX_ID + 7U) / 8U)

typedef enum {
    AS608_CMD_PAUSE = 0,
    AS608_CMD_RESUME,
    AS608_CMD_ENROLL,
    AS608_CMD_CANCEL,
    AS608_CMD_REENROLL,
    AS608_CMD_DELETE_ID,
    AS608_CMD_LOOKUP,
    AS608_CMD_READ_INDEX
} AS608_CmdType;

typedef struct {
    AS608_CmdType eCmd;
    uint16_t      usId;
} AS608_Command;

typedef enum {
    AS608_EVT_READY = 0,
    AS608_EVT_ERROR,
    AS608_EVT_MATCH,
    AS608_EVT_NO_MATCH,
    AS608_EVT_BAD_IMAGE,
    AS608_EVT_PAUSED,
    AS608_EVT_RESUMED,
    AS608_EVT_ENROLL_STEP,
    AS608_EVT_ENROLL_OK,
    AS608_EVT_ENROLL_FAIL,
    AS608_EVT_DUPLICATE,
    AS608_EVT_CANCELLED,
    AS608_EVT_DELETED,
    AS608_EVT_LOOKUP_RESULT,
    AS608_EVT_NOT_FOUND,
    AS608_EVT_TIMEOUT,
    AS608_EVT_INDEX_READY
} AS608_EventType;

typedef enum {
    AS608_STEP_PLACE_1 = 0,
    AS608_STEP_REMOVE,
    AS608_STEP_PLACE_2
} AS608_EnrollStep;

typedef enum {
    AS608_FAIL_TIMEOUT = 0,
    AS608_FAIL_MISMATCH,
    AS608_FAIL_FULL,
    AS608_FAIL_FLASH,
    AS608_FAIL_COMM,
    AS608_FAIL_INVALID_ID
} AS608_FailReason;

typedef struct {
    AS608_EventType eType;
    uint16_t        usId;
    uint16_t        usValue;
} AS608_Event;

BaseType_t xTaskAS608Create(UBaseType_t uxPriority);

BaseType_t xTaskAS608SendCommand(AS608_CmdType eCmd, uint16_t usId, TickType_t xTicksToWait);

BaseType_t xTaskAS608GetEvent(AS608_Event *pxEvent, TickType_t xTicksToWait);

QueueHandle_t xTaskAS608EventQueue(void);

BaseType_t xTaskAS608HasId(uint16_t usId);

#endif