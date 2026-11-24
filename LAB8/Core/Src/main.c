/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  *                   MPU6050 驅動（I2C 中斷版）已合併在此檔，不需要 mpu6050.c/.h
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <math.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
typedef enum { TILT_CENTER, TILT_LEFT, TILT_RIGHT } tilt_t;

typedef enum {
  ST_IDLE_OFF,
  ST_WAKE, ST_WAIT_WAKE,
  ST_WHOAMI, ST_WAIT_WHOAMI,
  ST_READY, ST_WAIT_ACCEL,
  ST_ERROR
} mpu_state_t;
/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* --- 應用層 --- */
#define TILT_ENTER_DEG    3.0f   /* 超過 ±3° 才亮左或右 */
#define TILT_EXIT_DEG     2.0f   /* 回到 ±2° 內才回到「中間」狀態 */
#define CENTER_OFF_DEG    1.5f   /* 角度在 ±1.5° 內，中間 LED 不亮 */
#define BLINK_MS          250    /* 錯誤時閃爍的半週期 */

/* --- MPU6050 驅動 --- */
#define MPU6050_ROLL_SIGN (+1.0f)      /* 左右亮反了就改成 (-1.0f) */
#define MPU_ADDR          (0x68 << 1)  /* MPU6050 的 I2C 位址，HAL 要左移一位 */
#define REG_PWR_MGMT_1    0x6B         /* 電源設定：寫 0x00 喚醒 */
#define REG_WHO_AM_I      0x75         /* 身分確認：應讀到 0x68 */
#define REG_ACCEL_XOUT_H  0x3B         /* 加速度資料起始格，連讀 6 格 */
#define READ_PERIOD_MS    50           /* 每 50 ms 讀一次 */
#define RETRY_MS          2000         /* 出錯後多久重試 */
#define XFER_TIMEOUT_MS   50           /* 一次 I2C 傳輸超過這個時間沒完成，視為出錯 */
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
I2C_HandleTypeDef hi2c1;

/* USER CODE BEGIN PV */
/* --- 應用層 --- */
static tilt_t   tilt = TILT_CENTER;
static uint8_t  have_data = 0;     /* 還沒收到有效角度前，LED 全滅 */
static uint8_t  blink_on = 0;
static uint32_t blink_tick = 0;

/* --- MPU6050 驅動 --- */
static I2C_HandleTypeDef *mpu_i2c = NULL;
static volatile mpu_state_t state = ST_IDLE_OFF;
static volatile uint8_t i2c_done = 0;   /* 傳完：Callback 設 1 */
static volatile uint8_t i2c_err  = 0;   /* 出錯：Callback 設 1 */

