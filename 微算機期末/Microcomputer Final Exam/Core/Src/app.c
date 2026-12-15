/**
 * app.c — 時序與資料流
 *
 *   TIM6 (100 Hz) ──ISR──► tick_flag
 *   main loop:  輸入取樣 → MPU6050 姿態 → game_step(10 ms) → LED → 封包 (LPUART1, IT)
 */
#include "app.h"
#include "main.h"
#include "lander_game.h"
#include "lander_proto.h"
#include "mpu6050.h"
#include "input.h"

extern I2C_HandleTypeDef   hi2c1;
extern ADC_HandleTypeDef   hadc1;
extern UART_HandleTypeDef  hlpuart1;
extern TIM_HandleTypeDef   htim6;

#define LONG_PRESS_TICKS    200      /* TITLE 時按住起落架鍵 2 s → 重新校正中立姿勢 */
#define MPU_RETRY_TICKS     100      /* 感測器故障時每 1 s 嘗試重新初始化 */

static game_t   g;
static mpu6050_t imu;
static input_t  inp;
static uint8_t  txbuf[PROTO_BUF_MAX];

static volatile uint8_t tick_flag;
volatile uint32_t app_tick_overruns;
uint32_t          app_tx_drops;

static uint32_t tick_count;
static uint8_t  map_pending, state_pending;
static uint16_t mpu_retry;
static uint8_t  calib_latched;

/* ---- 電腦 → STM32 指令接收（LPUART1 RX 中斷，環狀緩衝） ---- */
#define RX_RING 64                      /* 必須是 2 的次方 */
static volatile uint8_t rx_ring[RX_RING];
static volatile uint8_t rx_head, rx_tail;
static uint8_t          rx_byte;
static proto_rx_t       rxp;
static uint8_t          cmd_extinguish; /* 收到指令後置 1，下一個遊戲步驟消耗 */

/* ---------------------------------------------------------------- TIM6 → 100 Hz */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance == TIM6) {
        if (tick_flag) app_tick_overruns++;
        tick_flag = 1;
    }
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart == &hlpuart1) {
        uint8_t nh = (uint8_t)((rx_head + 1u) & (RX_RING - 1u));
        if (nh != rx_tail) { rx_ring[rx_head] = rx_byte; rx_head = nh; }
        HAL_UART_Receive_IT(huart, &rx_byte, 1);          /* 再收下一個位元組 */
    }
}

static void poll_rx(void)
{
    /* 發生接收錯誤（如 overrun）後 HAL 會停止接收，這裡自動重新啟動 */
    if (hlpuart1.RxState == HAL_UART_STATE_READY) HAL_UART_Receive_IT(&hlpuart1, &rx_byte, 1);
    while (rx_tail != rx_head) {
        uint8_t b = rx_ring[rx_tail];
        rx_tail = (uint8_t)((rx_tail + 1u) & (RX_RING - 1u));
        proto_cmd_t c;
        if (proto_rx_feed(&rxp, b, &c) && c.cmd == PROTO_CMD_EXTINGUISH) cmd_extinguish = 1;
    }
}

game_t *app_game(void) { return &g; }

/* ---------------------------------------------------------------- LED */
static void update_leds(void)
{
    uint8_t on = 0;
    switch (game_gear_state(&g)) {
    case GEAR_DOWN:       on = 1; break;
    case GEAR_UP:         on = 0; break;
    default:              on = (tick_count / 10) & 1; break;     /* 收放中：5 Hz 閃爍 */
    }
    input_set_gear_led(on);

    /* LD2：緊急狀態（起火）恆亮；否則心跳，MPU 故障時快閃 */
    if (g.phase == PH_FLYING && g.em_type != EM_NONE) {
        HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin, GPIO_PIN_SET);
    } else {
        uint32_t div = (g.sys_flags & SYS_MPU_FAULT) ? 5 : 50;
        if (tick_count % div == 0) HAL_GPIO_TogglePin(LD2_GPIO_Port, LD2_Pin);
    }
}

/* ---------------------------------------------------------------- UART */
static int uart_ready(void) { return hlpuart1.gState == HAL_UART_STATE_READY; }

static void send(size_t n)
{
    if (n == 0) return;
    if (HAL_UART_Transmit_IT(&hlpuart1, txbuf, (uint16_t)n) != HAL_OK) app_tx_drops++;
}

