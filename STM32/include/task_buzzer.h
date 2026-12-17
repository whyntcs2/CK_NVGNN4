#ifndef TASK_BUZZER_H
#define TASK_BUZZER_H

#include "FreeRTOS.h"

typedef enum {
    BUZZER_SOUND_STOP = 0,
    BUZZER_SOUND_GRANTED,
    BUZZER_SOUND_DENIED,
    BUZZER_SOUND_BEEP,
    BUZZER_SOUND_WARNING
} Buzzer_Sound;

BaseType_t xTaskBuzzerCreate(UBaseType_t uxPriority);

BaseType_t xTaskBuzzerPlay(Buzzer_Sound eSound, TickType_t xTicksToWait);

#endif