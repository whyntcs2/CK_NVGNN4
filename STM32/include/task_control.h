/**
  ******************************************************************************
  * @file    task_control.h
  * @brief   Khai báo task điều khiển, nơi xử lý toàn bộ logic của khóa cửa.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef TASK_CONTROL_H
#define TASK_CONTROL_H

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"

/* Exported functions --------------------------------------------------------*/
BaseType_t xTaskControlCreate(UBaseType_t uxPriority);

#endif /* TASK_CONTROL_H */
