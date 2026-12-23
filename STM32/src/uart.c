/**
  ******************************************************************************
  * @file    uart.c
  * @brief   Driver USART3 nối với AS608: gửi chờ bận, nhận bằng ngắt qua bộ đệm vòng.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "uart.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_usart.h"
#include "misc.h"
#include "task.h"

/* Private define ------------------------------------------------------------*/
#define UART_RX_SIZE    64U /*!< Kích thước bộ đệm nhận */
/* Tràn, nhiễu, sai khung, sai parity */
#define UART_ERR_FLAGS  (USART_FLAG_ORE | USART_FLAG_NE | USART_FLAG_FE | USART_FLAG_PE)

/* Private variables ---------------------------------------------------------*/
static uint8_t           ucRx[UART_RX_SIZE]; /*!< Bộ đệm vòng: ISR ghi, task AS608 đọc */
static volatile uint16_t usHead, usTail;     /*!< Vị trí ghi (ISR) và vị trí đọc (task) */
static TaskHandle_t      xRxTask = NULL;     /*!< Task được đánh thức khi có byte */

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Cấu hình PB10 (TX), PB11 (RX) và USART3 57600 8N1.
  * @note   Chưa bật ngắt, xem uart_rx_start().
  * @param  None
  * @retval None
  */
void uart_cfg(void)
{
    GPIO_InitTypeDef  gpio;
    USART_InitTypeDef usart;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART3, ENABLE);

    /* PB10 là TX: alternate function push-pull */
    gpio.GPIO_Pin   = GPIO_Pin_10;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &gpio);

    /* PB11 là RX: ngõ vào kéo lên */
    gpio.GPIO_Pin   = GPIO_Pin_11;
    gpio.GPIO_Mode  = GPIO_Mode_IPU;
    GPIO_Init(GPIOB, &gpio);

    usart.USART_BaudRate            = 57600;
    usart.USART_WordLength          = USART_WordLength_8b;
    usart.USART_StopBits            = USART_StopBits_1;
    usart.USART_Parity              = USART_Parity_No;
    usart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart.USART_Mode                = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(USART3, &usart);

    USART_Cmd(USART3, ENABLE);
}

/**
  * @brief  Bật ngắt nhận. Task gọi hàm này là task được đánh thức khi có byte.
  * @note   Chỉ gọi trong task, sau khi scheduler chạy.
  * @param  None
  * @retval None
  */
void uart_rx_start(void)
{
    NVIC_InitTypeDef nvic;

    xRxTask = xTaskGetCurrentTaskHandle();
    usTail  = usHead;

    nvic.NVIC_IRQChannel                   = USART3_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 6; /* Phải >= 5 vì ISR gọi API FreeRTOS */
    nvic.NVIC_IRQChannelSubPriority        = 0;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);
    USART_ITConfig(USART3, USART_IT_RXNE, ENABLE);
}

/**
  * @brief  Gửi 1 byte, chờ đến khi thanh ghi gửi trống.
  * @param  usart: cổng UART
  * @param  data: byte cần gửi.
  * @retval None
  */
void uart_send_byte(USART_TypeDef *usart, uint8_t data)
{
    while (USART_GetFlagStatus(usart, USART_FLAG_TXE) == RESET) {}
    USART_SendData(usart, data);
}

/**
  * @brief  Nhận 1 byte, task bị Blocked trong lúc chờ.
  * @param  data: nơi ghi byte nhận được
  * @param  timeout_ms: thời gian chờ tối đa, đơn vị ms.
  * @retval UART_OKE nếu có byte, UART_TIMEOUT nếu hết giờ.
  */
UART_Status uart_recv_byte(uint8_t *data, uint32_t timeout_ms)
{
    TickType_t xStart   = xTaskGetTickCount();
    TickType_t xTimeout = pdMS_TO_TICKS(timeout_ms) + 1U; /* Cộng 1 tick vì tick đầu có thể gần hết */
    TickType_t xElapsed;

    for (;;) {
        if (usTail != usHead) {
            *data = ucRx[usTail];
            __DMB(); /* Đọc xong dữ liệu rồi mới trả ô nhớ cho ISR */
            usTail = (uint16_t)((usTail + 1U) % UART_RX_SIZE);
            return UART_OKE;
        }
        xElapsed = (TickType_t)(xTaskGetTickCount() - xStart);
        if (xElapsed >= xTimeout) {
            return UART_TIMEOUT;
        }
        (void)ulTaskNotifyTake(pdTRUE, xTimeout - xElapsed);
    }
}

/**
  * @brief  Bỏ toàn bộ byte đã nhận nhưng chưa đọc.
  * @param  None
  * @retval None
  */
void uart_flush_rx(void)
{
    usTail = usHead;
}

/* Interrupt handlers --------------------------------------------------------*/
/**
  * @brief  Phục vụ ngắt nhận USART3: cất byte vào bộ đệm và đánh thức task.
  * @param  None
  * @retval None
  */
void USART3_IRQHandler(void)
{
    BaseType_t xWoken = pdFALSE;
    uint16_t   usSr   = USART3->SR;
    uint16_t   usNext;
    uint8_t    ucByte;

    if ((usSr & (USART_FLAG_RXNE | UART_ERR_FLAGS)) != 0U) {
        /* Đọc SR rồi đọc DR để xóa cờ nhận và các cờ lỗi */
        ucByte = (uint8_t)USART3->DR;
        if ((usSr & UART_ERR_FLAGS) == 0U) {
            usNext = (uint16_t)((usHead + 1U) % UART_RX_SIZE);
            if (usNext != usTail) { /* Bộ đệm đầy thì bỏ byte mới */
                ucRx[usHead] = ucByte;
                __DMB();
                usHead = usNext;
            }
        }
        if (xRxTask != NULL) {
            vTaskNotifyGiveFromISR(xRxTask, &xWoken);
        }
    }
    portYIELD_FROM_ISR(xWoken);
}
