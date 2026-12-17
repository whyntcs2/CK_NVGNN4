#ifndef UART_H
#define UART_H

#include "stm32f10x.h"
#include "FreeRTOS.h"

typedef enum {
    UART_OKE,
    UART_TIMEOUT
} UART_Status;

#define AS608_UART      USART3

void uart_cfg(void);

void uart_rx_start(void);

void uart_send_byte(USART_TypeDef *usart, uint8_t data);

UART_Status uart_recv_byte(uint8_t *data, uint32_t timeout_ms);

void uart_flush_rx(void);

#endif
