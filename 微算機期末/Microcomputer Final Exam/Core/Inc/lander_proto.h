/**
 * lander_proto.h — STM32 → 電腦 單向封包協定（電腦端只負責顯示）
 *
 * 位元組序：little-endian。 傳輸：LPUART1 (ST-LINK 虛擬序列埠) 460800 8N1
 *
 * 框架：
 *   0xAA 0x55 | type(u8) | len(u16) | payload[len] | crc8
 *   （兩個方向格式相同：STM32→電腦 STATE/MAP；電腦→STM32 CMD）
 *   crc8 = CRC-8 (poly 0x07, init 0x00)，計算範圍 = type, len, payload
 *
 * ─────────────── type 0x01  STATE（≈33 Hz） ───────────────
 *  off  type  欄位
 *   0   u16   frame        封包計數
 *   2   u8    phase        0 TITLE / 1 FLYING / 2 LANDED / 3 CRASHED
 *   3   u8    crash        0 無 /1 撞地 /2 速度過快 /3 傾角過大 /4 未放起落架
 *                          /5 未降在台上 /6 機體損毀 /7 出界 /8 引擎起火爆炸
 *   4   u8    flags        bit0 起落架已放下  bit1 砲口閃光  bit2 引擎熄火(無燃料)
 *                          bit3 偏離航線     bit4 燃料不足(<20%) bit5 面向左
 *                          bit6 進場區(距降落台<700 m)  bit7 目前降落條件全部滿足
 *   5   u8    sys_flags    bit0 MPU6050 故障  bit1 校正中
 *   6   u8    gear_pos     0..255 = 收起..放下
 *   7   u8    throttle     0..255 = 0..100 %
 *   8   u8    fuel         0..255 = 0..100 %
 *   9   u8    hull         剩餘機體耐久 (0..3)
 *  10   i32   x            0.1 m
 *  14   i32   y            0.1 m（腳底海拔）
 *  18   i16   vx           0.01 m/s
 *  20   i16   vy           0.01 m/s（向上為正；下降率 = -vy）
 *  22   i16   agl          0.1 m（離地高度）
 *  24   i16   theta        0.01°（著陸器姿態，右傾為正）
 *  26   i16   roll         0.01°（MPU6050 量到的 Roll）
 *  28   i16   pitch        0.01°（MPU6050 量到的 Pitch）
 *  30   i8    wind         0.2 m/s（風速，+ = 吹向右）
 *  31   i8    rcs          -100..100 %（姿態噴流：+ 前進 / - 後退）
 *  32   u16   score
 *  34   u16   time         0.1 s
 *  36   u8    wp_idx       下一個航點編號
 *  37   u8    em_type      緊急狀態：0 無 / 1 引擎起火
 *  38   u8    em_level     火勢 0..255 = 0..100 %（到 100 % 爆炸）
 *  39   u8    agent        剩餘滅火劑劑數
 *  40   u8    em_flags     bit0 緊急迫降生效中(起火期間)  bit1 滅火劑噴灑中
 *                          bit2 本次降落為「緊急迫降成功」
 *  41   u8    em_eta       預估爆炸倒數（秒，0..254）；255 = 不適用
 *  42   i8    gun_deg      砲管仰角（度，+ = 向上）
 *  43   u8    stn_state    中繼站：0 未造訪 / 1 補給中 / 2 補給完成可起飛
 *  44   u8    stn_prog     卸貨進度 0..255
 *  45   u8    cargo_flags  bit0 物資在機上  bit1 物資已送達
 *  46   u8    reserved
 *  47   u8    n_ent
 *  48   ent[n_ent]  每筆 10 bytes：
 *
 *  （舊版封包 payload 為 38 + 10n 位元組，無 em_* 欄位、n_ent 在 37；電腦端可由長度分辨）
 *         u8 kind (1 岩石 /2 無人機 /3 子彈 /4 爆炸)
 *         u8 aux  (岩石/無人機=剩餘HP；爆炸=存活時間 0.02 s 為單位；子彈=飛行方向角 (deg+180)*255/360，0 = 向左、約 128 = 向右（x 軸正向）)
 *         i32 x (0.1 m)   i32 y (0.1 m)
 *
 * ─────────────── type 0x10  CMD（電腦 → STM32） ───────────────
 *   0   u8    cmd          1 = 噴灑滅火劑
 *   1   u8    seq          流水號（保留，目前不做去重）
 *
 * ─────────────── type 0x02  MAP（每 1 s 一次） ───────────────
 *   0   u8    map_id
 *   1   u8    n_pts
 *   2   u16   step_m       地形間距
 *   4   u16   pad_x0_m
 *   6   u16   pad_x1_m
 *   8   u16   world_len_m
 *  10   u16   corridor_m   航線容許偏差
 *  12   u8    n_wp
 *  13   u8    lim_vy       下降率上限 (0.1 m/s)
 *  14   u8    lim_vx       水平速度上限 (0.1 m/s)
 *  15   u8    lim_tilt     傾角上限 (°)
 *  16   u8    hull_max
 *  17   u8    reserved
 *  18   i16   heights[n_pts]   0.1 m
 *  ..   { u16 x_m ; i16 y (0.1 m) } × n_wp
 *  ..   u16   station_x_m  中繼站中心 x（0 = 沒有；舊版地圖無此欄位，以長度判斷）；站台半寬同降落台
 */
#ifndef LANDER_PROTO_H
#define LANDER_PROTO_H

#include <stddef.h>
#include <stdint.h>
#include "lander_game.h"

#define PROTO_SYNC0       0xAA
#define PROTO_SYNC1       0x55
#define PROTO_T_STATE     0x01
#define PROTO_T_MAP       0x02
#define PROTO_T_CMD       0x10
#define PROTO_CMD_EXTINGUISH 1
#define PROTO_HDR_LEN     5                /* sync*2 + type + len*2 */
#define PROTO_STATE_FIXED 48
#define PROTO_ENT_LEN     10
#define PROTO_MAP_FIXED   18

#define PROTO_STATE_MAX   (PROTO_HDR_LEN + PROTO_STATE_FIXED + PKT_ENT_MAX * PROTO_ENT_LEN + 1)
#define PROTO_MAP_MAX     (PROTO_HDR_LEN + PROTO_MAP_FIXED + TERRAIN_PTS * 2 + MAX_WAYPOINTS * 4 + 2 + 1)
#define PROTO_BUF_MAX     ((PROTO_STATE_MAX > PROTO_MAP_MAX) ? PROTO_STATE_MAX : PROTO_MAP_MAX)

uint8_t proto_crc8(const uint8_t *p, size_t n);

/* ---- 電腦 → STM32 指令的串流解析器（逐位元組餵入，ISR 外呼叫） ---- */
typedef struct { uint8_t cmd, seq; } proto_cmd_t;
typedef struct { uint8_t st; uint16_t len, n; uint8_t buf[3 + 8]; } proto_rx_t;
void proto_rx_init(proto_rx_t *r);
int  proto_rx_feed(proto_rx_t *r, uint8_t byte, proto_cmd_t *out);   /* 1 = 收到一個有效 CMD */

/* 回傳整包長度（含 sync 與 crc）；cap 不足回傳 0 */
size_t proto_pack_state(uint8_t *buf, size_t cap, const game_t *g);
size_t proto_pack_map(uint8_t *buf, size_t cap, const game_t *g);

#endif /* LANDER_PROTO_H */
