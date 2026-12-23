/**
  ******************************************************************************
  * @file    servo.h
  * @brief   Khai báo driver servo đóng / mở cửa (PA8, TIM1_CH1).
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef SERVO_H
#define SERVO_H

/* Exported constants --------------------------------------------------------*/
/* Độ rộng xung điều khiển, chỉnh theo cơ cấu cửa thực tế */
#define SERVO_CLOSED_PULSE_US   1000U /*!< Vị trí đóng: 1 ms */
#define SERVO_OPEN_PULSE_US     2000U /*!< Vị trí mở: 2 ms */

/* Exported functions --------------------------------------------------------*/
void Servo_Init(void);

void Servo_Open(void);

void Servo_Close(void);

#endif /* SERVO_H */
