/**
 * app.h — 應用層：把 MPU6050 / ADC / 按鍵 → 遊戲核心 → LPUART1 封包 / LED 串起來
 *
 * 於 main.c 的 USER CODE 區塊加入：
 *   Includes:   #include "app.h"
 *   USER CODE 2: app_init();
 *   USER CODE 3 (while(1) 內): app_loop();
 */
#ifndef APP_H
#define APP_H

#include <stdint.h>
#include "lander_game.h"

void app_init(void);
void app_loop(void);

/* 取得遊戲狀態（偵錯器 / 測試用） */
game_t *app_game(void);

/* 診斷計數（可在偵錯器中觀察） */
extern volatile uint32_t app_tick_overruns;   /* 主迴圈來不及處理 10 ms 週期的次數 */
extern uint32_t          app_tx_drops;        /* UART 忙碌而放棄的封包數 */

#endif /* APP_H */
