/**
  ******************************************************************************
  * @file    task_buzzer.h
  * @brief   Khai báo task còi. Task khác yêu cầu phát âm qua hàng đợi.
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef TASK_BUZZER_H
#define TASK_BUZZER_H

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"

/* Exported types ------------------------------------------------------------*/
/**
  * @brief  Các âm báo
  */
typedef enum {
    BUZZER_SOUND_STOP = 0, /*!< Tắt còi */
    BUZZER_SOUND_GRANTED,  /*!< 2 tiếng cao: thành công / mở cửa */
    BUZZER_SOUND_DENIED,   /*!< 1 tiếng trầm dài: sai / bị từ chối */
    BUZZER_SOUND_BEEP,     /*!< 1 tiếng ngắn: xác nhận bấm phím */
    BUZZER_SOUND_WARNING   /*!< 5 tiếng liên tiếp: cảnh báo bị khóa */
} Buzzer_Sound;

/* Exported functions --------------------------------------------------------*/
BaseType_t xTaskBuzzerCreate(UBaseType_t uxPriority);

BaseType_t xTaskBuzzerPlay(Buzzer_Sound eSound, TickType_t xTicksToWait);

#endif /* TASK_BUZZER_H */
