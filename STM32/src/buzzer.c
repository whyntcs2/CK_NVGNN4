/**
  ******************************************************************************
  * @file    buzzer.c
  * @brief   Thư viện còi: phát mẫu âm bằng PWM của TIM3_CH1 trên PB4.
  *          Không chặn CPU: buzzer_process() được gọi định kỳ để chuyển sang tiếng kế tiếp.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "buzzer.h"

/* Private variables ---------------------------------------------------------*/
extern volatile uint32_t g_ms_ticks; /*!< Thời gian hệ thống (ms), do task_buzzer.c cập nhật */

/**
  * @brief  Một tiếng trong mẫu âm
  */
typedef struct {
    uint16_t frequency; /*!< Tần số (Hz) */
    uint16_t on_ms;     /*!< Thời gian kêu */
    uint16_t gap_ms;    /*!< Thời gian im trước tiếng kế tiếp, 0: không nghỉ */
} BuzzerBeep;

/* Các mẫu âm: {tần số, thời gian kêu, thời gian nghỉ} */
static const BuzzerBeep granted_pattern[] = {{2400U, 90U, 70U}, {3000U, 120U, 0U}};
static const BuzzerBeep denied_pattern[] = {{700U, 450U, 80U}};
static const BuzzerBeep enrollment_pattern[] = {{2100U, 70U, 0U}};
static const BuzzerBeep warning_pattern[] = {
    {900U, 180U, 100U}, {900U, 180U, 100U}, {900U, 180U, 100U},
    {900U, 180U, 100U}, {900U, 180U, 0U}
};

static const BuzzerBeep *active_pattern; /*!< Mẫu đang phát */
static uint8_t active_pattern_length;    /*!< Số tiếng của mẫu đang phát */
static uint8_t pattern_index;            /*!< Tiếng đang phát */
static uint8_t tone_is_on;               /*!< 1: đang kêu, 0: đang nghỉ */
static uint8_t pattern_is_active;        /*!< 1: còn mẫu chưa phát xong */
static uint32_t phase_deadline;          /*!< Thời điểm kết thúc giai đoạn hiện tại (ms) */

/* Private functions ---------------------------------------------------------*/
/**
  * @brief  Phát xung vuông 50% ở tần số yêu cầu.
  * @param  frequency_hz: tần số âm, đơn vị Hz.
  * @retval None
  */
static void buzzer_tone_start(uint16_t frequency_hz)
{
    RCC_ClocksTypeDef clocks;
    uint32_t timer_clock;
    uint32_t prescaler;
    uint32_t period;

    RCC_GetClocksFreq(&clocks);
    /* Clock của TIM3 bằng 2 lần PCLK1 khi bộ chia APB1 khác 1 */
    timer_clock = clocks.PCLK1_Frequency;
    if ((RCC->CFGR & RCC_CFGR_PPRE1) != 0U) timer_clock *= 2U;
    /* Bộ đếm chạy ở 1 MHz */
    prescaler = (timer_clock / 1000000U) - 1U;
    period = (1000000U / frequency_hz) - 1U;
    if (period > 0xFFFFU) period = 0xFFFFU;

    TIM_Cmd(TIM3, DISABLE);
    TIM_PrescalerConfig(TIM3, (uint16_t)prescaler, TIM_PSCReloadMode_Immediate);
    TIM_SetAutoreload(TIM3, (uint16_t)period);
    TIM_SetCompare1(TIM3, (uint16_t)((period + 1U) / 2U));
    /* Nạp ngay giá trị mới, không chờ hết chu kỳ cũ */
    TIM_GenerateEvent(TIM3, TIM_EventSource_Update);
    TIM_Cmd(TIM3, ENABLE);
}

/**
  * @brief  Tắt tiếng bằng cách đặt độ rộng xung về 0.
  * @param  None
  * @retval None
  */
static void buzzer_tone_stop(void)
{
    TIM_SetCompare1(TIM3, 0U);
}

/**
  * @brief  Bắt đầu phát 1 mẫu âm, thay cho mẫu đang phát.
  * @param  pattern: mẫu âm cần phát
  * @param  length: số tiếng của mẫu.
  * @retval None
  */
static void buzzer_start_pattern(const BuzzerBeep *pattern, uint8_t length)
{
    active_pattern = pattern;
    active_pattern_length = length;
    pattern_index = 0U;
    tone_is_on = 1U;
    pattern_is_active = 1U;
    buzzer_tone_start(active_pattern[0].frequency);
    phase_deadline = g_ms_ticks + active_pattern[0].on_ms;
}

/* Exported functions --------------------------------------------------------*/
/**
  * @brief  Cấu hình PB4 và TIM3 kênh 1 để phát PWM cho còi.
  * @param  None
  * @retval None
  */
