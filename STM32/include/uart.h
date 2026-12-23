/**
  ******************************************************************************
  * @file    uart.h
  * @brief   Khai báo driver USART3 nối với AS608 (PB10 TX, PB11 RX, 57600 8N1).
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef UART_H
#define UART_H

/* Includes ------------------------------------------------------------------*/
#include "stm32f10x.h"
#include "FreeRTOS.h"

/* Exported types ------------------------------------------------------------*/
/**
  * @brief  Kết quả nhận 1 byte
  */
typedef enum {
    UART_OKE,    /*!< Đã nhận được byte */
    UART_TIMEOUT /*!< Hết giờ mà không có byte nào */
} UART_Status;

/* Exported constants --------------------------------------------------------*/
#define AS608_UART      USART3 /*!< Cổng UART nối với AS608 */

/* Exported functions --------------------------------------------------------*/
void uart_cfg(void);

void uart_rx_start(void);

void uart_send_byte(USART_TypeDef *usart, uint8_t data);

UART_Status uart_recv_byte(uint8_t *data, uint32_t timeout_ms);

void uart_flush_rx(void);

#endif /* UART_H */