static uint8_t  wake_val = 0x00;
static uint8_t  who_am_i = 0;
static uint8_t  accel_buf[6];           /* X高 X低 Y高 Y低 Z高 Z低 */
static uint32_t last_tick = 0;
static uint32_t xfer_tick = 0;          /* 這次 I2C 傳輸的開始時間，用來判斷逾時 */
static float    roll_val = 0.0f;
static uint8_t  roll_new = 0;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_I2C1_Init(void);
/* USER CODE BEGIN PFP */
static void    Leds_Set(uint8_t l, uint8_t m, uint8_t r);
static void    Tilt_Update(float roll);
static int16_t to_int16(uint8_t hi, uint8_t lo);
static void    go_error(void);
static void    i2c_recover(void);
static void    MPU6050_Start(I2C_HandleTypeDef *hi2c);
static void    MPU6050_Process(void);
static uint8_t MPU6050_GetRoll(float *roll);
static uint8_t MPU6050_IsError(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* ======================== LED 與傾斜判斷 ======================== */
static void Leds_Set(uint8_t l, uint8_t m, uint8_t r)
{
  HAL_GPIO_WritePin(GPIOC, LED_L_Pin, l ? GPIO_PIN_SET : GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOC, LED_M_Pin, m ? GPIO_PIN_SET : GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOC, LED_R_Pin, r ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* 遲滯：±3° 進入左／右，回到 ±2° 內才回中間狀態，2°~3° 之間維持原狀。
 * 中間 LED 只在「中間狀態且 |角度| > 1.5°」時才亮；±1.5° 內三顆全滅。 */
static void Tilt_Update(float roll)
{
  switch (tilt) {
  case TILT_CENTER:
    if (roll > TILT_ENTER_DEG)       tilt = TILT_RIGHT;
    else if (roll < -TILT_ENTER_DEG) tilt = TILT_LEFT;
    break;

  case TILT_LEFT:
  case TILT_RIGHT:
    if (fabsf(roll) <= TILT_EXIT_DEG) tilt = TILT_CENTER;
    else if (roll > TILT_ENTER_DEG)   tilt = TILT_RIGHT;   /* 一口氣從左甩到右 */
    else if (roll < -TILT_ENTER_DEG)  tilt = TILT_LEFT;
    break;
  }

  Leds_Set(tilt == TILT_LEFT,
           (tilt == TILT_CENTER) && (fabsf(roll) > CENTER_OFF_DEG),
           tilt == TILT_RIGHT);
}

/* ======================== MPU6050 驅動 ======================== */
static int16_t to_int16(uint8_t hi, uint8_t lo)
{
  return (int16_t)((hi << 8) | lo);
}

static void go_error(void)
{
  last_tick = HAL_GetTick();
  state = ST_ERROR;
}

/* 重設 I2C 週邊：線被拔掉時傳輸可能卡住，重試前先清乾淨 */
static void i2c_recover(void)
{
  i2c_done = 0;
  i2c_err  = 0;
  HAL_I2C_DeInit(mpu_i2c);
  if (HAL_I2C_Init(mpu_i2c) == HAL_OK) {
    HAL_I2CEx_ConfigAnalogFilter(mpu_i2c, I2C_ANALOGFILTER_ENABLE);
    HAL_I2CEx_ConfigDigitalFilter(mpu_i2c, 0);
  }
  /* 若 Init 失敗，下一次傳輸會失敗並再進入錯誤狀態，2 秒後再試 */
}

/* 開始：記住用哪個 I2C，從「喚醒」開始跑 */
static void MPU6050_Start(I2C_HandleTypeDef *hi2c)
{
  mpu_i2c = hi2c;
  state = ST_WAKE;
}

/* 放在 while(1) 裡一直呼叫：狀態機負責喚醒、確認身分、每 50 ms 讀一次 */
static void MPU6050_Process(void)
{
  if (i2c_err) {                       /* 沒人回 ACK 等錯誤 */
    i2c_err = 0;
    go_error();
  }

  /* 逾時保護：傳輸一直沒完成也沒報錯（例如線被拔掉）→ 當作出錯 */
  if ((state == ST_WAIT_WAKE || state == ST_WAIT_WHOAMI || state == ST_WAIT_ACCEL)
      && !i2c_done
      && (HAL_GetTick() - xfer_tick >= XFER_TIMEOUT_MS)) {
    go_error();
  }

  switch (state) {
  case ST_WAKE:                        /* 【送資料】寫一格：0x6B = 0x00，叫醒 MPU6050 */
    i2c_done = 0;
    xfer_tick = HAL_GetTick();
    if (HAL_I2C_Mem_Write_IT(mpu_i2c, MPU_ADDR, REG_PWR_MGMT_1,
                             I2C_MEMADD_SIZE_8BIT, &wake_val, 1) == HAL_OK)
      state = ST_WAIT_WAKE;
    else
      go_error();
    break;

  case ST_WAIT_WAKE:                   /* 等寫完，再等 100 ms 讓它穩定 */
    if (i2c_done) {
      last_tick = HAL_GetTick();
      state = ST_WHOAMI;
    }
    break;

  case ST_WHOAMI:                      /* 【讀資料】讀一格：0x75，確認通訊正常 */
    if (HAL_GetTick() - last_tick >= 100) {
      i2c_done = 0;
      xfer_tick = HAL_GetTick();
      if (HAL_I2C_Mem_Read_IT(mpu_i2c, MPU_ADDR, REG_WHO_AM_I,
                              I2C_MEMADD_SIZE_8BIT, &who_am_i, 1) == HAL_OK)
        state = ST_WAIT_WHOAMI;
      else
        go_error();
    }
    break;

  case ST_WAIT_WHOAMI:                 /* 讀到 0x68 才往下 */
    if (i2c_done) {
      last_tick = HAL_GetTick();
      if (who_am_i == 0x68) state = ST_READY;
      else go_error();
    }
    break;

  case ST_READY:                       /* 【讀資料】每 50 ms 從 0x3B 連讀 6 格 */
    if (HAL_GetTick() - last_tick >= READ_PERIOD_MS) {
      last_tick = HAL_GetTick();
      i2c_done = 0;
      xfer_tick = HAL_GetTick();
      if (HAL_I2C_Mem_Read_IT(mpu_i2c, MPU_ADDR, REG_ACCEL_XOUT_H,
                              I2C_MEMADD_SIZE_8BIT, accel_buf, 6) == HAL_OK)
        state = ST_WAIT_ACCEL;
      else
        go_error();
    }
    break;

  case ST_WAIT_ACCEL:                  /* 讀完：用 Y、Z 算左右傾斜角度 */
    if (i2c_done) {
      int16_t ay = to_int16(accel_buf[2], accel_buf[3]);
      int16_t az = to_int16(accel_buf[4], accel_buf[5]);
      roll_val = MPU6050_ROLL_SIGN * atan2f((float)ay, (float)az) * 57.2958f;
      roll_new = 1;
      state = ST_READY;
    }
    break;

  case ST_ERROR:                       /* 等 2 秒，重設 I2C 後從喚醒重來 */
    if (HAL_GetTick() - last_tick >= RETRY_MS) {
      i2c_recover();
      state = ST_WAKE;
    }
    break;

  default:
    break;
  }
}

/* 有新角度時回傳 1，並把左右傾斜角度（度）寫進 *roll；沒有新資料回傳 0 */
static uint8_t MPU6050_GetRoll(float *roll)
{
  if (!roll_new) return 0;
  roll_new = 0;
  *roll = roll_val;
  return 1;
}

/* 找不到 MPU6050（NACK、逾時或 WHO_AM_I 不對）時回傳 1；2 秒後會自動重試 */
static uint8_t MPU6050_IsError(void)
{
  return (state == ST_ERROR);
}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_I2C1_Init();
  /* USER CODE BEGIN 2 */
  MPU6050_Start(&hi2c1);
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    MPU6050_Process();                       /* 每圈都呼叫，狀態機靠它推進 */

    if (MPU6050_IsError()) {
      /* 讀不到感測器：三顆一起閃（非阻塞） */
      have_data = 0;
      tilt = TILT_CENTER;                    /* 恢復後從「中間」重新判斷 */
      if (HAL_GetTick() - blink_tick >= BLINK_MS) {
        blink_tick = HAL_GetTick();
        blink_on ^= 1;
        Leds_Set(blink_on, blink_on, blink_on);
      }
    } else {
      float roll;
      if (MPU6050_GetRoll(&roll)) {
        have_data = 1;
        Tilt_Update(roll);
      } else if (!have_data) {
        blink_on = 0;
        Leds_Set(0, 0, 0);                   /* 開機或剛從錯誤恢復，等第一筆資料 */
      }
    }
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1_BOOST);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM = RCC_PLLM_DIV4;
  RCC_OscInitStruct.PLL.PLLN = 85;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief I2C1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C1_Init(void)
{

  /* USER CODE BEGIN I2C1_Init 0 */

  /* USER CODE END I2C1_Init 0 */

  /* USER CODE BEGIN I2C1_Init 1 */

  /* USER CODE END I2C1_Init 1 */
  hi2c1.Instance = I2C1;
  hi2c1.Init.Timing = 0x40B285C2;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.OwnAddress2Masks = I2C_OA2_NOMASK;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Analogue filter
  */
  if (HAL_I2CEx_ConfigAnalogFilter(&hi2c1, I2C_ANALOGFILTER_ENABLE) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Digital filter
  */
  if (HAL_I2CEx_ConfigDigitalFilter(&hi2c1, 0) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOF_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOC, LED_R_Pin|LED_M_Pin|LED_L_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pins : LPUART1_TX_Pin LPUART1_RX_Pin */
  GPIO_InitStruct.Pin = LPUART1_TX_Pin|LPUART1_RX_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  GPIO_InitStruct.Alternate = GPIO_AF12_LPUART1;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pins : LED_R_Pin LED_M_Pin LED_L_Pin */
  GPIO_InitStruct.Pin = LED_R_Pin|LED_M_Pin|LED_L_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* ---- HAL 傳完／出錯時會呼叫這些函式（覆蓋 HAL 的 weak 版本） ---- */
void HAL_I2C_MemTxCpltCallback(I2C_HandleTypeDef *hi2c)   /* 送完 */
{
  if (hi2c == mpu_i2c) i2c_done = 1;
}

void HAL_I2C_MemRxCpltCallback(I2C_HandleTypeDef *hi2c)   /* 讀完 */
{
  if (hi2c == mpu_i2c) i2c_done = 1;
}

void HAL_I2C_ErrorCallback(I2C_HandleTypeDef *hi2c)       /* 出錯（例如 NACK） */
{
  if (hi2c == mpu_i2c) i2c_err = 1;
}

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
