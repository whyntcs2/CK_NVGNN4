/* Thu vien I2C1 master - tach tu oled.c (24/11).
 *
 * Moi giao dich ghi chay bang ngat (EV + ER): ISR gui dia chi, tung byte du lieu, roi STOP,
 * xong thi danh thuc task goi bang task notification. Trong luc bus dang truyen (~11ms cho
 * 1 dong OLED o 100kHz) task goi nam Blocked, task khac duoc chay.
 * Chi phat 9 xung go ket bus (prvBusRecover) van dung delay_us vi can tre cap micro giay. */
#include "i2c.h"
#include "delay.h"
#include "task.h"
#include "misc.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_i2c.h"

#define I2C_PORT            I2C1
#define I2C_PORT_CLOCK      RCC_APB1Periph_I2C1
#define I2C_GPIO_CLOCK      RCC_APB2Periph_GPIOB
#define I2C_SCL_PIN         GPIO_Pin_6
#define I2C_SDA_PIN         GPIO_Pin_7
#define I2C_IRQ_PRIORITY    7U          /* >= 5 (syscall); thap hon UART (6) vi I2C chiu duoc tre */
#define I2C_IT_ALL          (I2C_IT_EVT | I2C_IT_BUF | I2C_IT_ERR)
#define I2C_SR1_ERRORS      (I2C_SR1_AF | I2C_SR1_BERR | I2C_SR1_ARLO | I2C_SR1_OVR)
#define I2C_XFER_TIMEOUT_MS 50U         /* 1 dong 127 byte o 100kHz mat ~12ms */
#define I2C_IDLE_TIMEOUT_MS 20U

static uint32_t ulClock = 100000UL;

/* Trang thai giao dich: task ghi truoc khi bat ngat, sau do chi ISR sua */
static const uint8_t      *pucTx;
static uint16_t            usTxLen;
static volatile uint16_t   usTxPos;
static uint8_t             ucAddrByte;
static volatile I2C_Status eResult;
static volatile TaskHandle_t xWaiter = NULL;

static void       prvBusRecover(void);
static void       prvConfig(void);
static I2C_Status prvWaitIdle(void);
static void       prvFinishFromISR(I2C_Status eStatus);

void i2c_init(uint32_t ulClockHz)
{
    NVIC_InitTypeDef nvic;

    ulClock = ulClockHz;
    RCC_APB2PeriphClockCmd(I2C_GPIO_CLOCK, ENABLE);
    RCC_APB1PeriphClockCmd(I2C_PORT_CLOCK, ENABLE);
    prvBusRecover();                    /* STM32 vua reset giua giao dich: thiet bi co the dang giu SDA */
    prvConfig();

    nvic.NVIC_IRQChannelPreemptionPriority = I2C_IRQ_PRIORITY;
    nvic.NVIC_IRQChannelSubPriority        = 0;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    nvic.NVIC_IRQChannel                   = I2C1_EV_IRQn;
    NVIC_Init(&nvic);
    nvic.NVIC_IRQChannel                   = I2C1_ER_IRQn;
    NVIC_Init(&nvic);
}

I2C_Status i2c_write(uint8_t ucAddr7, const uint8_t *pucData, uint16_t usLen)
{
    if (usLen == 0U || prvWaitIdle() != I2C_OK) {
        return I2C_ERR_TIMEOUT;
    }

    pucTx      = pucData;
    usTxLen    = usLen;
    usTxPos    = 0U;
    ucAddrByte = (uint8_t)(ucAddr7 << 1);   /* bit 0 = 0: ghi */
    eResult    = I2C_ERR_TIMEOUT;
    (void)ulTaskNotifyTake(pdTRUE, 0);      /* bo notification cu (neu co) */
    xWaiter    = xTaskGetCurrentTaskHandle();

    I2C_ITConfig(I2C_PORT, I2C_IT_ALL, ENABLE);
    I2C_GenerateSTART(I2C_PORT, ENABLE);

    if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(I2C_XFER_TIMEOUT_MS) + 1U) == 0U) {
        /* Het gio: tat ngat trong vung gang de ISR khong danh thuc nham lan sau */
        taskENTER_CRITICAL();
        I2C_ITConfig(I2C_PORT, I2C_IT_ALL, DISABLE);
        xWaiter = NULL;
        taskEXIT_CRITICAL();
        return I2C_ERR_TIMEOUT;             /* nguoi goi go ket bang i2c_recover() */
    }
    return eResult;
}

void i2c_recover(void)
{
    I2C_ITConfig(I2C_PORT, I2C_IT_ALL, DISABLE);
    I2C_GenerateSTOP(I2C_PORT, ENABLE);
    I2C_Cmd(I2C_PORT, DISABLE);
    prvBusRecover();
    prvConfig();
}

/* ================== Ngat ================== */

