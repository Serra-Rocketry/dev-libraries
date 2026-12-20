#include "bmp280.h"

#include <math.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define BMP280_I2C_TIMEOUT_MS 100
#define BMP280_NVM_POLL_RETRIES 10
#define BMP280_CALIB_SAMPLE_DELAY_MS 45 /* ~26,3 Hz no preset padrão (~38 ms) */

static const char *TAG = "bmp280";

/** Garante pelo menos 1 tick de espera mesmo com CONFIG_FREERTOS_HZ = 100. */
static void bmp280_delay_ms(uint32_t ms) {
  TickType_t ticks = pdMS_TO_TICKS(ms);
  if (ticks == 0) {
    ticks = 1;
  }
  vTaskDelay(ticks);
}

/** Lê @p len bytes consecutivos a partir do registrador @p reg (burst read). */
static esp_err_t bmp280_read_regs(i2c_master_dev_handle_t dev, uint8_t reg,
                                  uint8_t *data, size_t len) {
  return i2c_master_transmit_receive(dev, &reg, 1, data, len,
                                     BMP280_I2C_TIMEOUT_MS);
}

static uint16_t bmp280_le16_u(const uint8_t *buf) {
  return (uint16_t)(((uint16_t)buf[1] << 8) | buf[0]);
}

static int16_t bmp280_le16_s(const uint8_t *buf) {
  return (int16_t)bmp280_le16_u(buf);
}

