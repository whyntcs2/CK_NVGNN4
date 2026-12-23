/**
  ******************************************************************************
  * @file    i2c.c
  * @brief   Driver I2C1 master truyền bằng ngắt. Task gọi bị Blocked đến khi truyền xong
  *          nên không chiếm CPU trong lúc bus đang chạy.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "i2c.h"
#include "delay.h"
#include "task.h"
#include "misc.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_i2c.h"

/* Private define ------------------------------------------------------------*/
#define I2C_PORT            I2C1
#define I2C_PORT_CLOCK      RCC_APB1Periph_I2C1
#define I2C_GPIO_CLOCK      RCC_APB2Periph_GPIOB
/* PB6 là SCL, PB7 là SDA */
#define I2C_SCL_PIN         GPIO_Pin_6
#define I2C_SDA_PIN         GPIO_Pin_7
#define I2C_IRQ_PRIORITY    7U /*!< Phải >= 5 vì ISR gọi API FreeRTOS; thấp hơn UART (6) */
#define I2C_IT_ALL          (I2C_IT_EVT | I2C_IT_BUF | I2C_IT_ERR) /*!< Ngắt sự kiện, bộ đệm và lỗi */
/* NACK, lỗi bus, mất quyền bus, tràn */
#define I2C_SR1_ERRORS      (I2C_SR1_AF | I2C_SR1_BERR | I2C_SR1_ARLO | I2C_SR1_OVR)
#define I2C_XFER_TIMEOUT_MS 50U                                    /*!< 1 dòng OLED 127 byte ở 100 kHz mất khoảng 12 ms */
#define I2C_IDLE_TIMEOUT_MS 20U                                    /*!< Thời gian tối đa chờ bus rảnh */

/* Private variables ---------------------------------------------------------*/
static uint32_t ulClock = 100000UL; /*!< Tốc độ bus, giữ lại để cấu hình lại khi gỡ kẹt */

/* Trạng thái của giao dịch: task ghi trước khi bật ngắt, sau đó chỉ ISR sửa */
static const uint8_t      *pucTx;            /*!< Dữ liệu cần gửi */
static uint16_t            usTxLen;          /*!< Số byte cần gửi */
static volatile uint16_t   usTxPos;          /*!< Byte sẽ gửi tiếp theo */
static uint8_t             ucAddrByte;       /*!< Địa chỉ 7 bit dịch trái 1, bit 0 = 0 là ghi */
static volatile I2C_Status eResult;          /*!< Kết quả giao dịch do ISR ghi */
static volatile TaskHandle_t xWaiter = NULL; /*!< Task đang chờ giao dịch kết thúc */

/* Private function prototypes -----------------------------------------------*/
static void       prvBusRecover(void);
static void       prvConfig(void);
static I2C_Status prvWaitIdle(void);
static void       prvFinishFromISR(I2C_Status eStatus);

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Gỡ kẹt bus, cấu hình I2C1 và bật ngắt.
  * @param  ulClockHz: tốc độ bus, đơn vị Hz: 100000 hoặc 400000.
  * @retval None
  */
void i2c_init(uint32_t ulClockHz)
{
    NVIC_InitTypeDef nvic;

    ulClock = ulClockHz;
    RCC_APB2PeriphClockCmd(I2C_GPIO_CLOCK, ENABLE);
    RCC_APB1PeriphClockCmd(I2C_PORT_CLOCK, ENABLE);
    /* STM32 có thể vừa reset giữa giao dịch và thiết bị vẫn đang giữ SDA */
    prvBusRecover();
    prvConfig();

    nvic.NVIC_IRQChannelPreemptionPriority = I2C_IRQ_PRIORITY;
    nvic.NVIC_IRQChannelSubPriority        = 0;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    nvic.NVIC_IRQChannel                   = I2C1_EV_IRQn;
    NVIC_Init(&nvic);
    nvic.NVIC_IRQChannel                   = I2C1_ER_IRQn;
    NVIC_Init(&nvic);
}

/**
  * @brief  Gửi 1 giao dịch ghi: START, địa chỉ, dữ liệu, STOP.
  * @note   pucData phải còn tồn tại đến khi hàm trả về.
  * @param  ucAddr7: địa chỉ thiết bị 7 bit
  * @param  pucData: dữ liệu cần gửi
  * @param  usLen: số byte cần gửi.
  * @retval I2C_OK nếu thành công, I2C_ERR_TIMEOUT nếu lỗi.
  *   Khi lỗi, bên gọi dùng i2c_recover() để gỡ kẹt.
  */
I2C_Status i2c_write(uint8_t ucAddr7, const uint8_t *pucData, uint16_t usLen)
{
    if (usLen == 0U || prvWaitIdle() != I2C_OK) {
        return I2C_ERR_TIMEOUT;
    }

    pucTx      = pucData;
    usTxLen    = usLen;
    usTxPos    = 0U;
    ucAddrByte = (uint8_t)(ucAddr7 << 1);
    eResult    = I2C_ERR_TIMEOUT;
    (void)ulTaskNotifyTake(pdTRUE, 0); /* Bỏ notification cũ nếu còn */
    xWaiter    = xTaskGetCurrentTaskHandle();

    I2C_ITConfig(I2C_PORT, I2C_IT_ALL, ENABLE);
    I2C_GenerateSTART(I2C_PORT, ENABLE);

    /* Blocked đến khi ISR báo xong hoặc hết giờ */
    if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(I2C_XFER_TIMEOUT_MS) + 1U) == 0U) {
        /* Hết giờ: tắt ngắt trong vùng găng để ISR không đánh thức nhầm lần sau */
        taskENTER_CRITICAL();
        I2C_ITConfig(I2C_PORT, I2C_IT_ALL, DISABLE);
        xWaiter = NULL;
        taskEXIT_CRITICAL();
        return I2C_ERR_TIMEOUT;
    }
    return eResult;
}