void buzzer_init(void)
{
    GPIO_InitTypeDef gpio;
    TIM_TimeBaseInitTypeDef timebase;
    TIM_OCInitTypeDef output_compare;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO | BUZZER_GPIO_CLK, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3, ENABLE);
    /* PB4 mặc định là chân JTAG: tắt JTAG (giữ SWD) rồi chuyển TIM3_CH1 ra PB4 */
    GPIO_PinRemapConfig(GPIO_Remap_SWJ_JTAGDisable, ENABLE);
    GPIO_PinRemapConfig(GPIO_PartialRemap_TIM3, ENABLE);

    /* Cấu hình chân còi: alternate function push-pull */
    gpio.GPIO_Pin = BUZZER_GPIO_PIN;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(BUZZER_GPIO_PORT, &gpio);

    /* Bộ đếm 1 MHz, chu kỳ ban đầu 1 ms */
    timebase.TIM_Prescaler = 71U;
    timebase.TIM_CounterMode = TIM_CounterMode_Up;
    timebase.TIM_Period = 999U;
    timebase.TIM_ClockDivision = TIM_CKD_DIV1;
    timebase.TIM_RepetitionCounter = 0U;
    TIM_TimeBaseInit(TIM3, &timebase);

    /* PWM mode 1, độ rộng xung bằng 0 nên còi im */
    output_compare.TIM_OCMode = TIM_OCMode_PWM1;
    output_compare.TIM_OutputState = TIM_OutputState_Enable;
    output_compare.TIM_Pulse = 0U;
    output_compare.TIM_OCPolarity = TIM_OCPolarity_High;
    TIM_OC1Init(TIM3, &output_compare);
    TIM_OC1PreloadConfig(TIM3, TIM_OCPreload_Enable);
    TIM_ARRPreloadConfig(TIM3, ENABLE);
    TIM_Cmd(TIM3, ENABLE);
}

/**
  * @brief  Dừng mẫu đang phát và tắt còi.
  * @param  None
  * @retval None
  */
void buzzer_idle(void)
{
    pattern_is_active = 0U;
    tone_is_on = 0U;
    active_pattern = 0;
    buzzer_tone_stop();
}

/**
  * @brief  Chuyển sang giai đoạn kế tiếp của mẫu âm khi đến hạn.
  * @note   Phải được gọi khi đến mốc do buzzer_ms_to_next() trả về.
  * @param  None
  * @retval None
  */
void buzzer_process(void)
{
    uint32_t now = g_ms_ticks;
    const BuzzerBeep *beep;

    /* Phép trừ có dấu vẫn đúng khi bộ đếm ms bị tràn */
    if (!pattern_is_active || (int32_t)(now - phase_deadline) < 0) return;
    beep = &active_pattern[pattern_index];

    /* Vừa hết thời gian kêu: tắt tiếng và nghỉ nếu mẫu có khoảng nghỉ */
    if (tone_is_on) {
        buzzer_tone_stop();
        tone_is_on = 0U;
        if (beep->gap_ms != 0U) {
            phase_deadline = now + beep->gap_ms;
            return;
        }
    }

    /* Sang tiếng kế tiếp, hết mẫu thì dừng */
    ++pattern_index;
    if (pattern_index >= active_pattern_length) {
        buzzer_idle();
        return;
    }

    beep = &active_pattern[pattern_index];
    buzzer_tone_start(beep->frequency);
    tone_is_on = 1U;
    phase_deadline = now + beep->on_ms;
}

/**
  * @brief  Tính thời gian đến lần cần gọi buzzer_process() tiếp theo.
  * @param  None
  * @retval Số ms còn lại, BUZZER_NO_DEADLINE nếu còi đang im.
  */
uint32_t buzzer_ms_to_next(void)
{
    int32_t left;

    if (!pattern_is_active) return BUZZER_NO_DEADLINE;
    left = (int32_t)(phase_deadline - g_ms_ticks);
    return (left > 0) ? (uint32_t)left : 0U;
}

/**
  * @brief  Phát âm báo mở cửa / thành công.
  * @param  None
  * @retval None
  */
void buzzer_access_granted(void)
{
    buzzer_start_pattern(granted_pattern, (uint8_t)(sizeof(granted_pattern) / sizeof(granted_pattern[0])));
}

/**
  * @brief  Phát âm báo sai / bị từ chối.
  * @param  None
  * @retval None
  */
void buzzer_access_denied(void)
{
    buzzer_start_pattern(denied_pattern, (uint8_t)(sizeof(denied_pattern) / sizeof(denied_pattern[0])));
}

/**
  * @brief  Phát 1 tiếng ngắn khi bấm phím hoặc chuyển bước đăng ký.
  * @param  None
  * @retval None
  */
void buzzer_enrollment(void)
{
    buzzer_start_pattern(enrollment_pattern, (uint8_t)(sizeof(enrollment_pattern) / sizeof(enrollment_pattern[0])));
}

/**
  * @brief  Phát 5 tiếng cảnh báo khi hệ thống bị khóa.
  * @param  None
  * @retval None
  */
void buzzer_security_warning(void)
{
    buzzer_start_pattern(warning_pattern, (uint8_t)(sizeof(warning_pattern) / sizeof(warning_pattern[0])));
}
