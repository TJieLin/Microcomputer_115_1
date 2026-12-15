/**
 * lander_config.h — 所有可調參數集中在這裡（不依賴任何硬體）
 *
 * 單位：長度 m、速度 m/s、加速度 m/s²、角度 度(°)、時間 s
 * 燃料以「百分比」表示 (100 = 滿)。
 */
#ifndef LANDER_CONFIG_H
#define LANDER_CONFIG_H

/* ---------------- 世界 / 地形 ---------------- */
#define WORLD_LEN_M         6400.0f   /* 世界總長 */
#define TERRAIN_STEP_M      40        /* 地形取樣間距 (m) */
#define TERRAIN_PTS         161       /* = WORLD_LEN / STEP + 1 */
#define PAD_CENTER_M        6000.0f   /* 降落台中心 x */
#define PAD_HALF_M          40.0f     /* 降落台半寬 → 5960..6040 m */
#define PAD_HEIGHT_M        100.0f    /* 降落台海拔 */
#define Y_MAX_M             3000.0f   /* 飛太高 = 迷失太空。上限約 3200：封包的離地高度欄位是 i16 (0.1 m) */

/* ---------------- 物理 ---------------- */
#define GRAVITY             1.62f     /* 月球重力 */
#define A_MAIN              4.5f      /* 主引擎 100% 推力加速度 → 懸停油門 ≈ 36% */
#define A_RCS               3.0f      /* 姿態噴流水平加速度（Roll 左右微調） */
#define DRAG_K              0.03f     /* 水平阻尼：朝「風速」收斂 (1/s) */
#define DRAG_K_VERT         0.03f     /* 垂直阻尼 (1/s) */
#define BURN_MAIN           0.55f     /* 主引擎全油門耗油 (%/s) → 懸停約 0.2 %/s */
#define BURN_RCS            0.4f      /* RCS 全推力耗油 (%/s) */

/* ---------------- 姿態 / 輸入整形 ---------------- */
#define ROLL_DEADZONE_DEG   3.0f      /* 板子 Roll 死區 */
#define ROLL_FULL_DEG       40.0f     /* 板子 Roll 達此角度 = 最大傾斜 */
#define MAX_TILT_DEG        45.0f     /* 著陸器最大傾斜角 */
#define THETA_RATE_DEG_S    150.0f    /* 著陸器姿態轉動速率上限 */
#define RCS_ROLL_FULL_DEG   15.0f     /* 姿態噴流（RCS）：Roll 從死區到此角度線性增加到全推力，之後維持（左右微調） */
#define PITCH_DEADZONE_DEG  4.0f      /* 板子 Pitch 死區：砲管角度 */
#define PITCH_FULL_DEG      25.0f     /* Pitch 達此角度 = 砲管轉到上 / 下極限 */
#define GUN_UP_MAX_DEG      60.0f     /* 砲管仰角上限（板子前緣朝上） */
#define GUN_DOWN_MAX_DEG    35.0f     /* 砲管俯角上限（板子前緣朝下） */
#define GUN_RATE_DEG_S      120.0f    /* 砲管轉動速率上限 */

/* ---------------- 起落架 ---------------- */
#define GEAR_TIME_S         3.0f      /* 收放需時，期間 LED 閃爍；要在降落前提早放下 */

/* ---------------- 武器 ---------------- */
#define FIRE_COOLDOWN_S     0.22f
#define BULLET_SPEED        150.0f    /* 相對地面，再加上著陸器 vx */
#define BULLET_LIFE_S       1.2f
#define MUZZLE_FLASH_S      0.08f

/* ---------------- 降落判定 ---------------- */
#define LAND_VY_MAX         3.0f      /* 下降率上限 (m/s) */
#define LAND_VX_MAX         2.5f      /* 水平速度上限 (m/s) */
#define LAND_TILT_MAX_DEG   10.0f     /* 傾角上限 */
#define LANDER_HALF_W_M     4.0f      /* 起落架半寬（需整個落在降落台上） */
#define LANDER_BODY_H_M     3.0f      /* 碰撞圓心離腳底高度 */
#define LANDER_HIT_R_M      5.0f      /* 本體碰撞半徑 */
#define HULL_MAX            3