static void send_state_now(void)
{
    if (!uart_ready()) { app_tx_drops++; return; }
    send(proto_pack_state(txbuf, sizeof(txbuf), &g));
}

/* 狀態封包優先（每 TX_DIV 個 tick 一次）；地圖封包利用狀態之間的空檔送出，不會擠掉狀態。
 * 一包 ≈284 B 在 460800 baud 約 6 ms，能在下一個 10 ms tick 前送完。 */
static void tx_scheduler(void)
{
    if (tick_count % MAP_TX_PERIOD_STEPS == 0) map_pending = 1;
    if (tick_count % TX_DIV == 0) {
        if (state_pending) app_tx_drops++;          /* 上一包還沒送出去 → 視為遺失 */
        state_pending = 1;
    }
    if (!uart_ready()) return;
    if (state_pending) { send(proto_pack_state(txbuf, sizeof(txbuf), &g)); state_pending = 0; }
    else if (map_pending) { send(proto_pack_map(txbuf, sizeof(txbuf), &g)); map_pending = 0; }
}

/* ---------------------------------------------------------------- 校正 */
static void do_calibration(void)
{
    g.sys_flags |= SYS_CALIBRATING;
    send_state_now();
    if (mpu6050_calibrate(&imu, 200) != 0) g.sys_flags |= SYS_MPU_FAULT;   /* 約 1 s，請保持靜止 */
    else                                    g.sys_flags &= (uint8_t)~SYS_MPU_FAULT;
    g.sys_flags &= (uint8_t)~SYS_CALIBRATING;
    tick_flag = 0;                       /* 校正期間累積的 tick 全部丟棄 */
}

/* ---------------------------------------------------------------- 對外 */
void app_init(void)
{
    game_init(&g);
    input_init(&inp, &hadc1);
    input_set_gear_led(0);

    if (mpu6050_init(&imu, &hi2c1) != 0) g.sys_flags |= SYS_MPU_FAULT;
    else do_calibration();

    proto_rx_init(&rxp);
    HAL_UART_Receive_IT(&hlpuart1, &rx_byte, 1);

    HAL_TIM_Base_Start_IT(&htim6);
    map_pending = 1;
}

void app_loop(void)
{
    if (!tick_flag) return;
    tick_flag = 0;
    tick_count++;

    /* 1) 輸入 */
    input_poll(&inp);
    poll_rx();
    if (g.phase == PH_TITLE) game_seed(&g, HAL_GetTick() ^ ((uint32_t)inp.adc_raw << 16));   /* 讓每趟起火時機不同 */

    /* 2) 姿態 */
    if (!(g.sys_flags & SYS_MPU_FAULT)) {
        if (mpu6050_update(&imu, SIM_DT) != 0 && !imu.ok) g.sys_flags |= SYS_MPU_FAULT;
    } else if (++mpu_retry >= MPU_RETRY_TICKS) {
        mpu_retry = 0;
        if (mpu6050_init(&imu, &hi2c1) == 0 && mpu6050_calibrate(&imu, 100) == 0) g.sys_flags &= (uint8_t)~SYS_MPU_FAULT;
    }

    /* TITLE 畫面長按起落架鍵：重新校正中立姿勢（需放開開關才會再次武裝） */
    if (inp.gear_hold_ticks == 0) calib_latched = 0;
    if (g.phase == PH_TITLE && !calib_latched && inp.gear_hold_ticks >= LONG_PRESS_TICKS && !(g.sys_flags & SYS_MPU_FAULT)) {
        calib_latched = 1;
        do_calibration();
        return;
    }

    /* 3) 遊戲 */
    game_input_t gi;
    gi.roll_deg    = (g.sys_flags & SYS_MPU_FAULT) ? 0.0f : ATT_ROLL_SIGN  * imu.roll_deg;
    gi.pitch_deg   = (g.sys_flags & SYS_MPU_FAULT) ? 0.0f : ATT_PITCH_SIGN * imu.pitch_deg;
    gi.throttle    = inp.throttle;
    gi.gear_toggle = inp.gear_down_edge && g.phase == PH_FLYING;
    gi.fire        = inp.fire_level;
    gi.fire_edge   = inp.fire_edge;
    gi.extinguish  = cmd_extinguish;
    cmd_extinguish = 0;
    game_step(&g, &gi, SIM_DT);
    g.frame++;

    /* 4) 輸出 */
    update_leds();
    tx_scheduler();
}
