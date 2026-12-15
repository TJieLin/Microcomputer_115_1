#include "input.h"

#define ADC_LO      80.0f           /* 低於此視為 0%（避開電位器端點雜訊） */
#define ADC_HI      4015.0f         /* 高於此視為 100% */
#define ADC_IIR     0.25f           /* 一階低通係數（每 10 ms） */

void input_init(input_t *in, ADC_HandleTypeDef *hadc)
{
    in->hadc = hadc;
    in->throttle = 0.0f; in->adc_filt = 0.0f; in->adc_raw = 0; in->adc_seeded = 0;
    in->gear_down_edge = in->fire_level = in->fire_edge = 0;
    in->gear_hold_ticks = 0;
    for (int i = 0; i < 2; i++) { in->st[i] = 0; in->cnt[i] = 0; in->raw_prev[i] = 0; }
    HAL_ADCEx_Calibration_Start(hadc, ADC_SINGLE_ENDED);
}

/* 開關為「按下 = 接地 = 0」，轉成 1 = 按下 */
static uint8_t read_sw(int idx)
{
    GPIO_PinState s = (idx == 0) ? HAL_GPIO_ReadPin(GEAR_SW_GPIO_Port, GEAR_SW_Pin)
                                 : HAL_GPIO_ReadPin(FIRE_SW_GPIO_Port, FIRE_SW_Pin);
    return (s == GPIO_PIN_RESET) ? 1 : 0;
}

/* 回傳：-1 無變化；0/1 = 穩定狀態改變後的新狀態 */
static int debounce(input_t *in, int idx)
{
    uint8_t r = read_sw(idx);
    if (r == in->raw_prev[idx]) { if (in->cnt[idx] < 255) in->cnt[idx]++; }
    else                        { in->cnt[idx] = 1; in->raw_prev[idx] = r; }
    if (in->cnt[idx] >= DEBOUNCE_TICKS && in->st[idx] != r) { in->st[idx] = r; return r; }
    return -1;
}

void input_poll(input_t *in)
{
    /* ---- 開關 ---- */
    in->gear_down_edge = 0;
    in->fire_edge = 0;
    int e0 = debounce(in, 0);
    int e1 = debounce(in, 1);
    if (e0 == 1) in->gear_down_edge = 1;
    if (e1 == 1) in->fire_edge = 1;
    in->fire_level = in->st[1];
    in->gear_hold_ticks = in->st[0] ? (uint16_t)(in->gear_hold_ticks + 1 > 60000 ? 60000 : in->gear_hold_ticks + 1) : 0;

    /* ---- ADC：可變電阻 → 推力 ---- */
    HAL_ADC_Start(in->hadc);
    if (HAL_ADC_PollForConversion(in->hadc, 2) == HAL_OK) {
        in->adc_raw = (uint16_t)HAL_ADC_GetValue(in->hadc);
        float v = (float)in->adc_raw;
        if (!in->adc_seeded) { in->adc_filt = v; in->adc_seeded = 1; }
        else                 { in->adc_filt += ADC_IIR * (v - in->adc_filt); }
        float t = (in->adc_filt - ADC_LO) / (ADC_HI - ADC_LO);
        in->throttle = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    }
    HAL_ADC_Stop(in->hadc);
}

void input_set_gear_led(uint8_t on)
{
    HAL_GPIO_WritePin(GEAR_LED_GPIO_Port, GEAR_LED_Pin, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}
