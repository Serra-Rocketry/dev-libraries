#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "bmp280.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* Pinos do barramento I2C no ESP32-S3 (mesmo barramento do test_lsm6ds3).
 * Instale pull-ups externos de 4,7 kOhm de SDA->3,3 V e SCL->3,3 V caso o seu
 * módulo GY-BMP280 não os possua a bordo. */
#define I2C_MASTER_SCL_IO 9
#define I2C_MASTER_SDA_IO 8
#define I2C_MASTER_FREQ_HZ 100000 /* 100 kHz */

/* Endereço I2C do BMP280: 0x76 (SDO=GND, padrão GY-BMP280) ou 0x77 (SDO=3V3). */
#define BMP280_I2C_ADDR BMP280_I2C_ADDR_DEFAULT

/* Quantidade de leituras para capturar a pressão de referência no launchpad. */
#define LAUNCHPAD_REF_SAMPLES 20

/* Varredura de diagnóstico do barramento. Desligada (0) no caminho normal;
 * ligue (1) para descobrir se o módulo responde em 0x76 ou 0x77. */
#define I2C_SCAN_ENABLED 0

#if I2C_SCAN_ENABLED
static void i2c_scan(i2c_master_bus_handle_t bus) {
  printf("Varredura I2C:");
  for (uint8_t addr = 0x03; addr < 0x78; ++addr) {
    if (i2c_master_probe(bus, addr, 20) == ESP_OK) {
      printf(" 0x%02X", addr);
    }
  }
  printf("\n");
}
#endif

