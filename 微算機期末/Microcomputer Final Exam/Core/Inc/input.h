/**
 * input.h — 可變電阻 (ADC) + 兩個微動開關（消抖）+ 起落架 LED
 *
 * CubeMX 請把腳位命名（User Label），main.h 會自動產生對應巨集：
 *   PA10 → GEAR_SW   (GPIO_Input,  Pull-up)   微動開關 1：起落架
 *   PB5  → FIRE_SW   (GPIO_Input,  Pull-up)   微動開關 2：開火
 *   PA8  → GEAR_LED  (GPIO_Output)            紅色 LED（串 220 Ω）
 *   PA0  → ADC1_IN1                           可變電阻：引擎推力
 */
#ifndef INPUT_H
#define INPUT_H

#include <stdint.h>
#include "main.h"

#ifndef GEAR_SW_Pin
#define GEAR_SW_GPIO_Port  GPIOA
#define GEAR_SW_Pin        GPIO_PIN_10
#endif
#ifndef FIRE_SW_Pin
#define FIRE_SW_GPIO_Port  GPIOB
#define FIRE_SW_Pin        GPIO_PIN_5
#endif
#ifndef GEAR_LED_Pin
#define GEAR_LED_GPIO_Port GPIOA
#define GEAR_LED_Pin       GPIO_PIN_8
#endif

#define DEBOUNCE_TICKS     3           /* 連續 3 次(30 ms) 相同才算穩定 */

typedef struct {
    ADC_HandleTypeDef *hadc;
    float    throttle;                 /* 0..1，已濾波並正規化 */
    float    adc_filt;                 /* 濾波後的 ADC 計數（內部） */
    uint16_t adc_raw;
    uint8_t  gear_down_edge;           /* 本 tick 起落架開關被按下 */
    uint8_t  fire_level;               /* 開火鍵目前被按住 */
    uint8_t  fire_edge;                /* 本 tick 開火鍵被按下 */
    uint16_t gear_hold_ticks;          /* 起落架鍵連續按住的 tick 數（用於長按校正） */
    /* 內部 */
    uint8_t  st[2], cnt[2], raw_prev[2];
    uint8_t  adc_seeded;
} input_t;

void input_init(input_t *in, ADC_HandleTypeDef *hadc);
void input_poll(input_t *in);          /* 每 10 ms 呼叫一次 */
void input_set_gear_led(uint8_t on);

#endif /* INPUT_H */
