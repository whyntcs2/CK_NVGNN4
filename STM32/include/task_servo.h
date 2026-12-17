#ifndef TASK_SERVO_H
#define TASK_SERVO_H

#include "FreeRTOS.h"
#include <stdint.h>

#define SERVO_HOLD_MS_DEFAULT   3000U

typedef enum {
    SERVO_CMD_OPEN = 0,
    SERVO_CMD_CLOSE
} Servo_CmdType;

typedef struct {
    Servo_CmdType eCmd;
    uint16_t      usHoldMs;
} Servo_Command;

BaseType_t xTaskServoCreate(UBaseType_t uxPriority);

BaseType_t xTaskServoSendCommand(Servo_CmdType eCmd, uint16_t usHoldMs, TickType_t xTicksToWait);

#endif