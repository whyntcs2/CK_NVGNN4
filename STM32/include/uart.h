#ifndef UART_H
#define UART_H

#include "stm32f10x.h"
#include "FreeRTOS.h"

typedef enum {
    UART_OKE,
    UART_TIMEOUT
} UART_Status;

/* Sua 24/11 (buoc 9a): AS608 chuyen tu USART1 sang USART3 de nhuong USART1 (PA9/PA10)
 * cho ESP32 - bootloader ROM cua STM32F103 chi nap duoc qua USART1 PA9/PA10 (AN2606).
 * Bo terminal debug tren USART3. USART1 do task Comm tu cau hinh.
 * Nhan USART3 bang ngat RXNE + ring buffer; gui van tham do TXE (goi lenh <= 32 byte). */
#define AS608_UART      USART3

/* Cau hinh chan va thong so (goi truoc scheduler, chua bat ngat):
 * USART3 (PB10 TX, PB11 RX): AS608, 57600 8N1 */
void uart_cfg(void);

/* Bat ngat nhan USART3. Goi trong task se doc (task AS608), sau khi scheduler chay:
 * chi task nay duoc goi uart_recv_byte / uart_flush_rx. */
void uart_rx_start(void);

void uart_send_byte(USART_TypeDef *usart, uint8_t data);
void uart_send_string(USART_TypeDef *usart, const char *s);
void uart_send_hex(USART_TypeDef *usart, uint8_t b);      /* vd 0x55 -> "55" */

/* Lay 1 byte USART3 tu ring buffer, task Blocked toi da timeout_ms neu chua co */
UART_Status uart_recv_byte(uint8_t *data, uint32_t timeout_ms);

/* Bo cac byte USART3 con sot trong ring buffer */
void uart_flush_rx(void);

#endif /* UART_H */
