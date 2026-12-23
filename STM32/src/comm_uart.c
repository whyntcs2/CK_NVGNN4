/**
  ******************************************************************************
  * @file    comm_uart.c
  * @brief   Driver USART1 nối với ESP32: nhận qua bộ đệm vòng, gửi từng khung bằng ngắt.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "comm_uart.h"
#include "comm_protocol.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_usart.h"
#include "misc.h"
#include <string.h>

/* Private define ------------------------------------------------------------*/
#define RX_SIZE 512U                        /*!< Bộ đệm vòng chừa 1 ô trống nên chứa tối đa 511 byte */

/* Private variables ---------------------------------------------------------*/
static uint8_t rx[RX_SIZE];                 /*!< Bộ đệm nhận: ISR ghi, task Comm đọc */
static uint8_t tx[COMM_FRAME_MAX];          /*!< Khung đang gửi: task Comm ghi, ISR gửi */
static volatile uint16_t head, tail;        /*!< Vị trí ghi (ISR) và vị trí đọc (task) */
static volatile uint16_t tx_pos, tx_length; /*!< Byte sẽ gửi tiếp và tổng số byte, 0: đang rảnh */
static volatile uint32_t dropped;           /*!< Số lần bị lỗi UART hoặc đầy bộ đệm */
static TaskHandle_t owner_task;             /*!< Task được đánh thức khi có dữ liệu */

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Cấu hình PA9 (TX), PA10 (RX) và USART1 115200 8N1.
  * @note   Chưa bật ngắt, vì ISR gọi API FreeRTOS nên phải chờ scheduler chạy.
  * @param  None
  * @retval None
  */
void CommUart_Init(void)
{
    GPIO_InitTypeDef gpio;
    USART_InitTypeDef uart;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_USART1, ENABLE);
    GPIO_StructInit(&gpio);
    /* PA9 là TX: alternate function push-pull */
    gpio.GPIO_Pin = GPIO_Pin_9;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(GPIOA, &gpio);
    /* PA10 là RX: kéo lên để giữ mức nghỉ khi ESP32 chưa phát */
    gpio.GPIO_Pin = GPIO_Pin_10;
    gpio.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(GPIOA, &gpio);
    USART_StructInit(&uart);
    uart.USART_BaudRate = 115200;
    USART_Init(USART1, &uart);
    USART_Cmd(USART1, ENABLE);
}

/**
  * @brief  Bật ngắt nhận của USART1. Gọi trong task Comm.
  * @param  owner: task được đánh thức khi có dữ liệu.
  * @retval None
  */
void CommUart_Start(TaskHandle_t owner)
{
    NVIC_InitTypeDef nvic;
    owner_task = owner;
    nvic.NVIC_IRQChannel = USART1_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 6; /* Phải >= 5 vì ISR gọi API FreeRTOS */
    nvic.NVIC_IRQChannelSubPriority = 0;
    nvic.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&nvic);
    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);
    USART_ITConfig(USART1, USART_IT_ERR, ENABLE);
}

/**
  * @brief  Lấy 1 byte từ bộ đệm nhận, không chờ.
  * @param  byte: nơi ghi byte lấy được.
  * @retval 1 nếu có byte, 0 nếu bộ đệm rỗng.
  */
int CommUart_Read(uint8_t *byte)
{
    if (byte == NULL || head == tail) { return 0; }
    *byte = rx[tail];
    __DMB(); /* Đọc xong dữ liệu rồi mới trả ô nhớ cho ISR */
    tail = (uint16_t)((tail + 1U) % RX_SIZE);
    return 1;
}

/**
  * @brief  Bắt đầu gửi 1 khung bằng ngắt rồi trả về ngay.
  * @param  data: dữ liệu cần gửi, được chép vào bộ đệm riêng
  * @param  length: số byte cần gửi, tối đa COMM_FRAME_MAX.
  * @retval 1 nếu đã nhận gửi, 0 nếu khung trước chưa gửi xong hoặc tham số sai.
  */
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

/**
  * @brief  Đọc bộ đếm lỗi nhận.
  * @param  None
  * @retval Số lần lỗi UART hoặc đầy bộ đệm kể từ khi khởi động.
  */
uint32_t CommUart_Dropped(void)
{
    return dropped;
}

/* Interrupt handlers --------------------------------------------------------*/
/**
  * @brief  Phục vụ ngắt USART1: nhận byte vào bộ đệm và gửi byte kế tiếp.
  * @param  None
  * @retval None
  */
void USART1_IRQHandler(void)
{
    uint32_t status = USART1->SR;
    uint16_t next;
    uint8_t byte;
    BaseType_t wake = pdFALSE;
    if (status & (USART_SR_RXNE | USART_SR_ORE | USART_SR_NE | USART_SR_FE | USART_SR_PE)) {
        /* Đọc SR rồi đọc DR để xóa cờ nhận và các cờ lỗi */
        byte = (uint8_t)USART1->DR;
        if (status & (USART_SR_ORE | USART_SR_NE | USART_SR_FE | USART_SR_PE)) {
            dropped++;
        } else if (status & USART_SR_RXNE) {
            next = (uint16_t)((head + 1U) % RX_SIZE);
            if (next == tail) { /* Bộ đệm đầy: bỏ byte mới */
                dropped++;
            } else {
                rx[head] = byte;
                __DMB(); /* Ghi xong dữ liệu rồi mới công bố head mới */
                head = next;
            }
        }
        if (owner_task != NULL) { vTaskNotifyGiveFromISR(owner_task, &wake); }
    }
    if (USART_GetITStatus(USART1, USART_IT_TXE) != RESET) {
        if (tx_pos < tx_length) {
            USART_SendData(USART1, tx[tx_pos++]);
        } else {
            /* Đã gửi hết khung: tắt ngắt TXE và báo task có thể gửi khung mới */
            USART_ITConfig(USART1, USART_IT_TXE, DISABLE);
            tx_length = 0;
            if (owner_task != NULL) { vTaskNotifyGiveFromISR(owner_task, &wake); }
        }
    }
    portEND_SWITCHING_ISR(wake);
}
