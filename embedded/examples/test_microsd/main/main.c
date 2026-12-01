#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_common.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "microsd.h"

/* Pinos do barramento SPI (SPI2_HOST / FSPI) no ESP32-S3.
 * Ajuste conforme a sua placa (módulo breakout ou conector SMD na PCB).
 * GPIO10..13 são os pinos nativos do FSPI no ESP32-S3 e não conflitam com os
 * pinos I2C do test_lsm6ds3 (GPIO8/GPIO9). */
#define SD_SPI_HOST SPI2_HOST
#define SD_PIN_CS GPIO_NUM_10
#define SD_PIN_MOSI GPIO_NUM_11
#define SD_PIN_CLK GPIO_NUM_12
#define SD_PIN_MISO GPIO_NUM_13

/* Clock SPI máximo em kHz (0 = padrão 20000 kHz).
 * Em protoboard com jumpers longos, reduzir para 4000..10000 kHz aumenta a
 * estabilidade; na PCB com conector SMD e trilhas curtas, 20000 kHz funciona. */
#define SD_MAX_FREQ_KHZ 0

/* Parâmetros do benchmark de gravação em voo:
 * 100 Hz (~104 Hz do LSM6DS3), flush a cada 1 s (100 amostras), 5 s totais. */
#define TEST_SAMPLE_RATE_HZ 100
#define TEST_SAMPLE_PERIOD_MS (1000 / TEST_SAMPLE_RATE_HZ)
#define TEST_SAMPLE_PERIOD_US (TEST_SAMPLE_PERIOD_MS * 1000LL)
#define TEST_FLUSH_EVERY_N 100
#define TEST_TOTAL_SAMPLES 500

/* Lê de volta o arquivo recém-gravado para validar persistência no FAT32. */
static void verify_logged_file(const char *path) {
  FILE *f = fopen(path, "r");
  if (f == NULL) {
    printf("ERRO: Nao foi possivel reabrir %s para verificacao.\n", path);
    return;
  }

  printf("\n--- Verificacao de leitura (%s) ---\n", path);
  char line[256];
  uint32_t total_lines = 0;
  while (fgets(line, sizeof(line), f) != NULL) {
    total_lines++;
    if (total_lines <= 4) {
      printf("  [L%" PRIu32 "] %s", total_lines, line);
    }
  }
  fclose(f);
  printf("Total de linhas lidas (1 cabecalho + %" PRIu32 " amostras): %" PRIu32
         "\n",
         total_lines > 0 ? total_lines - 1 : 0, total_lines);
}

/* Gera uma amostra sintética de voo coerente com o formato CSV documentado. */
static microsd_flight_sample_t make_simulated_sample(uint32_t idx,
                                                     uint64_t timestamp_ms) {
  float t_s = (float)idx / (float)TEST_SAMPLE_RATE_HZ;
  float alt_m = 5.0f * t_s * t_s; /* Subida acelerada simulada */
  float pressure_pa = 101325.0f - (alt_m * 11.8f);

  microsd_flight_sample_t sample = {
      .timestamp_ms = timestamp_ms,
      .ax_g = 0.02f,
      .ay_g = -0.01f,
      .az_g = 1.00f + (t_s < 2.0f ? 4.50f : -0.20f),
      .gx_dps = 0.50f,
      .gy_dps = -0.30f,
      .gz_dps = 12.00f,
      .pressure_pa = pressure_pa,
      .altitude_m = alt_m,
      .temp_c = 25.0f - (alt_m * 0.0065f),
      .gps_lat = -22.280000 + ((double)idx * 0.000001),
      .gps_lon = -42.530000,
      .gps_alt_m = 840.0f + alt_m,
      .gps_sats = 8,
  };
  return sample;
}

