#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "rfm95w.h"

/* Papel deste nó no teste de enlace:
 *   1 = Transmissor (foguete): envia pacotes de telemetria a cada 1 s.
 *   0 = Receptor (ground station): escuta continuamente e imprime RSSI/SNR. */
#define RFM95W_ROLE_TX 1

/* Pinos SPI3_HOST no ESP32-S3 ligados aos headers da PLACALORA.
 * Não conflitam com I2C (GPIO8/9) nem com o MicroSD em SPI2_HOST (GPIO10..13).
 *   PLACALORA J2.12 (NSS)   -> GPIO4
 *   PLACALORA J2.13 (SCK)   -> GPIO5
 *   PLACALORA J2.14 (MOSI)  -> GPIO6
 *   PLACALORA J2.15 (MISO)  -> GPIO7
 *   PLACALORA J2.11 (RESET) -> GPIO15
 *   PLACALORA J1.6  (DIO0)  -> GPIO16
 *   PLACALORA J1.5  (VCC)   -> 3,3 V
 *   PLACALORA J1.2 / J2.9 / J2.16 -> GND */
#define LORA_SPI_HOST SPI3_HOST
#define LORA_PIN_NSS GPIO_NUM_4
#define LORA_PIN_SCK GPIO_NUM_5
#define LORA_PIN_MOSI GPIO_NUM_6
#define LORA_PIN_MISO GPIO_NUM_7
#define LORA_PIN_RESET GPIO_NUM_15
#define LORA_PIN_DIO0 GPIO_NUM_16

/* Clock SPI: 1 MHz é conservador para jumpers em protoboard (SX1276 aceita
 * até 10 MHz em trilhas curtas na PCB). */
#define LORA_SPI_CLOCK_HZ (1 * 1000 * 1000)

/* Parâmetros de rádio (devem ser idênticos no TX e no RX). */
#define LORA_FREQ_HZ 915000000U
#define LORA_TX_POWER_DBM 14 /* Use 17..20 dBm em voo com antena 915 MHz. */
#define LORA_SYNC_WORD RFM95W_SYNC_WORD_PRIVATE

