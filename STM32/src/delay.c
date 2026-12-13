#include "delay.h"
#include "timer.h"

/* Chi dung cho tre cap micro giay (go ket bus I2C). Tre cap ms trong task: dung vTaskDelay. */
void delay_us(uint16_t us)
{
    uint16_t start = timer_now_us();
    while ((uint16_t)(timer_now_us() - start) < us) {}
}