/**
  * @brief  Gỡ kẹt bus và khởi động lại I2C1 sau khi giao dịch bị lỗi.
  * @param  None
  * @retval None
  */
void i2c_recover(void)
{
    I2C_ITConfig(I2C_PORT, I2C_IT_ALL, DISABLE);
    I2C_GenerateSTOP(I2C_PORT, ENABLE);
    I2C_Cmd(I2C_PORT, DISABLE);
    prvBusRecover();
    prvConfig();
}

/* Interrupt handlers --------------------------------------------------------*/
/**
  * @brief  Phục vụ ngắt sự kiện I2C1, gửi địa chỉ và từng byte dữ liệu.
  * @param  None
  * @retval None
  */
void I2C1_EV_IRQHandler(void)
{
    uint16_t usSr1 = I2C_PORT->SR1;

    if ((usSr1 & I2C_SR1_SB) != 0U) {
        /* Đã gửi START (EV5): ghi địa chỉ vào DR để xóa cờ SB */
        I2C_PORT->DR = ucAddrByte;
    } else if ((usSr1 & I2C_SR1_ADDR) != 0U) {
        /* Thiết bị đã nhận địa chỉ (EV6): đọc SR2 để xóa cờ ADDR, gửi byte đầu */
        (void)I2C_PORT->SR2;
        I2C_PORT->DR = pucTx[usTxPos++];
    } else if ((usSr1 & I2C_SR1_TXE) != 0U) {
        /* DR trống (EV8): gửi byte kế tiếp */
        if (usTxPos < usTxLen) {
            I2C_PORT->DR = pucTx[usTxPos++];
        } else if ((usSr1 & I2C_SR1_BTF) != 0U) {
            /* Byte cuối đã ra khỏi dây (EV8_2): tạo STOP và báo xong */
            I2C_PORT->CR1 |= I2C_CR1_STOP;
            prvFinishFromISR(I2C_OK);
        } else {
            /* Hết dữ liệu: tắt ngắt TXE, chỉ còn chờ cờ BTF */
            I2C_PORT->CR2 &= (uint16_t)~I2C_CR2_ITBUFEN;
        }
    }
}

/**
  * @brief  Phục vụ ngắt lỗi I2C1: xóa cờ lỗi, tạo STOP và báo thất bại.
  * @param  None
  * @retval None
  */
void I2C1_ER_IRQHandler(void)
{
    I2C_PORT->SR1 = (uint16_t)~I2C_SR1_ERRORS;
    I2C_PORT->CR1 |= I2C_CR1_STOP;
    prvFinishFromISR(I2C_ERR_TIMEOUT);
}

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Kết thúc giao dịch: tắt ngắt, lưu kết quả và đánh thức task đang chờ.
  * @param  eStatus: kết quả của giao dịch.
  * @retval None
  */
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

/**
  * @brief  Chờ STOP của giao dịch trước hoàn tất và bus rảnh.
  * @param  None
  * @retval I2C_OK nếu bus rảnh, I2C_ERR_TIMEOUT nếu bus bị kẹt.
  */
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

/**
  * @brief  Gỡ kẹt bus bằng cách phát xung SCL thủ công rồi tạo STOP.
  * @note   Thiết bị bị ngắt giữa byte sẽ giữ SDA = 0 cho đến khi nhận đủ xung clock.
  * @param  None
  * @retval None
  */
static void prvBusRecover(void)
{
    GPIO_InitTypeDef gpio;
    uint8_t i;

    /* Tạm chuyển 2 chân sang GPIO open-drain */
    gpio.GPIO_Pin   = I2C_SCL_PIN | I2C_SDA_PIN;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode  = GPIO_Mode_Out_OD;
    GPIO_Init(GPIOB, &gpio);
    GPIO_SetBits(GPIOB, I2C_SCL_PIN | I2C_SDA_PIN);
    delay_us(10);

    /* Phát tối đa 9 xung cho đến khi thiết bị nhả SDA */
    for (i = 0; i < 9U; i++) {
        if (GPIO_ReadInputDataBit(GPIOB, I2C_SDA_PIN) != 0U) {
            break;
        }
        /* 1 xung SCL */
        GPIO_ResetBits(GPIOB, I2C_SCL_PIN);
        delay_us(5);
        GPIO_SetBits(GPIOB, I2C_SCL_PIN);
        delay_us(5);
    }

    /* Tạo STOP: SDA từ 0 lên 1 trong lúc SCL = 1 */
    GPIO_ResetBits(GPIOB, I2C_SCL_PIN);
    delay_us(5);
    GPIO_ResetBits(GPIOB, I2C_SDA_PIN);
    delay_us(5);
    GPIO_SetBits(GPIOB, I2C_SCL_PIN);
    delay_us(5);
    GPIO_SetBits(GPIOB, I2C_SDA_PIN);
    delay_us(5);
}

/**
  * @brief  Giao 2 chân cho I2C1 và khởi tạo lại khối I2C1 từ đầu.
  * @param  None
  * @retval None
  */
static void prvConfig(void)
{
    GPIO_InitTypeDef gpio;
    I2C_InitTypeDef  i2c;

    gpio.GPIO_Pin   = I2C_SCL_PIN | I2C_SDA_PIN;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode  = GPIO_Mode_AF_OD;
    GPIO_Init(GPIOB, &gpio);

    /* Reset khối I2C qua RCC để xóa cờ BUSY bị kẹt */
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
