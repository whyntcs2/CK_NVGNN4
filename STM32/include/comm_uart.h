#ifndef COMM_UART_H
#define COMM_UART_H
#include "FreeRTOS.h"
#include "task.h"
#include <stddef.h>
#include <stdint.h>
void CommUart_Init(void); /* GPIO PA9/PA10, USART1 115200 8N1; chua b?t ng?t. */
void CommUart_Start(TaskHandle_t owner); /* G?i trong Comm task sau khi scheduler dã ch?y. */
int CommUart_Read(uint8_t *byte); /* Ð?c ring RX, không ch?. */
int CommUart_Send(const uint8_t *data, size_t length); /* G?i b?t d?ng b?, tr? 0 khi TX dang b?n. */
uint32_t CommUart_Dropped(void); /* Ð?m l?i UART/ring d?y d? task b? khung dang d?. */
#endif
