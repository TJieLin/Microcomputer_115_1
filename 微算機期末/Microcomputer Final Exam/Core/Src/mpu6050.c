#include "mpu6050.h"
#include <math.h>

#define MPU_ADDR        (0x68u << 1)
#define REG_SMPLRT_DIV  0x19
#define REG_CONFIG      0x1A
#define REG_GYRO_CFG    0x1B
#define REG_ACCEL_CFG   0x1C
#define REG_ACCEL_XOUT  0x3B
#define REG_PWR_MGMT_1  0x6B
#define REG_WHO_AM_I    0x75

#define I2C_TMO_MS      5
#define ACCEL_LSB_PER_G 16384.0f      /* ±2 g  */
#define GYRO_LSB_PER_DPS 131.0f       /* ±250 °/s */
#define RAD2DEG         57.29577951f
#define CF_ALPHA        0.98f         /* 互補濾波：陀螺儀佔比 */

static int wr(mpu6050_t *m, uint8_t reg, uint8_t val)
{
    return HAL_I2C_Mem_Write(m->hi2c, MPU_ADDR, reg, I2C_MEMADD_SIZE_8BIT, &val, 1, I2C_TMO_MS) == HAL_OK ? 0 : -1;
}

static int rd(mpu6050_t *m, uint8_t reg, uint8_t *buf, uint16_t n)
{
    return HAL_I2C_Mem_Read(m->hi2c, MPU_ADDR, reg, I2C_MEMADD_SIZE_8BIT, buf, n, I2C_TMO_MS) == HAL_OK ? 0 : -1;
}

int mpu6050_init(mpu6050_t *m, I2C_HandleTypeDef *hi2c)
{
    m->hi2c = hi2c;
    m->roll_deg = m->pitch_deg = m->roll_zero = m->pitch_zero = 0.0f;
    m->roll_raw = m->pitch_raw = 0.0f;
    m->gyro_bias[0] = m->gyro_bias[1] = m->gyro_bias[2] = 0.0f;
    m->ok = 0; m->err_cnt = 0; m->seeded = 0;

    uint8_t id = 0;
    if (rd(m, REG_WHO_AM_I, &id, 1) != 0) return -1;
    if (id != 0x68 && id != 0x70 && id != 0x71 && id != 0x72) return -2;   /* 部分相容晶片回報不同 ID */

    if (wr(m, REG_PWR_MGMT_1, 0x80) != 0) return -3;      /* device reset */
    HAL_Delay(100);
    if (wr(m, REG_PWR_MGMT_1, 0x01) != 0) return -3;      /* 喚醒，時脈 = 陀螺儀 X PLL */
    HAL_Delay(10);
    if (wr(m, REG_CONFIG,     0x03) != 0) return -4;      /* DLPF ≈ 42 Hz，輸出 1 kHz */
    if (wr(m, REG_SMPLRT_DIV, 0x04) != 0) return -4;      /* 1 kHz / 5 = 200 Hz */
    if (wr(m, REG_GYRO_CFG,   0x00) != 0) return -4;      /* ±250 °/s */
    if (wr(m, REG_ACCEL_CFG,  0x00) != 0) return -4;      /* ±2 g */
    m->ok = 1;
    return 0;
}

/* 讀一組原始資料並換算成物理量；回傳 0 成功 */
static int read_sample(mpu6050_t *m, float a[3], float w[3])
{
    uint8_t b[14];
    if (rd(m, REG_ACCEL_XOUT, b, sizeof(b)) != 0) return -1;
    int16_t raw[7];
    for (int i = 0; i < 7; i++) raw[i] = (int16_t)((b[2 * i] << 8) | b[2 * i + 1]);
    a[0] = raw[0] / ACCEL_LSB_PER_G; a[1] = raw[1] / ACCEL_LSB_PER_G; a[2] = raw[2] / ACCEL_LSB_PER_G;
    /* raw[3] = 溫度，略過 */
    w[0] = raw[4] / GYRO_LSB_PER_DPS; w[1] = raw[5] / GYRO_LSB_PER_DPS; w[2] = raw[6] / GYRO_LSB_PER_DPS;
    return 0;
}

static void accel_angles(const float a[3], float *roll, float *pitch)
{
    *roll  = atan2f(a[1], a[2]) * RAD2DEG;
    *pitch = atan2f(-a[0], sqrtf(a[1] * a[1] + a[2] * a[2])) * RAD2DEG;
}

int mpu6050_calibrate(mpu6050_t *m, uint16_t samples)
{
    float sw[3] = {0, 0, 0}, sr = 0, sp = 0;
    uint16_t got = 0;
    for (uint16_t i = 0; i < samples; i++) {
        float a[3], w[3], r, p;
        if (read_sample(m, a, w) == 0) {
            accel_angles(a, &r, &p);
            sw[0] += w[0]; sw[1] += w[1]; sw[2] += w[2]; sr += r; sp += p; got++;
        }
        HAL_Delay(5);
    }
    if (got < samples / 2) return -1;
    for (int i = 0; i < 3; i++) m->gyro_bias[i] = sw[i] / got;
    m->roll_zero  = sr / got;
    m->pitch_zero = sp / got;
    m->roll_raw   = m->roll_zero;
    m->pitch_raw  = m->pitch_zero;
    m->roll_deg = m->pitch_deg = 0.0f;
    m->seeded = 1;
    return 0;
}

int mpu6050_update(mpu6050_t *m, float dt)
{
    float a[3], w[3];
    if (read_sample(m, a, w) != 0) {
        if (++m->err_cnt >= 5) m->ok = 0;
        return -1;
    }
    m->err_cnt = 0;
    m->ok = 1;

    float gx = w[0] - m->gyro_bias[0];
    float gy = w[1] - m->gyro_bias[1];

    float ar, ap;
    accel_angles(a, &ar, &ap);

    if (!m->seeded) { m->roll_raw = ar; m->pitch_raw = ap; m->seeded = 1; }
    else {
        float mag = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        float k = (mag > 0.7f && mag < 1.3f) ? (1.0f - CF_ALPHA) : 0.0f;   /* 加速度過大時只信陀螺儀 */
        m->roll_raw  = (1.0f - k) * (m->roll_raw  + gx * dt) + k * ar;
        m->pitch_raw = (1.0f - k) * (m->pitch_raw + gy * dt) + k * ap;
    }
    m->roll_deg  = m->roll_raw  - m->roll_zero;
    m->pitch_deg = m->pitch_raw - m->pitch_zero;
    return 0;
}
