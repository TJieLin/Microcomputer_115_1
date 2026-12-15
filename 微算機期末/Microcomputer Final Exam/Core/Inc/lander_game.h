/**
 * lander_game.h — 遊戲核心（物理、地形、敵人、降落判定）
 * 完全不依賴 HAL，可在電腦上用 gcc 直接編譯測試 (host_test/)。
 */
#ifndef LANDER_GAME_H
#define LANDER_GAME_H

#include <stdint.h>
#include "lander_config.h"

typedef enum { PH_TITLE = 0, PH_FLYING = 1, PH_LANDED = 2, PH_CRASHED = 3, PH_STATION = 4 } phase_t;

/* 中繼站狀態 */
typedef enum { STN_IDLE = 0, STN_SERVICING = 1, STN_DONE = 2 } stn_state_t;

typedef enum {
    CR_NONE = 0, CR_TERRAIN = 1, CR_SPEED = 2, CR_TILT = 3,
    CR_GEAR = 4, CR_OFFPAD = 5, CR_HULL = 6, CR_OOB = 7, CR_FIRE = 8
} crash_t;

typedef enum { EM_NONE = 0, EM_FIRE = 1 } em_type_t;

typedef enum { GEAR_UP = 0, GEAR_DEPLOYING = 1, GEAR_DOWN = 2, GEAR_RETRACTING = 3 } gear_state_t;

typedef enum { EK_ROCK = 1, EK_DRONE = 2, EK_BULLET = 3, EK_BOOM = 4 } ent_kind_t;

/* flags (狀態封包 flags 欄位) */
#define FL_GEAR_DOWN    (1u << 0)
#define FL_MUZZLE       (1u << 1)
#define FL_ENGINE_OUT   (1u << 2)
#define FL_OFF_ROUTE    (1u << 3)
#define FL_LOW_FUEL     (1u << 4)
#define FL_FACING_LEFT  (1u << 5)
#define FL_APPROACH     (1u << 6)
#define FL_LAND_OK      (1u << 7)

/* sys_flags (由 app 層設定) */
#define SYS_MPU_FAULT   (1u << 0)
#define SYS_CALIBRATING (1u << 1)

typedef struct {
    float   roll_deg;     /* 已套用 SIGN，正值 = 往右 */
    float   pitch_deg;    /* 已套用 SIGN，正值 = 前進 */
    float   throttle;     /* 0..1 */
    uint8_t gear_toggle;  /* 本步的按下邊緣 */
    uint8_t fire;         /* 準位 */
    uint8_t fire_edge;    /* 邊緣（開始 / 重新開始用） */
    uint8_t extinguish;   /* 電腦端按下「噴灑滅火劑」的邊緣 */
} game_input_t;

typedef struct { uint8_t alive, kind, hp; float x, y, x0, y0, r, ph; } ent_t;
typedef struct { uint8_t alive; float x, y, vx, vy, life; } bullet_t;
typedef struct { uint8_t alive; float x, y, age; } boom_t;

typedef struct {
    /* 地圖 */
    int16_t  terrain[TERRAIN_PTS];          /* 0.1 m */
    uint8_t  n_wp;
    uint16_t wp_x[MAX_WAYPOINTS];           /* m   */
    int16_t  wp_y[MAX_WAYPOINTS];           /* 0.1 m */

    /* 狀態 */
    phase_t  phase;
    crash_t  crash;
    float    x, y, vx, vy;                  /* y = 腳底海拔 */
    float    theta, theta_target;           /* 姿態角 (°)，右傾為正 */
    float    throttle, fuel, rcs;
    float    gun_deg;                       /* 砲管仰角（+ = 向上），相對水平線 */
    float    gear_pos;                      /* 0 收起 .. 1 完全放下 */
    int8_t   gear_dir;                      /* +1 放下中 / -1 收起中 / 0 */
    uint8_t  hull;
    int32_t  score;
    uint16_t kills;
    float    time_s, end_t, fire_cd, muzzle_t, off_route_s, wind_v;
    uint8_t  facing_left, off_route, land_ok, wp_idx;
    float    in_roll, in_pitch;             /* 回報用 */
    uint8_t  sys_flags;
    uint16_t frame;

    /* 緊急狀態 */
    uint8_t  em_type;                       /* em_type_t */
    float    em_level;                      /* 火勢 0..1，到 1 = 爆炸 */
    float    em_eta;                        /* 預估爆炸倒數 (s)，<0 = 無 */
    float    spray_t;                       /* >0 = 滅火劑噴灑中 */
    uint8_t  agent;                         /* 剩餘滅火劑 */
    uint8_t  em_next;                       /* 下一個要觸發的事件編號 (0..2) */
    uint8_t  em_trig_en[2];
    uint16_t em_trig_x[2];                  /* 觸發位置 (m) */
    uint8_t  em_landing;                    /* 1 = 這次是緊急迫降成功 */

    /* 中繼站 */
    float    stn_h;                         /* 站台海拔 (m) */
    uint8_t  stn_state;                     /* stn_state_t */
    float    stn_prog;                      /* 卸貨進度 0..1 */
    uint8_t  cargo;                         /* 1 = 物資還在機上 */
    uint8_t  delivered;                     /* 1 = 物資已送達 */
    uint32_t rng;

    ent_t    ents[ENT_MAX];
    bullet_t bullets[BULLET_MAX];
    boom_t   booms[BOOM_MAX];
} game_t;

void  game_init(game_t *g);                 /* 建立地形 / 路線 / 敵人，進入 TITLE */
void  game_reset(game_t *g);                /* 重新開始（保留 sys_flags、frame） */
void  game_step(game_t *g, const game_input_t *in, float dt);
void  game_seed(game_t *g, uint32_t seed);  /* 混入亂數種子（每次開始飛行前，讓起火時機不同） */

float game_ground_h(const game_t *g, float x);
float game_route_y(const game_t *g, float x);
uint8_t game_gear_state(const game_t *g);

#endif /* LANDER_GAME_H */