void I2C1_EV_IRQHandler(void)
{
    uint16_t usSr1 = I2C_PORT->SR1;

    if ((usSr1 & I2C_SR1_SB) != 0U) {
        I2C_PORT->DR = ucAddrByte;          /* EV5: doc SR1 roi ghi DR xoa SB */
    } else if ((usSr1 & I2C_SR1_ADDR) != 0U) {
        (void)I2C_PORT->SR2;                /* EV6: doc SR1 roi SR2 xoa ADDR */
        I2C_PORT->DR = pucTx[usTxPos++];    /* EV8_1: byte dau vao thang DR */
    } else if ((usSr1 & I2C_SR1_TXE) != 0U) {
        if (usTxPos < usTxLen) {
            I2C_PORT->DR = pucTx[usTxPos++];            /* EV8 */
        } else if ((usSr1 & I2C_SR1_BTF) != 0U) {
            I2C_PORT->CR1 |= I2C_CR1_STOP;              /* EV8_2: byte cuoi da ra day */
            prvFinishFromISR(I2C_OK);
        } else {
            I2C_PORT->CR2 &= (uint16_t)~I2C_CR2_ITBUFEN; /* het du lieu: chi cho BTF */
        }
    }
}

void I2C1_ER_IRQHandler(void)
{
    /* NACK (AF), loi bus, mat quyen bus: bo giao dich. Co loi la rc_w0: ghi 0 de xoa */
    I2C_PORT->SR1 = (uint16_t)~I2C_SR1_ERRORS;
    I2C_PORT->CR1 |= I2C_CR1_STOP;
    prvFinishFromISR(I2C_ERR_TIMEOUT);
}

static void prvFinishFromISR(I2C_Status eStatus)
{
    BaseType_t xWoken = pdFALSE;

    I2C_PORT->CR2 &= (uint16_t)~(I2C_CR2_ITEVTEN | I2C_CR2_ITBUFEN | I2C_CR2_ITERREN);
    eResult = eStatus;
    if (xWaiter != NULL) {
        vTaskNotifyGiveFromISR(xWaiter, &xWoken);
        xWaiter = NULL;
    }
    portYIELD_FROM_ISR(xWoken);
}

/* ================== Noi bo ================== */

/* Cho STOP cua giao dich truoc xong (khong duoc dat START khi STOP chua xong).
 * Phan cung xoa STOP/BUSY ~10us sau khi ISR dat STOP nen chi quay vai vong;
 * khong co ngat nao bao viec nay. Ket that su (thiet bi giu SDA) thi het gio. */
static I2C_Status prvWaitIdle(void)
{
    TickType_t xStart = xTaskGetTickCount();

    while ((I2C_PORT->CR1 & I2C_CR1_STOP) != 0U ||
           I2C_GetFlagStatus(I2C_PORT, I2C_FLAG_BUSY) != RESET) {
        if ((TickType_t)(xTaskGetTickCount() - xStart) > pdMS_TO_TICKS(I2C_IDLE_TIMEOUT_MS)) {
            return I2C_ERR_TIMEOUT;
        }
        taskYIELD();
    }
    return I2C_OK;
}

/* Go ket bus (chuan I2C): thiet bi bi ngat giua byte van giu SDA = 0 cho clock tiep theo.
 * Dieu khien SCL bang GPIO, phat toi da 9 xung cho thiet bi nha SDA, roi tao STOP. */
static void prvBusRecover(void)
{
    GPIO_InitTypeDef gpio;
    uint8_t i;

    gpio.GPIO_Pin   = I2C_SCL_PIN | I2C_SDA_PIN;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode  = GPIO_Mode_Out_OD;     /* GPIO thuong, open-drain (dien tro keo len tren module) */
    GPIO_Init(GPIOB, &gpio);
    GPIO_SetBits(GPIOB, I2C_SCL_PIN | I2C_SDA_PIN);
    delay_us(10);

    for (i = 0; i < 9U; i++) {
        if (GPIO_ReadInputDataBit(GPIOB, I2C_SDA_PIN) != 0U) {
            break;                          /* thiet bi da nha SDA */
        }
        GPIO_ResetBits(GPIOB, I2C_SCL_PIN);
        delay_us(5);
        GPIO_SetBits(GPIOB, I2C_SCL_PIN);
        delay_us(5);
    }

    /* STOP: SDA 0 -> 1 trong luc SCL = 1 */
    GPIO_ResetBits(GPIOB, I2C_SCL_PIN);
    delay_us(5);
    GPIO_ResetBits(GPIOB, I2C_SDA_PIN);
    delay_us(5);
    GPIO_SetBits(GPIOB, I2C_SCL_PIN);
    delay_us(5);
    GPIO_SetBits(GPIOB, I2C_SDA_PIN);
    delay_us(5);
}

/* Giao chan cho I2C1 roi khoi tao lai khoi I2C1 tu dau (I2C_DeInit = reset qua RCC, xoa BUSY ket) */
static void prvConfig(void)
{
    GPIO_InitTypeDef gpio;
    I2C_InitTypeDef  i2c;

    gpio.GPIO_Pin   = I2C_SCL_PIN | I2C_SDA_PIN;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode  = GPIO_Mode_AF_OD;
    GPIO_Init(GPIOB, &gpio);

    I2C_DeInit(I2C_PORT);
    I2C_StructInit(&i2c);
    i2c.I2C_ClockSpeed          = ulClock;
    i2c.I2C_Mode                = I2C_Mode_I2C;
    i2c.I2C_DutyCycle           = I2C_DutyCycle_2;
    i2c.I2C_OwnAddress1         = 0x00U;
    i2c.I2C_Ack                 = I2C_Ack_Enable;
    i2c.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
    I2C_Init(I2C_PORT, &i2c);
    I2C_Cmd(I2C_PORT, ENABLE);
}
