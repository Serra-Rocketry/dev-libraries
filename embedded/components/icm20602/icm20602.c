#include "icm20602.h"

#include "esp_log.h"

#define ICM20602_I2C_TIMEOUT_MS 100

static const char *TAG = "icm20602";

/** Escreve um único registrador. */
esp_err_t icm20602_write_reg(i2c_master_dev_handle_t dev, uint8_t reg,
                             uint8_t value) {
  uint8_t buffer[2] = {reg, value};
  return i2c_master_transmit(dev, buffer, sizeof(buffer),
                             ICM20602_I2C_TIMEOUT_MS);
}

/** Lê @p len bytes a partir do registrador @p reg (write-read transaction). */
static esp_err_t icm20602_read_regs(i2c_master_dev_handle_t dev, uint8_t reg,
                                    uint8_t *data, size_t len) {
  return i2c_master_transmit_receive(dev, &reg, 1, data, len,
                                     ICM20602_I2C_TIMEOUT_MS);
}

/** Lê seis bytes de saída e monta um vetor big-endian nos três eixos. */
static esp_err_t icm20602_read_vec3(i2c_master_dev_handle_t dev, uint8_t reg,
                                    icm20602_vec3_t *out) {
  uint8_t raw[6] = {0};

  esp_err_t err = icm20602_read_regs(dev, reg, raw, sizeof(raw));
  if (err != ESP_OK) {
    return err;
  }

  out->x = (int16_t)(((uint16_t)raw[0] << 8) | raw[1]);
  out->y = (int16_t)(((uint16_t)raw[2] << 8) | raw[3]);
  out->z = (int16_t)(((uint16_t)raw[4] << 8) | raw[5]);
  return ESP_OK;
}

esp_err_t icm20602_init(i2c_master_dev_handle_t dev) {
  uint8_t who_am_i = 0;

  esp_err_t err =
      icm20602_read_regs(dev, ICM20602_REG_WHO_AM_I, &who_am_i, 1);
  if (err != ESP_OK) {
    return err;
  }
  if (who_am_i != ICM20602_WHO_AM_I_VALUE) {
    ESP_LOGE(TAG, "WHO_AM_I inesperado: 0x%02X (esperado 0x%02X)", who_am_i,
             ICM20602_WHO_AM_I_VALUE);
    return ESP_FAIL;
  }
  ESP_LOGI(TAG, "WHO_AM_I = 0x%02X (ICM20602)", who_am_i);

  /* Desperta o chip: SLEEP=0 e CLKSEL=001. O reset deixa PWR_MGMT_1 em 0x41
   * (Sleep, datasheet p. 32/46); CLKSEL=001 é exigido para a performance
   * total do giroscópio (p. 46 e p. 50, Seção 10.7). */
  err = icm20602_write_reg(dev, ICM20602_REG_PWR_MGMT_1,
                           ICM20602_PWR_MGMT_1_WAKE);
  if (err != ESP_OK) {
    return err;
  }

  /* OUTPUT_LIMIT=1 é obrigatório a cada power-up; sem ele a saída do
   * acelerômetro pode saturar em 0x7FFF (p. 45). */
  err = icm20602_write_reg(dev, ICM20602_REG_ACCEL_INTEL_CTRL,
                           ICM20602_ACCEL_INTEL_CTRL);
  if (err != ESP_OK) {
    return err;
  }

  /* Zera o bit 7 (default do reset é 0x80 — "user should set it to 0",
   * p. 36) e escolhe DLPF_CFG=3 (BW 41 Hz no gyro). */
  err = icm20602_write_reg(dev, ICM20602_REG_CONFIG, ICM20602_CONFIG);
  if (err != ESP_OK) {
    return err;
  }

  err = icm20602_write_reg(dev, ICM20602_REG_GYRO_CONFIG,
                           ICM20602_GYRO_CONFIG);
  if (err != ESP_OK) {
    return err;
  }

  err = icm20602_write_reg(dev, ICM20602_REG_ACCEL_CONFIG,
                           ICM20602_ACCEL_CONFIG);
  if (err != ESP_OK) {
    return err;
  }

  err = icm20602_write_reg(dev, ICM20602_REG_ACCEL_CONFIG2,
                           ICM20602_ACCEL_CONFIG2);
  if (err != ESP_OK) {
    return err;
  }

  /* SMPLRT_DIV só tem efeito com FCHOICE_B=00 e 0 < DLPF_CFG < 7 (p. 36) —
   * condição satisfeita pela configuração acima. */
  return icm20602_write_reg(dev, ICM20602_REG_SMPLRT_DIV,
                            ICM20602_SMPLRT_DIV);
}

