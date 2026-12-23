/**
  ******************************************************************************
  * @file    comm_uart.h
  * @brief   Khai báo driver USART1 nối với ESP32 (PA9 TX, PA10 RX, 115200 8N1).
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef COMM_UART_H
#define COMM_UART_H

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"
#include "task.h"
#include <stddef.h>
#include <stdint.h>

/* Exported functions --------------------------------------------------------*/
void CommUart_Init(void);
void CommUart_Start(TaskHandle_t owner);
int CommUart_Read(uint8_t *byte);
int CommUart_Send(const uint8_t *data, size_t length);
uint32_t CommUart_Dropped(void);
#endif /* COMM_UART_H */