/* ---------------- 路線 / 敵人 ---------------- */
#define MAX_WAYPOINTS       10
#define ROUTE_ENABLED       0         /* 0 = 取消航線（不偏航判定、不扣分）；1 = 偏離 ±ROUTE_CORRIDOR_M 警告並扣分 */
#define ROUTE_CORRIDOR_M    150.0f    /* 航線容許偏差 */
#define ENT_MAX             32
#define OBST_MIN            15        /* 每趟隨機障礙數量（岩石 + 無人機）：OBST_MIN..OBST_MAX */
#define OBST_MAX            22
#define OBST_X_MIN          600.0f    /* 障礙分布範圍（沿 x）：離起點與降落台都留一段距離 */
#define OBST_X_MAX          5600.0f
#define OBST_DRONE_PROB     0.45f

/* ---------------- 中繼站（途中補給點） ---------------- */
#define STATION_ENABLED     1
#define STN_X_M             3000.0f   /* 中繼站中心 x */
#define STN_HALF_M          40.0f     /* 站台半寬（同降落台）；降落判定同樣要整個起落架落在台內 */
#define STN_BLEND_M         220.0f    /* 站台兩側逐漸壓平的距離 */
#define START_FUEL_PCT      70.0f     /* 起始燃料（不補給可能飛不到終點） */
#define REFUEL_RATE         10.0f     /* 補給速度 (%/s) */
#define CARGO_TIME_S        4.0f      /* 卸下物資所需時間 */
#define CARGO_SCORE         500       /* 物資送達獎勵 */
#define STN_DEPART_VY       2.0f      /* 離站時的初始上升速度 (m/s) */
#define BULLET_MAX          8
#define BOOM_MAX            6
#define BOOM_LIFE_S         0.6f

/* ---------------- 緊急狀態：引擎起火 ---------------- */
#define EMERGENCY_ENABLED   1         /* 0 = 關閉所有緊急狀態 */
#define FIRE_START_LEVEL    0.10f     /* 剛起火時的火勢 (0..1) */
#define FIRE_GROWTH_BASE    0.025f    /* 火勢成長 (/s)：懸停油門約 25 秒爆炸 */
#define FIRE_GROWTH_THR     0.030f    /* 油門 100% 時額外成長 (/s)；減油門可減緩火勢（全油門約 16 秒） */
#define FIRE_THRUST_LOSS    0.30f     /* 火勢 100% 時推力損失比例 */
#define AGENT_CHARGES       3         /* 滅火劑總劑數（整趟飛行共用） */
#define AGENT_SPRAY_S       2.0f      /* 每劑噴灑時間 */
#define AGENT_RATE          0.40f     /* 噴灑期間每秒削減的火勢 */
#define EMERG_SLOPE_MAX_DEG 12.0f     /* 緊急迫降：落點地面坡度上限 */
#define EM_RUN_PROB         0.60f     /* 每趟飛行出現緊急狀態的機率（0=永不，1=必定） */
#define EM1_MIN_X           1200.0f   /* 第 1 次起火發生位置：MIN + 隨機 * SPAN */
#define EM1_SPAN_X          2000.0f
#define EM2_MIN_X           3600.0f   /* 第 2 次起火（機率 EM2_PROB） */
#define EM2_SPAN_X          1400.0f
#define EM2_PROB            0.5f

/* ---------------- 時序 ---------------- */
#define SIM_HZ              100       /* 物理步進頻率 (TIM6) */
#define SIM_DT              (1.0f / SIM_HZ)
#define TX_DIV              3         /* 每 3 步送一包狀態 → ≈33 Hz */
#define MAP_TX_PERIOD_STEPS 100       /* 每 1 s 重送地圖 */

/* ---------------- 通訊 ---------------- */
#define LINK_BAUD           460800
#define VIEW_RANGE_M        700.0f    /* 只傳送著陸器左右 700 m 內的實體 */
#define PKT_ENT_MAX         24

/* ---------------- 硬體極性 (依你的 MPU6050 擺放方向調整) ---------------- */
#define ATT_ROLL_SIGN       (+1)      /* 往右傾 → θ>0 → 往右加速 */
#define ATT_PITCH_SIGN      (+1)      /* 板子前緣朝下 → 前進(+x) */

#endif /* LANDER_CONFIG_H */