esp_err_t bmp280_write_reg(i2c_master_dev_handle_t dev, uint8_t reg,
                           uint8_t value) {
  if (dev == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  uint8_t buffer[2] = {reg, value};
  return i2c_master_transmit(dev, buffer, sizeof(buffer),
                             BMP280_I2C_TIMEOUT_MS);
}

esp_err_t bmp280_init(bmp280_t *bmp, i2c_master_dev_handle_t dev) {
  if (bmp == NULL || dev == NULL) {
    return ESP_ERR_INVALID_ARG;
  }

  memset(bmp, 0, sizeof(*bmp));

  /* 1. Verifica identidade do chip no registrador 0xD0. */
  uint8_t chip_id = 0;
  esp_err_t err = bmp280_read_regs(dev, BMP280_REG_ID, &chip_id, 1);
  if (err != ESP_OK) {
    return err;
  }
  if (chip_id == BMP280_CHIP_ID_BME) {
    ESP_LOGE(TAG,
             "Chip ID 0x%02X detectado (BME280, com sensor de umidade — "
             "esperado BMP280 0x%02X)",
             chip_id, BMP280_CHIP_ID);
    return ESP_FAIL;
  }
  if (chip_id != BMP280_CHIP_ID) {
    ESP_LOGE(TAG, "Chip ID inesperado: 0x%02X (esperado 0x%02X do BMP280)",
             chip_id, BMP280_CHIP_ID);
    return ESP_FAIL;
  }
  ESP_LOGI(TAG, "Chip ID = 0x%02X (BMP280)", chip_id);

  /* 2. Soft reset (coloca o sensor em Sleep Mode com valores padrão). */
  err = bmp280_write_reg(dev, BMP280_REG_RESET, BMP280_SOFT_RESET_CMD);
  if (err != ESP_OK) {
    return err;
  }
  /* Tempo de startup do datasheet é <= 2 ms; aguardamos >= 10 ms e conferimos
   * o bit im_update (cópia da NVM para registradores de imagem). */
  bmp280_delay_ms(10);

  uint8_t status = BMP280_STATUS_IM_UPDATE;
  for (int attempt = 0; attempt < BMP280_NVM_POLL_RETRIES; ++attempt) {
    err = bmp280_read_regs(dev, BMP280_REG_STATUS, &status, 1);
    if (err != ESP_OK) {
      return err;
    }
    if ((status & BMP280_STATUS_IM_UPDATE) == 0) {
      break;
    }
    bmp280_delay_ms(10);
  }
  if ((status & BMP280_STATUS_IM_UPDATE) != 0) {
    ESP_LOGE(TAG, "Timeout aguardando copia da NVM (status=0x%02X)", status);
    return ESP_ERR_TIMEOUT;
  }

  /* 3. Leitura em burst dos 24 bytes de calibração de fábrica (0x88..0x9F). */
  uint8_t raw_calib[BMP280_CALIB_DATA_LEN] = {0};
  err = bmp280_read_regs(dev, BMP280_REG_CALIB_START, raw_calib,
                         sizeof(raw_calib));
  if (err != ESP_OK) {
    return err;
  }

  bmp280_calib_t calib = {
      .dig_T1 = bmp280_le16_u(&raw_calib[0]),
      .dig_T2 = bmp280_le16_s(&raw_calib[2]),
      .dig_T3 = bmp280_le16_s(&raw_calib[4]),
      .dig_P1 = bmp280_le16_u(&raw_calib[6]),
      .dig_P2 = bmp280_le16_s(&raw_calib[8]),
      .dig_P3 = bmp280_le16_s(&raw_calib[10]),
      .dig_P4 = bmp280_le16_s(&raw_calib[12]),
      .dig_P5 = bmp280_le16_s(&raw_calib[14]),
      .dig_P6 = bmp280_le16_s(&raw_calib[16]),
      .dig_P7 = bmp280_le16_s(&raw_calib[18]),
      .dig_P8 = bmp280_le16_s(&raw_calib[20]),
      .dig_P9 = bmp280_le16_s(&raw_calib[22]),
  };
  if (calib.dig_T1 == 0 || calib.dig_P1 == 0) {
    ESP_LOGE(TAG, "Coeficientes NVM invalidos (dig_T1=%u, dig_P1=%u)",
             calib.dig_T1, calib.dig_P1);
    return ESP_FAIL;
  }

  /* 4. Configura standby/filtro em Sleep Mode (0xF5) ANTES de ativar o modo
   *    Normal em ctrl_meas (0xF4), conforme exigido pelo datasheet Bosch. */
  err = bmp280_write_reg(dev, BMP280_REG_CONFIG, BMP280_CONFIG_DEFAULT);
  if (err != ESP_OK) {
    return err;
  }

  err = bmp280_write_reg(dev, BMP280_REG_CTRL_MEAS, BMP280_CTRL_MEAS_DEFAULT);
  if (err != ESP_OK) {
    return err;
  }

  /* Aguarda a conclusão da primeira conversão (~38 ms típicos @ osrs_p ×16)
   * para que a primeira leitura imediata após bmp280_init() já seja válida. */
  bmp280_delay_ms(50);

  bmp->dev = dev;
  bmp->calib = calib;
  bmp->ref_pressure_pa = BMP280_SEA_LEVEL_PRESSURE_PA;
  bmp->initialized = true;

  ESP_LOGI(TAG,
           "Inicializado: config=0x%02X (t_sb=0.5ms, IIR=4) | "
           "ctrl_meas=0x%02X (osrs_t=x2, osrs_p=x16, Normal ~26Hz)",
           BMP280_CONFIG_DEFAULT, BMP280_CTRL_MEAS_DEFAULT);

  return ESP_OK;
}

esp_err_t bmp280_read_raw(const bmp280_t *bmp, bmp280_raw_t *out) {
  if (bmp == NULL || out == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!bmp->initialized || bmp->dev == NULL) {
    return ESP_ERR_INVALID_STATE;
  }

  uint8_t raw[BMP280_DATA_LEN] = {0};
  esp_err_t err =
      bmp280_read_regs(bmp->dev, BMP280_REG_DATA_START, raw, sizeof(raw));
  if (err != ESP_OK) {
    return err;
  }

  /* Montagem big-endian de 20 bits (MSB[7:0], LSB[7:0], XLSB[7:4]). */
  out->press = (int32_t)(((uint32_t)raw[0] << 12) | ((uint32_t)raw[1] << 4) |
                         ((uint32_t)raw[2] >> 4));
  out->temp = (int32_t)(((uint32_t)raw[3] << 12) | ((uint32_t)raw[4] << 4) |
                        ((uint32_t)raw[5] >> 4));
  return ESP_OK;
}

esp_err_t bmp280_compensate(const bmp280_calib_t *calib,
                            const bmp280_raw_t *raw, float *out_temp_c,
                            float *out_pa) {
  if (calib == NULL || raw == NULL || calib->dig_T1 == 0 ||
      calib->dig_P1 == 0) {
    return ESP_ERR_INVALID_ARG;
  }

  /* Fórmula de temperatura do datasheet Bosch (BST-BMP280-DS001, seção 4.2.3).
   * Resolução: 0,01 °C (ex.: 2508 = 25,08 °C). */
  int32_t var1_t = (int32_t)((((int64_t)(raw->temp >> 3) -
                               ((int64_t)calib->dig_T1 << 1)) *
                              (int64_t)calib->dig_T2) >>
                             11);
  int64_t diff_t = (int64_t)(raw->temp >> 4) - (int64_t)calib->dig_T1;
  int32_t var2_t =
      (int32_t)((((diff_t * diff_t) >> 12) * (int64_t)calib->dig_T3) >> 14);
  int32_t t_fine = var1_t + var2_t;

  if (out_temp_c != NULL) {
    int32_t temp_centi = (t_fine * 5 + 128) >> 8;
    *out_temp_c = (float)temp_centi / 100.0f;
  }

  if (out_pa != NULL) {
    /* Fórmula de pressão em 64 bits (Q24.8) do datasheet Bosch (seção 4.2.3).
     * Potências de 2 multiplicam valores possivelmente negativos para evitar
     * left-shift de inteiro negativo com sinal (UB em C17). */
    int64_t var1 = (int64_t)t_fine - 128000LL;
    int64_t var2 = var1 * var1 * (int64_t)calib->dig_P6;
    var2 = var2 + ((var1 * (int64_t)calib->dig_P5) * (1LL << 17));
    var2 = var2 + ((int64_t)calib->dig_P4 * (1LL << 35));
    var1 = ((var1 * var1 * (int64_t)calib->dig_P3) >> 8) +
           ((var1 * (int64_t)calib->dig_P2) * (1LL << 12));
    var1 = (((1LL << 47) + var1) * (int64_t)calib->dig_P1) >> 33;

    if (var1 == 0) {
      return ESP_ERR_INVALID_STATE;
    }

    int64_t p = 1048576LL - (int64_t)raw->press;
    p = (((p * (1LL << 31)) - var2) * 3125LL) / var1;
    var1 = ((int64_t)calib->dig_P9 * (p >> 13) * (p >> 13)) >> 25;
    var2 = ((int64_t)calib->dig_P8 * p) >> 19;
    p = ((p + var1 + var2) >> 8) + ((int64_t)calib->dig_P7 * 16LL);

    if (p < 0 || p > (int64_t)UINT32_MAX) {
      return ESP_ERR_INVALID_RESPONSE;
    }

    *out_pa = (float)((double)(uint32_t)p / 256.0);
  }

  return ESP_OK;
}

esp_err_t bmp280_read(bmp280_t *bmp, bmp280_data_t *out) {
  if (bmp == NULL || out == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!bmp->initialized) {
    return ESP_ERR_INVALID_STATE;
  }

  bmp280_raw_t raw = {0};
  esp_err_t err = bmp280_read_raw(bmp, &raw);
  if (err != ESP_OK) {
    return err;
  }

  float temp_c = 0.0f;
  float press_pa = 0.0f;
  err = bmp280_compensate(&bmp->calib, &raw, &temp_c, &press_pa);
  if (err != ESP_OK) {
    return err;
  }

  out->temp_c = temp_c;
  out->pressure_pa = press_pa;
  out->altitude_m =
      bmp280_pressure_to_altitude_m(press_pa, bmp->ref_pressure_pa);
  return ESP_OK;
}

esp_err_t bmp280_read_pa(bmp280_t *bmp, float *out_pa) {
  if (bmp == NULL || out_pa == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!bmp->initialized) {
    return ESP_ERR_INVALID_STATE;
  }

  bmp280_raw_t raw = {0};
  esp_err_t err = bmp280_read_raw(bmp, &raw);
  if (err != ESP_OK) {
    return err;
  }

  return bmp280_compensate(&bmp->calib, &raw, NULL, out_pa);
}

esp_err_t bmp280_read_temp_c(bmp280_t *bmp, float *out_temp_c) {
  if (bmp == NULL || out_temp_c == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!bmp->initialized) {
    return ESP_ERR_INVALID_STATE;
  }

  bmp280_raw_t raw = {0};
  esp_err_t err = bmp280_read_raw(bmp, &raw);
  if (err != ESP_OK) {
    return err;
  }

  return bmp280_compensate(&bmp->calib, &raw, out_temp_c, NULL);
}

esp_err_t bmp280_read_altitude_m(bmp280_t *bmp, float *out_altitude_m) {
  if (bmp == NULL || out_altitude_m == NULL) {
    return ESP_ERR_INVALID_ARG;
  }

  float press_pa = 0.0f;
  esp_err_t err = bmp280_read_pa(bmp, &press_pa);
  if (err != ESP_OK) {
    return err;
  }

  *out_altitude_m =
      bmp280_pressure_to_altitude_m(press_pa, bmp->ref_pressure_pa);
  return ESP_OK;
}

esp_err_t bmp280_set_reference_pressure(bmp280_t *bmp, float ref_pa) {
  if (bmp == NULL || !isfinite(ref_pa) || ref_pa <= 0.0f) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!bmp->initialized) {
    return ESP_ERR_INVALID_STATE;
  }

  bmp->ref_pressure_pa = ref_pa;
  return ESP_OK;
}