void app_main(void) {
  printf("\n=== Teste do componente MicroSD (Serra Rocketry) ===\n");
  printf("Pinos SPI: CS=GPIO%d MOSI=GPIO%d CLK=GPIO%d MISO=GPIO%d\n", SD_PIN_CS,
         SD_PIN_MOSI, SD_PIN_CLK, SD_PIN_MISO);
  printf("Pre-requisito: cartao MicroSD formatado em FAT32.\n\n");

  /* 1. Montagem do cartão MicroSD (sem crash caso esteja ausente). */
  microsd_t sd = {0};
  microsd_config_t cfg = MICROSD_CONFIG_DEFAULT();
  cfg.spi_host = SD_SPI_HOST;
  cfg.pin_mosi = SD_PIN_MOSI;
  cfg.pin_miso = SD_PIN_MISO;
  cfg.pin_clk = SD_PIN_CLK;
  cfg.pin_cs = SD_PIN_CS;
  cfg.max_freq_khz = SD_MAX_FREQ_KHZ;

  esp_err_t err = microsd_mount(&sd, &cfg);
  if (err != ESP_OK) {
    printf("AVISO: Cartao MicroSD indisponivel (%s).\n", esp_err_to_name(err));
    printf("Seguindo sem SD: no foguete a telemetria RF continua ativa.\n");

    /* Valida que chamadas na API sem cartão retornam erro controlado e nunca
     * causam panic. */
    esp_err_t open_err = microsd_log_open(&sd, NULL, NULL);
    esp_err_t write_err = microsd_log_write_line(&sd, "0,0");
    esp_err_t unmount_err = microsd_unmount(&sd);
    printf("Diagnostico sem cartao: is_mounted=%d open=%s write=%s "
           "unmount=%s\n",
           microsd_is_mounted(&sd) ? 1 : 0, esp_err_to_name(open_err),
           esp_err_to_name(write_err), esp_err_to_name(unmount_err));

    /* Simula o restante do firmware prosseguindo normalmente sem SD. */
    for (int i = 0; i < 5; ++i) {
      printf("[MODO SEM SD] Telemetria RF ativa (ciclo %d/5)\n", i + 1);
      vTaskDelay(pdMS_TO_TICKS(500));
    }
    return;
  }

  /* 2. Abertura de log sequencial (FLT_0001.CSV, FLT_0002.CSV, ...). */
  err = microsd_log_open(&sd, NULL, NULL);
  if (err != ESP_OK) {
    printf("ERRO: Falha ao abrir arquivo de log (%s). Desmontando.\n",
           esp_err_to_name(err));
    (void)microsd_unmount(&sd);
    return;
  }

  char saved_path[MICROSD_PATH_MAX_LEN] = {0};
  strncpy(saved_path, microsd_log_get_path(&sd), sizeof(saved_path) - 1);
  printf("Log aberto: %s\n", saved_path);
  printf("Gravando %d amostras @ %d Hz (flush a cada %d amostras)...\n",
         TEST_TOTAL_SAMPLES, TEST_SAMPLE_RATE_HZ, TEST_FLUSH_EVERY_N);

  /* 3. Laço de escrita em taxa de voo com medição de latência de escrita e
   *    flush periódico. */
  TickType_t period_ticks = pdMS_TO_TICKS(TEST_SAMPLE_PERIOD_MS);
  if (period_ticks == 0) {
    period_ticks = 1;
  }

  int64_t write_us_total = 0;
  int64_t write_us_max = 0;
  int64_t flush_us_total = 0;
  int64_t flush_us_max = 0;
  uint32_t flush_count = 0;
  uint32_t samples_written = 0;
  uint32_t deadline_overruns = 0;
  bool io_failed = false;

  int64_t test_start_us = esp_timer_get_time();
  TickType_t last_wake = xTaskGetTickCount();

  for (uint32_t i = 0; i < TEST_TOTAL_SAMPLES; ++i) {
    uint64_t ts_ms = (uint64_t)(esp_timer_get_time() / 1000LL);
    microsd_flight_sample_t sample = make_simulated_sample(i, ts_ms);

    int64_t t0 = esp_timer_get_time();
    if (i < TEST_TOTAL_SAMPLES - 1) {
      err = microsd_log_write_sample(&sd, &sample);
    } else {
      /* Exercita também microsd_log_write_line() mantendo o CSV 100% válido. */
      char raw_line[256];
      snprintf(raw_line, sizeof(raw_line),
               "%" PRIu64
               ",%.4f,%.4f,%.4f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.6f,%.6f,%.2f,"
               "%u",
               sample.timestamp_ms, (double)sample.ax_g, (double)sample.ay_g,
               (double)sample.az_g, (double)sample.gx_dps,
               (double)sample.gy_dps, (double)sample.gz_dps,
               (double)sample.pressure_pa, (double)sample.altitude_m,
               (double)sample.temp_c, sample.gps_lat, sample.gps_lon,
               (double)sample.gps_alt_m, (unsigned)sample.gps_sats);
      err = microsd_log_write_line(&sd, raw_line);
    }
    int64_t t1 = esp_timer_get_time();

    if (err != ESP_OK) {
      printf("ERRO: Falha ao gravar amostra %" PRIu32 " (%s).\n", i,
             esp_err_to_name(err));
      io_failed = true;
      break;
    }

    int64_t write_us = t1 - t0;
    write_us_total += write_us;
    if (write_us > write_us_max) {
      write_us_max = write_us;
    }
    samples_written++;

    int64_t flush_us = 0;
    if ((i + 1) % TEST_FLUSH_EVERY_N == 0) {
      int64_t f0 = esp_timer_get_time();
      err = microsd_log_flush(&sd);
      int64_t f1 = esp_timer_get_time();

      if (err != ESP_OK) {
        printf("ERRO: Falha no flush na amostra %" PRIu32 " (%s).\n", i + 1,
               esp_err_to_name(err));
        io_failed = true;
        break;
      }

      flush_us = f1 - f0;
      flush_us_total += flush_us;
      if (flush_us > flush_us_max) {
        flush_us_max = flush_us;
      }
      flush_count++;
      printf("  Flush #%" PRIu32 " (%" PRIu32 " amostras): %" PRId64 " us\n",
             flush_count, samples_written, flush_us);
    }

    if ((write_us + flush_us) > TEST_SAMPLE_PERIOD_US) {
      deadline_overruns++;
    }

    vTaskDelayUntil(&last_wake, period_ticks);
  }

  int64_t total_ms = (esp_timer_get_time() - test_start_us) / 1000LL;

  /* 4. Fechamento do arquivo de log e verificação de leitura no cartão. */
  err = microsd_log_close(&sd);
  if (err != ESP_OK) {
    printf("AVISO: microsd_log_close retornou %s.\n", esp_err_to_name(err));
    io_failed = true;
  }

  if (!io_failed) {
    verify_logged_file(saved_path);
  }

  /* 5. Desmontagem segura antes de remover o cartão ou cortar alimentação. */
  err = microsd_unmount(&sd);
  if (err != ESP_OK) {
    printf("AVISO: microsd_unmount retornou %s.\n", esp_err_to_name(err));
  }

  /* 6. Relatório de desempenho para dimensionamento da taxa de voo. */
  int64_t write_us_avg =
      samples_written > 0 ? (write_us_total / (int64_t)samples_written) : 0;
  int64_t flush_us_avg =
      flush_count > 0 ? (flush_us_total / (int64_t)flush_count) : 0;
  float achieved_hz =
      total_ms > 0 ? ((float)samples_written * 1000.0f / (float)total_ms)
                   : 0.0f;

  printf("\n--- Resumo de desempenho ---\n");
  printf("Arquivo:            %s\n", saved_path);
  printf("Amostras gravadas:  %" PRIu32 "/%d (%s)\n", samples_written,
         TEST_TOTAL_SAMPLES, io_failed ? "COM ERRO DE E/S" : "OK");
  printf("Tempo total:        %" PRId64 " ms (taxa efetiva: %.1f Hz)\n",
         total_ms, (double)achieved_hz);
  printf("Escrita por linha:  media=%" PRId64 " us | max=%" PRId64 " us\n",
         write_us_avg, write_us_max);
  printf("Flush (fsync):      media=%" PRId64 " us | max=%" PRId64
         " us (%" PRIu32 " flushes)\n",
         flush_us_avg, flush_us_max, flush_count);
  printf("Ciclos > %d ms:     %" PRIu32 "\n", TEST_SAMPLE_PERIOD_MS,
         deadline_overruns);
  printf("\nCartao desmontado com seguranca. Pode remover o MicroSD ou "
         "desligar a placa.\n");
}