void app_main(void) {
  printf("\n=== Teste do radio LoRa RFM95W / PLACALORA (Serra Rocketry) ===\n");
  printf("Modo: %s | Freq: %" PRIu32 " Hz | SyncWord: 0x%02X\n",
         RFM95W_ROLE_TX ? "TX (Transmissor)" : "RX (Receptor)",
         (uint32_t)LORA_FREQ_HZ, (unsigned)LORA_SYNC_WORD);
  printf("Pinos SPI3: NSS=GPIO%d SCK=GPIO%d MOSI=GPIO%d MISO=GPIO%d "
         "RESET=GPIO%d DIO0=GPIO%d\n",
         (int)LORA_PIN_NSS, (int)LORA_PIN_SCK, (int)LORA_PIN_MOSI,
         (int)LORA_PIN_MISO, (int)LORA_PIN_RESET, (int)LORA_PIN_DIO0);
#if RFM95W_ROLE_TX
  printf("AVISO: Conecte uma antena 915 MHz no SMA da PLACALORA antes de "
         "transmitir!\n\n");
#else
  printf("\n");
#endif

  /* 1. Aplicação inicializa o barramento SPI e adiciona o dispositivo. */
  spi_bus_config_t bus_cfg = {
      .mosi_io_num = LORA_PIN_MOSI,
      .miso_io_num = LORA_PIN_MISO,
      .sclk_io_num = LORA_PIN_SCK,
      .quadwp_io_num = -1,
      .quadhd_io_num = -1,
      .max_transfer_sz = 260,
  };
  ESP_ERROR_CHECK(spi_bus_initialize(LORA_SPI_HOST, &bus_cfg, SPI_DMA_CH_AUTO));

  spi_device_interface_config_t dev_cfg = {
      .clock_speed_hz = LORA_SPI_CLOCK_HZ,
      .mode = 0, /* SX1276 opera em SPI modo 0 (CPOL=0, CPHA=0) */
      .spics_io_num = LORA_PIN_NSS,
      .queue_size = 4,
  };
  spi_device_handle_t spi_handle = NULL;
  ESP_ERROR_CHECK(spi_bus_add_device(LORA_SPI_HOST, &dev_cfg, &spi_handle));

  /* 2. Inicialização lógica do transceptor RFM95W. */
  rfm95w_t radio = {0};
  rfm95w_config_t cfg = RFM95W_CONFIG_DEFAULT();
  cfg.spi = spi_handle;
  cfg.pin_reset = LORA_PIN_RESET;
  cfg.pin_dio0 = LORA_PIN_DIO0;
  cfg.freq_hz = LORA_FREQ_HZ;
  cfg.tx_power_dbm = LORA_TX_POWER_DBM;
  cfg.sync_word = LORA_SYNC_WORD;

  esp_err_t err = rfm95w_init(&radio, &cfg);
  if (err != ESP_OK) {
    printf("FALHA: RFM95W nao inicializou (%s). Confira 3,3 V, NSS/SCK/MOSI/"
           "MISO, RESET e RegVersion=0x12.\n",
           esp_err_to_name(err));
    return;
  }
  printf("RFM95W inicializado com sucesso!\n");

#if RFM95W_ROLE_TX
  /* 3a. Laço de transmissão (simula beacons de telemetria). */
  uint32_t seq = 0;
  while (1) {
    char payload[96];
    uint64_t ts_ms = (uint64_t)(esp_timer_get_time() / 1000LL);
    int len = snprintf(payload, sizeof(payload),
                       "SERRA,%" PRIu32 ",%" PRIu64 ",101325.0,0.0,25.0", seq,
                       ts_ms);

    int64_t t0 = esp_timer_get_time();
    err = rfm95w_send(&radio, (const uint8_t *)payload, (size_t)len, 2000);
    int64_t dt_ms = (esp_timer_get_time() - t0) / 1000LL;

    if (err == ESP_OK) {
      printf("[TX #%" PRIu32 "] %d bytes em %" PRId64 " ms: \"%s\"\n", seq, len,
             dt_ms, payload);
    } else {
      printf("[TX #%" PRIu32 "] ERRO: %s\n", seq, esp_err_to_name(err));
    }

    seq++;
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
#else
  /* 3b. Laço de recepção contínua (ground station). */
  ESP_ERROR_CHECK(rfm95w_set_mode_rx_continuous(&radio));
  printf("Escutando em %" PRIu32 " Hz...\n", (uint32_t)LORA_FREQ_HZ);

  rfm95w_rx_packet_t pkt;
  uint32_t rx_count = 0;
  while (1) {
    err = rfm95w_receive(&radio, &pkt, 5000);
    if (err == ESP_OK) {
      rx_count++;
      /* Garante terminação NUL ao imprimir texto ASCII. */
      char text[RFM95W_MAX_PAYLOAD_LEN + 1];
      memcpy(text, pkt.data, pkt.len);
      text[pkt.len] = '\0';
      printf("[RX #%" PRIu32 "] %u bytes | RSSI=%d dBm | SNR=%.2f dB | \"%s\"\n",
             rx_count, (unsigned)pkt.len, (int)pkt.rssi_dbm, (double)pkt.snr_db,
             text);
    } else if (err == ESP_ERR_INVALID_CRC) {
      printf("[RX] Pacote recebido com erro de CRC (descartado)\n");
    } else if (err == ESP_ERR_TIMEOUT) {
      printf("[RX] Nenhum pacote nos ultimos 5 s...\n");
    } else {
      printf("[RX] ERRO SPI: %s\n", esp_err_to_name(err));
      vTaskDelay(pdMS_TO_TICKS(500));
    }
  }
#endif
}