esp_err_t bmp280_calibrate_reference_pressure(bmp280_t *bmp, size_t samples,
                                              float *out_ref_pa) {
  if (bmp == NULL || samples == 0) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!bmp->initialized) {
    return ESP_ERR_INVALID_STATE;
  }

  double sum_pa = 0.0;
  for (size_t i = 0; i < samples; ++i) {
    float pa = 0.0f;
    esp_err_t err = bmp280_read_pa(bmp, &pa);
    if (err != ESP_OK) {
      return err;
    }
    sum_pa += (double)pa;

    if (i + 1 < samples) {
      bmp280_delay_ms(BMP280_CALIB_SAMPLE_DELAY_MS);
    }
  }

  float ref_pa = (float)(sum_pa / (double)samples);
  bmp->ref_pressure_pa = ref_pa;
  if (out_ref_pa != NULL) {
    *out_ref_pa = ref_pa;
  }

  ESP_LOGI(TAG,
           "Pressao de referencia (launchpad, %u amostras): %.2f Pa (%.2f hPa)",
           (unsigned)samples, (double)ref_pa, (double)(ref_pa / 100.0f));
  return ESP_OK;
}

float bmp280_pressure_to_altitude_m(float pressure_pa, float ref_pressure_pa) {
  if (!isfinite(pressure_pa) || !isfinite(ref_pressure_pa) ||
      pressure_pa <= 0.0f || ref_pressure_pa <= 0.0f) {
    return 0.0f;
  }
  return 44330.0f * (1.0f - powf(pressure_pa / ref_pressure_pa, 1.0f / 5.255f));
}