/* Mede o nível idle das linhas com pull-up interno (1=alto/ok, 0=preso). */
static void i2c_check_lines(void) {
  gpio_config_t cfg = {
      .pin_bit_mask = (1ULL << I2C_MASTER_SDA_IO) |
                      (1ULL << I2C_MASTER_SCL_IO),
      .mode = GPIO_MODE_INPUT,
      .pull_up_en = GPIO_PULLUP_ENABLE,
      .pull_down_en = GPIO_PULLDOWN_DISABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  gpio_config(&cfg);
  vTaskDelay(pdMS_TO_TICKS(10));
  printf("Niveis idle: SDA(GPIO%d)=%d SCL(GPIO%d)=%d (esperado 1/1)\n",
         I2C_MASTER_SDA_IO, gpio_get_level(I2C_MASTER_SDA_IO),
         I2C_MASTER_SCL_IO, gpio_get_level(I2C_MASTER_SCL_IO));
  gpio_reset_pin(I2C_MASTER_SDA_IO);
  gpio_reset_pin(I2C_MASTER_SCL_IO);
}

/* Valida as fórmulas de compensação contra o vetor oficial do datasheet Bosch
 * (BST-BMP280-DS001, seção 4.2.3: T = 25,08 °C, P = 100653,22 Pa). */
static bool bmp280_self_test_datasheet(void) {
  const bmp280_calib_t calib = {
      .dig_T1 = 27504,
      .dig_T2 = 26435,
      .dig_T3 = -1000,
      .dig_P1 = 36477,
      .dig_P2 = -10685,
      .dig_P3 = 3024,
      .dig_P4 = 2855,
      .dig_P5 = 140,
      .dig_P6 = -7,
      .dig_P7 = 15500,
      .dig_P8 = -14600,
      .dig_P9 = 6000,
  };
  const bmp280_raw_t raw = {
      .press = 415148,
      .temp = 519888,
  };

  float temp_c = 0.0f;
  float press_pa = 0.0f;
  esp_err_t err = bmp280_compensate(&calib, &raw, &temp_c, &press_pa);
  bool ok = (err == ESP_OK) && (fabsf(temp_c - 25.08f) < 0.02f) &&
            (fabsf(press_pa - 100653.22f) < 1.0f);

  printf("[SELF-TEST] Datasheet Bosch: T=%.2f C (esp. 25.08) | "
         "P=%.2f Pa (esp. 100653.22) -> %s\n",
         (double)temp_c, (double)press_pa, ok ? "OK" : "FALHA");
  return ok;
}

/* Lê dados compensados com retentativas para absorver NACKs intermitentes. */
static bool bmp280_read_retry(bmp280_t *bmp, bmp280_data_t *out) {
  for (int attempt = 0; attempt < 3; ++attempt) {
    if (bmp280_read(bmp, out) == ESP_OK) {
      return true;
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  return false;
}

void app_main(void) {
  printf("\n=== Teste do barometro BMP280 (Serra Rocketry) ===\n");

  /* 0a. Validação matemática da compensação do datasheet Bosch. */
  bmp280_self_test_datasheet();

  /* 0b. Diagnóstico elétrico das linhas I2C antes de montar o barramento. */
  i2c_check_lines();

  /* 1. Configuração física do barramento I2C. */
  i2c_master_bus_config_t bus_config = {
      .clk_source = I2C_CLK_SRC_DEFAULT,
      .i2c_port = I2C_NUM_0,
      .scl_io_num = I2C_MASTER_SCL_IO,
      .sda_io_num = I2C_MASTER_SDA_IO,
      .glitch_ignore_cnt = 7,
      .flags.enable_internal_pullup = true,
  };

  i2c_master_bus_handle_t bus_handle;
  ESP_ERROR_CHECK(i2c_new_master_bus(&bus_config, &bus_handle));

  /* 1b. Libera um barramento eventualmente preso por transação abortada. */
  ESP_ERROR_CHECK(i2c_master_bus_reset(bus_handle));

  /* 1c. Varredura de diagnóstico (opcional; ver I2C_SCAN_ENABLED). */
#if I2C_SCAN_ENABLED
  i2c_scan(bus_handle);
#endif

  /* 2. Registra o BMP280 no barramento I2C. */
  i2c_device_config_t dev_config = {
      .dev_addr_length = I2C_ADDR_BIT_LEN_7,
      .device_address = BMP280_I2C_ADDR,
      .scl_speed_hz = I2C_MASTER_FREQ_HZ,
  };

  i2c_master_dev_handle_t sensor_handle;
  ESP_ERROR_CHECK(
      i2c_master_bus_add_device(bus_handle, &dev_config, &sensor_handle));

  /* 3. Inicialização lógica do sensor (Chip ID 0x58, reset, NVM e config). */
  bmp280_t bmp = {0};
  esp_err_t err = bmp280_init(&bmp, sensor_handle);
  if (err != ESP_OK) {
    printf("FALHA: BMP280 nao inicializou (%s). Confira endereco I2C 0x%02X "
           "(SDO=GND->0x76, SDO=3V3->0x77), pino CSB=3V3 e pull-ups 4,7 kOhm.\n",
           esp_err_to_name(err), BMP280_I2C_ADDR);
    return;
  }
  printf("BMP280 inicializado com sucesso (addr=0x%02X)!\n", BMP280_I2C_ADDR);

  /* 4. Captura a pressão de referência no launchpad (zera Alt AGL). */
  float ref_pa = BMP280_SEA_LEVEL_PRESSURE_PA;
  printf("Calibrando pressao de referencia (%d amostras)...\n",
         LAUNCHPAD_REF_SAMPLES);
  if (bmp280_calibrate_reference_pressure(&bmp, LAUNCHPAD_REF_SAMPLES,
                                          &ref_pa) != ESP_OK) {
    printf("AVISO: Falha na calibracao de referencia; usando padrao ISA "
           "(%.2f Pa).\n",
           (double)BMP280_SEA_LEVEL_PRESSURE_PA);
  } else {
    printf("Referencia do launchpad: %.2f Pa (%.2f hPa)\n", (double)ref_pa,
           (double)(ref_pa / 100.0f));
  }

  /* 5. Laço de leitura contínua. */
  bmp280_data_t data;
  while (1) {
    if (bmp280_read_retry(&bmp, &data)) {
      float alt_isa_m = bmp280_pressure_to_altitude_m(
          data.pressure_pa, BMP280_SEA_LEVEL_PRESSURE_PA);
      printf("P: %9.2f Pa (%7.2f hPa) | T: %6.2f C | Alt AGL: %+6.2f m | "
             "Alt ISA: %7.2f m\n",
             (double)data.pressure_pa, (double)(data.pressure_pa / 100.0f),
             (double)data.temp_c, (double)data.altitude_m, (double)alt_isa_m);
    } else {
      printf("ERRO: Falha na leitura I2C do BMP280 (3 tentativas)\n");
    }

    vTaskDelay(pdMS_TO_TICKS(200));
  }
}