esp_err_t icm20602_read_accel_raw(i2c_master_dev_handle_t dev,
                                  icm20602_vec3_t *out) {
  return icm20602_read_vec3(dev, ICM20602_REG_ACCEL_XOUT_H, out);
}

esp_err_t icm20602_read_gyro_raw(i2c_master_dev_handle_t dev,
                                 icm20602_vec3_t *out) {
  return icm20602_read_vec3(dev, ICM20602_REG_GYRO_XOUT_H, out);
}

esp_err_t icm20602_read_temp_raw(i2c_master_dev_handle_t dev, int16_t *out) {
  uint8_t raw[2] = {0};

  esp_err_t err =
      icm20602_read_regs(dev, ICM20602_REG_TEMP_OUT_H, raw, sizeof(raw));
  if (err != ESP_OK) {
    return err;
  }

  *out = (int16_t)(((uint16_t)raw[0] << 8) | raw[1]);
  return ESP_OK;
}

esp_err_t icm20602_read_all_raw(i2c_master_dev_handle_t dev,
                                icm20602_vec3_t *accel,
                                icm20602_vec3_t *gyro, int16_t *temp) {
  /* Burst único de 14 bytes: ACCEL XYZ (6) + TEMP (2) + GYRO XYZ (6),
   * big-endian (p. 25-26 e p. 42-43). Sem BDU no chip, este é o caminho
   * que garante coerência entre as amostras. */
  uint8_t raw[14] = {0};

  esp_err_t err = icm20602_read_regs(dev, ICM20602_REG_ACCEL_XOUT_H, raw,
                                     sizeof(raw));
  if (err != ESP_OK) {
    return err;
  }

  accel->x = (int16_t)(((uint16_t)raw[0] << 8) | raw[1]);
  accel->y = (int16_t)(((uint16_t)raw[2] << 8) | raw[3]);
  accel->z = (int16_t)(((uint16_t)raw[4] << 8) | raw[5]);
  *temp = (int16_t)(((uint16_t)raw[6] << 8) | raw[7]);
  gyro->x = (int16_t)(((uint16_t)raw[8] << 8) | raw[9]);
  gyro->y = (int16_t)(((uint16_t)raw[10] << 8) | raw[11]);
  gyro->z = (int16_t)(((uint16_t)raw[12] << 8) | raw[13]);
  return ESP_OK;
}

esp_err_t icm20602_calibrate_gyro(i2c_master_dev_handle_t dev,
                                  uint16_t samples, icm20602_vec3_t *bias) {
  if (samples == 0 || bias == NULL) {
    return ESP_ERR_INVALID_ARG;
  }

  int32_t sum_x = 0;
  int32_t sum_y = 0;
  int32_t sum_z = 0;
  icm20602_vec3_t gyro = {0};
  uint16_t ok = 0;

  for (uint16_t i = 0; i < samples; ++i) {
    esp_err_t err = icm20602_read_gyro_raw(dev, &gyro);
    if (err != ESP_OK) {
      return err;
    }
    sum_x += gyro.x;
    sum_y += gyro.y;
    sum_z += gyro.z;
    ++ok;
  }

  bias->x = (int16_t)((sum_x + ok / 2) / ok);
  bias->y = (int16_t)((sum_y + ok / 2) / ok);
  bias->z = (int16_t)((sum_z + ok / 2) / ok);
  ESP_LOGI(TAG, "Bias do gyro (LSB): X=%d Y=%d Z=%d", bias->x, bias->y,
           bias->z);
  return ESP_OK;
}
