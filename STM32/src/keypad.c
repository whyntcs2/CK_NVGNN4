/**
  ******************************************************************************
  * @file    keypad.c
  * @brief   Driver bàn phím ma trận 4x4: kéo từng hàng xuống 0 rồi đọc các cột.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "keypad.h"
#include "delay.h"

#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"

/* Private define ------------------------------------------------------------*/
#define KEYPAD_ROW_COUNT         4U
#define KEYPAD_COLUMN_COUNT      4U
#define KEYPAD_ROWS              (GPIO_Pin_0 | GPIO_Pin_1 | GPIO_Pin_2 | GPIO_Pin_3) /*!< Hàng: ngõ ra open-drain */
#define KEYPAD_COLS              (GPIO_Pin_4 | GPIO_Pin_5 | GPIO_Pin_6 | GPIO_Pin_7) /*!< Cột: ngõ vào kéo lên */

/* Private variables ---------------------------------------------------------*/
static const uint16_t row_pins[KEYPAD_ROW_COUNT] = {
    GPIO_Pin_0, GPIO_Pin_1, GPIO_Pin_2, GPIO_Pin_3
};

static const uint16_t col_pins[KEYPAD_COLUMN_COUNT] = {
    GPIO_Pin_4, GPIO_Pin_5, GPIO_Pin_6, GPIO_Pin_7
};

/* Ký tự của phím tại [hàng][cột] theo cách nối dây thực tế */
static const char key_map[KEYPAD_ROW_COUNT][KEYPAD_COLUMN_COUNT] = {
    {'1', '4', '7', '*'},
    {'2', '5', '8', '0'},
    {'3', '6', '9', '#'},
    {'A', 'B', 'C', 'D'}
};

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Cấu hình chân hàng và chân cột của bàn phím.
  * @param  None
  * @retval None
  */
void Keypad_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

    /* Nhả tất cả các hàng trước khi chuyển sang ngõ ra */
    GPIO_SetBits(GPIOA, KEYPAD_ROWS);

    GPIO_StructInit(&gpio);
    /* Open-drain để không chập nguồn khi bấm 2 phím cùng cột */
    gpio.GPIO_Pin = KEYPAD_ROWS;
    gpio.GPIO_Mode = GPIO_Mode_Out_OD;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin = KEYPAD_COLS;
    gpio.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(GPIOA, &gpio);
}

/**
  * @brief  Quét bàn phím 1 lần, chưa chống dội.
  * @param  None
  * @retval Ký tự của phím đang bấm, 0 nếu không bấm phím nào,
  *   KEYPAD_MULTIPLE_KEYS nếu bấm nhiều phím.
  */
char Keypad_Scan(void)
{
    char key = 0;
    unsigned int count = 0;

    GPIO_SetBits(GPIOA, KEYPAD_ROWS);

    for (unsigned int row = 0; row < KEYPAD_ROW_COUNT; ++row)
    {
        GPIO_ResetBits(GPIOA, row_pins[row]);

        delay_us(10U); /* Chờ điện áp trên các cột ổn định */

        for (unsigned int col = 0; col < KEYPAD_COLUMN_COUNT; ++col)
        {
            /* Cột ở mức 0 nghĩa là phím tại hàng này đang được bấm */
            if (GPIO_ReadInputDataBit(GPIOA, col_pins[col]) == Bit_RESET)
            {
                key = key_map[row][col];
                ++count;
            }
        }

        GPIO_SetBits(GPIOA, row_pins[row]);
    }

    if (count > 1U)
    {
        return KEYPAD_MULTIPLE_KEYS;
    }

    return key;
}
