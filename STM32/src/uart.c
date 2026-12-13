#include "uart.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_usart.h"
#include "misc.h"
#include "task.h"

/* Nhan USART3 (AS608) bang ngat RXNE: ISR day byte vao ring buffer roi danh thuc task
 * (task notification). Task cho byte o trang thai Blocked, khong ton CPU. */
#define UART_RX_SIZE    64U     /* goi tra loi dai nhat cua AS608 = 44 byte; ring chua toi da 63 */
#define UART_ERR_FLAGS  (USART_FLAG_ORE | USART_FLAG_NE | USART_FLAG_FE | USART_FLAG_PE)

static uint8_t           ucRx[UART_RX_SIZE];    /* ISR ghi, task doc */
static volatile uint16_t usHead, usTail;        /* ISR chi sua usHead, task chi sua usTail */
static TaskHandle_t      xRxTask = NULL;        /* task duoc danh thuc khi co byte */

void uart_cfg(void)
{
    GPIO_InitTypeDef  gpio;
    USART_InitTypeDef usart;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART3, ENABLE);

    gpio.GPIO_Pin   = GPIO_Pin_10;              /* PB10: TX -> chan RX cua AS608 */
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &gpio);

    gpio.GPIO_Pin   = GPIO_Pin_11;              /* PB11: RX <- chan TX cua AS608, keo len chong byte rac */
    gpio.GPIO_Mode  = GPIO_Mode_IPU;
    GPIO_Init(GPIOB, &gpio);

    usart.USART_BaudRate            = 57600;
    usart.USART_WordLength          = USART_WordLength_8b;
    usart.USART_StopBits            = USART_StopBits_1;
    usart.USART_Parity              = USART_Parity_No;
    usart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart.USART_Mode                = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(USART3, &usart);

    USART_Cmd(USART3, ENABLE);                  /* chua bat ngat: ISR goi API FreeRTOS */
}

void uart_rx_start(void)
{
    NVIC_InitTypeDef nvic;

    xRxTask = xTaskGetCurrentTaskHandle();      /* luu truoc khi ngat co the xay ra */
    usTail  = usHead;

    nvic.NVIC_IRQChannel                   = USART3_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 6; /* >= configMAX_SYSCALL (5): duoc goi ...FromISR */
    nvic.NVIC_IRQChannelSubPriority        = 0;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);
    USART_ITConfig(USART3, USART_IT_RXNE, ENABLE);  /* RXNEIE bat ca ngat ORE */
}

void uart_send_byte(USART_TypeDef *usart, uint8_t data)
{
    while (USART_GetFlagStatus(usart, USART_FLAG_TXE) == RESET) {}
    USART_SendData(usart, data);
}

void uart_send_string(USART_TypeDef *usart, const char *s)
{
    while (*s) {
        uart_send_byte(usart, (uint8_t)*s++);
    }
}

void uart_send_hex(USART_TypeDef *usart, uint8_t b)
{
    const char hex[] = "0123456789ABCDEF";
    uart_send_byte(usart, (uint8_t)hex[b >> 4]);
    uart_send_byte(usart, (uint8_t)hex[b & 0x0F]);
}

UART_Status uart_recv_byte(uint8_t *data, uint32_t timeout_ms)
{
    TickType_t xStart   = xTaskGetTickCount();
    TickType_t xTimeout = pdMS_TO_TICKS(timeout_ms) + 1U;   /* +1: tick dang chay co the da troi gan het */
    TickType_t xElapsed;

    for (;;) {
        if (usTail != usHead) {
            *data = ucRx[usTail];
            __DMB();                            /* doc xong byte roi moi tra o cho ISR */
            usTail = (uint16_t)((usTail + 1U) % UART_RX_SIZE);
            return UART_OKE;
        }
        xElapsed = (TickType_t)(xTaskGetTickCount() - xStart);
        if (xElapsed >= xTimeout) {
            return UART_TIMEOUT;
        }
        /* Notification dem duoc: byte toi giua lan kiem tra va lan cho van khong bi lo */
        (void)ulTaskNotifyTake(pdTRUE, xTimeout - xElapsed);
    }
}

void uart_flush_rx(void)
{
    usTail = usHead;                            /* bo byte con sot trong ring */
}

void USART3_IRQHandler(void)
{
    BaseType_t xWoken = pdFALSE;
    uint16_t   usSr   = USART3->SR;
    uint16_t   usNext;
    uint8_t    ucByte;

    /* Doc SR roi DR: xoa RXNE va ca ORE/NE/FE (ORE ma khong xoa thi USART3 "diec" vinh vien) */
    if ((usSr & (USART_FLAG_RXNE | UART_ERR_FLAGS)) != 0U) {
        ucByte = (uint8_t)USART3->DR;
        if ((usSr & UART_ERR_FLAGS) == 0U) {
            usNext = (uint16_t)((usHead + 1U) % UART_RX_SIZE);
            if (usNext != usTail) {             /* ring day: bo byte, goi se sai checksum */
                ucRx[usHead] = ucByte;
                __DMB();                        /* ghi byte xong roi moi cong bo usHead */
                usHead = usNext;
            }
        }
        if (xRxTask != NULL) {
            vTaskNotifyGiveFromISR(xRxTask, &xWoken);
        }
    }
    portYIELD_FROM_ISR(xWoken);
}
