/**
  ******************************************************************************
  * @file    keypad.h
  * @brief   Khai báo driver bàn phím ma trận 4x4 (hàng PA0..PA3, cột PA4..PA7).
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef KEYPAD_H
#define KEYPAD_H

/* Exported constants --------------------------------------------------------*/
#define KEYPAD_MULTIPLE_KEYS   ((char)0x7f) /*!< Đang bấm nhiều hơn 1 phím */

/* Exported functions --------------------------------------------------------*/
void Keypad_Init(void);

char Keypad_Scan(void);

#endif /* KEYPAD_H */
