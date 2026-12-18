#include "comm_uart.h"
#include "comm_protocol.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_usart.h"
#include "misc.h"
#include <string.h>

#define RX_SIZE 512U
static uint8_t rx[RX_SIZE];
static uint8_t tx[COMM_FRAME_MAX];
static volatile uint16_t head, tail;
static volatile uint16_t tx_pos, tx_length;
static volatile uint32_t dropped;
static TaskHandle_t owner_task;

void CommUart_Init(void)
{
    GPIO_InitTypeDef gpio;
    USART_InitTypeDef uart;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_USART1, ENABLE);
    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin = GPIO_Pin_9;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(GPIOA, &gpio);
    gpio.GPIO_Pin = GPIO_Pin_10;
    gpio.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(GPIOA, &gpio);
    USART_StructInit(&uart);
    uart.USART_BaudRate = 115200;
    USART_Init(USART1, &uart);
    USART_Cmd(USART1, ENABLE);
}

void CommUart_Start(TaskHandle_t owner)
{
    NVIC_InitTypeDef nvic;
    owner_task = owner;
    nvic.NVIC_IRQChannel = USART1_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 6;
    nvic.NVIC_IRQChannelSubPriority = 0;
    nvic.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&nvic);
    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);
    USART_ITConfig(USART1, USART_IT_ERR, ENABLE);
}

int CommUart_Read(uint8_t *byte)
{
    if (byte == NULL || head == tail) { return 0; }
    *byte = rx[tail];
    __DMB();
    tail = (uint16_t)((tail + 1U) % RX_SIZE);
    return 1;
}

int CommUart_Send(const uint8_t *data, size_t length)
{
    int sent = 0;
    if (data == NULL || length == 0 || length > sizeof(tx)) { return 0; }
    taskENTER_CRITICAL();
    if (tx_length == 0) {
        memcpy(tx, data, length);
        tx_pos = 0;
        tx_length = (uint16_t)length;
        USART_ITConfig(USART1, USART_IT_TXE, ENABLE);
        sent = 1;
    }
    taskEXIT_CRITICAL();
    return sent;
}

uint32_t CommUart_Dropped(void)
{
    return dropped;
}

void USART1_IRQHandler(void)
{
    uint32_t status = USART1->SR;
    uint16_t next;
    uint8_t byte;
    BaseType_t wake = pdFALSE;
    if (status & (USART_SR_RXNE | USART_SR_ORE | USART_SR_NE | USART_SR_FE | USART_SR_PE)) {
        byte = (uint8_t)USART1->DR;
        if (status & (USART_SR_ORE | USART_SR_NE | USART_SR_FE | USART_SR_PE)) {
            dropped++;
        } else if (status & USART_SR_RXNE) {
            next = (uint16_t)((head + 1U) % RX_SIZE);
            if (next == tail) {
                dropped++;
            } else {
                rx[head] = byte;
                __DMB();
                head = next;
            }
        }
        if (owner_task != NULL) { vTaskNotifyGiveFromISR(owner_task, &wake); }
    }
    if (USART_GetITStatus(USART1, USART_IT_TXE) != RESET) {
        if (tx_pos < tx_length) {
            USART_SendData(USART1, tx[tx_pos++]);
        } else {
            USART_ITConfig(USART1, USART_IT_TXE, DISABLE);
            tx_length = 0;
            if (owner_task != NULL) { vTaskNotifyGiveFromISR(owner_task, &wake); }
        }
    }
    portEND_SWITCHING_ISR(wake);
}
