#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "icm20602.h"
#include <stdbool.h>
#include <stdio.h>

/* Pinos do barramento I2C no ESP32. Ajuste conforme a sua placa. */
#define I2C_MASTER_SCL_IO 9
#define I2C_MASTER_SDA_IO 8
#define I2C_MASTER_FREQ_HZ 400000 /* 400 kHz (Fast-mode suportado pelo chip) */

/* Endereço I2C: ICM20602_I2C_ADDR_SA0_HIGH (0x69) é o que o Helike I usou.
 * Se o seu módulo amarrar SA0 ao GND, troque por ICM20602_I2C_ADDR_SA0_LOW. */
#define ICM_ADDR ICM20602_I2C_ADDR_DEFAULT

/* Amostras usadas na estimativa do bias do giroscópio no boot. O módulo deve
 * estar parado; descartamos o primeiro segundo após acordar o gyro. */
#define GYRO_BIAS_SAMPLES 200

/* Varredura de diagnóstico do barramento. Desligada (0), o boot faz apenas a
 * leitura de WHO_AM_I, igual ao caminho normal. Ligue (1) só para depurar. */
#define I2C_SCAN_ENABLED 0

#if I2C_SCAN_ENABLED
/* Varre o barramento e imprime os endereços que deram ACK (0x03..0x77). */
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

/* Mede o nivel idle das linhas com pull-up interno (1=alto/ok, 0=preso). */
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
  vTaskDelay(pdMS_TO_TICKS(2));
  printf("Niveis idle: SDA(GPIO%d)=%d SCL(GPIO%d)=%d (esperado 1/1)\n",
         I2C_MASTER_SDA_IO, gpio_get_level(I2C_MASTER_SDA_IO),
         I2C_MASTER_SCL_IO, gpio_get_level(I2C_MASTER_SCL_IO));
  gpio_reset_pin(I2C_MASTER_SDA_IO);
  gpio_reset_pin(I2C_MASTER_SCL_IO);
}

void app_main(void) {
  /* 0. Diagnostico eletrico das linhas antes de montar o barramento. */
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

  /* 2. Registra o ICM20602 no barramento. */
  i2c_device_config_t dev_config = {
      .dev_addr_length = I2C_ADDR_BIT_LEN_7,
      .device_address = ICM_ADDR,
      .scl_speed_hz = I2C_MASTER_FREQ_HZ,
  };

  i2c_master_dev_handle_t sensor_handle;
  ESP_ERROR_CHECK(
      i2c_master_bus_add_device(bus_handle, &dev_config, &sensor_handle));

  /* 3. Inicialização lógica do sensor. */
  if (icm20602_init(sensor_handle) != ESP_OK) {
    printf("FALHA: ICM20602 não inicializou (veja o log acima: endereço I2C "
           "0x%02X e WHO_AM_I).\n",
           ICM_ADDR);
    return;
  }
  printf("ICM20602 inicializado com sucesso!\n");

  /* 3b. O giroscópio leva 35-100 ms para o drive ficar pronto (p. 9) e o
   * primeiro sample pós-wake pode sair não assentado: aguardamos antes de
   * calibrar e de confiar nas leituras. */
  vTaskDelay(pdMS_TO_TICKS(100));

  /* 3c. Estima o bias do giroscópio em repouso. Em voo, subtraia o bias
   * (ou reutilize o valor medido aqui) antes de integrar ângulo. */
  icm20602_vec3_t gyro_bias = {0};
  if (icm20602_calibrate_gyro(sensor_handle, GYRO_BIAS_SAMPLES,
                              &gyro_bias) == ESP_OK) {
    printf("Bias do gyro (LSB): %d %d %d\n", gyro_bias.x, gyro_bias.y,
           gyro_bias.z);
  } else {
    printf("AVISO: calibracao do gyro falhou; seguindo sem correcao\n");
    gyro_bias.x = gyro_bias.y = gyro_bias.z = 0;
  }

  /* 4. Laço de leitura: burst único de 14 bytes (accel + temp + gyro). */
  icm20602_vec3_t accel;
  icm20602_vec3_t gyro;
  int16_t temp_raw;
  while (1) {
    if (icm20602_read_all_raw(sensor_handle, &accel, &gyro, &temp_raw) ==
        ESP_OK) {
      printf("ACC [g]: %6.2f %6.2f %6.2f | GYR [dps]: %6.1f %6.1f %6.1f | "
             "TMP [C]: %6.2f\n",
             accel.x * ICM20602_ACCEL_MG_PER_LSB / 1000.0f,
             accel.y * ICM20602_ACCEL_MG_PER_LSB / 1000.0f,
             accel.z * ICM20602_ACCEL_MG_PER_LSB / 1000.0f,
             (gyro.x - gyro_bias.x) * ICM20602_GYRO_MDPS_PER_LSB / 1000.0f,
             (gyro.y - gyro_bias.y) * ICM20602_GYRO_MDPS_PER_LSB / 1000.0f,
             (gyro.z - gyro_bias.z) * ICM20602_GYRO_MDPS_PER_LSB / 1000.0f,
             temp_raw / ICM20602_TEMP_SENS_LSB_PER_C +
                 ICM20602_TEMP_OFFSET_C);
    } else {
      printf("ERRO: falha na leitura I2C\n");
    }

    vTaskDelay(pdMS_TO_TICKS(100));
  }
}
