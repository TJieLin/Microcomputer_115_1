/**
 * mpu6050.h — MPU6050 驅動 + 互補濾波 (Roll / Pitch)
 * I2C1 (PB8=SCL, PB9=SDA)，AD0 接 GND → 位址 0x68
 */
#ifndef MPU6050_H
#define MPU6050_H

#include <stdint.h>
#include "main.h"           /* 由 CubeMX 產生，含 HAL */

typedef struct {
    I2C_HandleTypeDef *hi2c;
    float  roll_deg;        /* 已扣除中立位置 */
    float  pitch_deg;
    float  roll_zero, pitch_zero;      /* 中立位置（校正時量得） */
    float  gyro_bias[3];               /* °/s */
    float  roll_raw, pitch_raw;        /* 濾波後、未扣中立位置 */
    uint8_t ok;                        /* 1 = 感測器正常 */
    uint8_t err_cnt;                   /* 連續 I2C 失敗次數 */
    uint8_t seeded;                    /* 濾波器是否已用加速度計初始化 */
} mpu6050_t;

/* 回傳 0 = 成功；非 0 = 找不到感測器 / I2C 錯誤 */
int  mpu6050_init(mpu6050_t *m, I2C_HandleTypeDef *hi2c);

/* 靜止校正：平均陀螺儀零偏，並把「目前姿勢」設為中立位置。約 samples * 5 ms。 */
int  mpu6050_calibrate(mpu6050_t *m, uint16_t samples);

/* 讀取一次並更新姿態。回傳 0 = 成功。連續失敗 5 次會把 ok 設為 0。 */
int  mpu6050_update(mpu6050_t *m, float dt);

#endif /* MPU6050_H */
