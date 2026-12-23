/**
  ******************************************************************************
  * @file    task_servo.h
  * @brief   Khai báo task servo: mở cửa theo lệnh và tự đóng sau thời gian giữ.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef TASK_SERVO_H
#define TASK_SERVO_H

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"
#include <stdint.h>

/* Exported constants --------------------------------------------------------*/
#define SERVO_HOLD_MS_DEFAULT   3000U /*!< Thời gian giữ cửa mở mặc định */

/* Exported types ------------------------------------------------------------*/
/**
  * @brief  Lệnh cho servo
  */
typedef enum {
    SERVO_CMD_OPEN = 0, /*!< Mở cửa, hết thời gian giữ thì tự đóng */
    SERVO_CMD_CLOSE     /*!< Đóng cửa ngay */
} Servo_CmdType;

/**
  * @brief  Một phần tử của hàng đợi lệnh
  */
typedef struct {
    Servo_CmdType eCmd;     /*!< Loại lệnh */
    uint16_t      usHoldMs; /*!< Thời gian giữ cửa mở (ms), 0: dùng giá trị mặc định */
} Servo_Command;

/* Exported functions --------------------------------------------------------*/
BaseType_t xTaskServoCreate(UBaseType_t uxPriority);

BaseType_t xTaskServoSendCommand(Servo_CmdType eCmd, uint16_t usHoldMs, TickType_t xTicksToWait);

#endif /* TASK_SERVO_H */
