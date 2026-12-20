#include "rfm95w.h"

#include <inttypes.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define RFM95W_FXOSC_HZ 32000000ULL
#define RFM95W_LOW_FREQ_THRESHOLD_HZ 525000000U
#define RFM95W_RSSI_OFFSET_HF (-157)
#define RFM95W_RSSI_OFFSET_LF (-164)
#define RFM95W_SPI_WRITE_BIT 0x80U
#define RFM95W_SPI_ADDR_MASK 0x7FU
#define RFM95W_POLL_INTERVAL_MS 10

/* Valores de RegPaDac (0x4D), RegOcp (0x0B) e RegLna (0x0C). */
#define RFM95W_PA_DAC_DEFAULT 0x84U
#define RFM95W_PA_DAC_HIGH_POWER 0x87U
#define RFM95W_OCP_100MA 0x2BU /* OcpOn=1, OcpTrim=11 -> 100 mA */
#define RFM95W_OCP_140MA 0x31U /* OcpOn=1, OcpTrim=17 -> 140 mA */
#define RFM95W_LNA_MAX_BOOST 0x23U /* G1 (ganho máx.) + LnaBoostHf=11 (150%) */

/* Mapeamentos de DIO0 em RegDioMapping1 (0x40), bits [7:6]. */
#define RFM95W_DIO0_RX_DONE 0x00U
#define RFM95W_DIO0_TX_DONE 0x40U

static const char *TAG = "rfm95w";

static void rfm95w_delay_ms(uint32_t ms) {
  TickType_t ticks = pdMS_TO_TICKS(ms);
  if (ticks == 0) {
    ticks = 1;
  }
  vTaskDelay(ticks);
}

static uint32_t rfm95w_bw_to_hz(rfm95w_bw_t bw) {
  static const uint32_t k_bw_hz[] = {
      7800U,   10400U,  15600U,  20800U,  31250U,
      41700U,  62500U,  125000U, 250000U, 500000U,
  };
  if ((unsigned)bw >= (sizeof(k_bw_hz) / sizeof(k_bw_hz[0]))) {
    return 0;
  }
  return k_bw_hz[bw];
}

static uint8_t rfm95w_opmode_base(const rfm95w_t *radio) {
  uint8_t base = RFM95W_LONG_RANGE_MODE;
  if (radio->low_freq_band) {
    base |= RFM95W_LOW_FREQ_MODE_ON;
  }
  return base;
}

static esp_err_t rfm95w_write_fifo(const rfm95w_t *radio, const uint8_t *data,
                                   size_t len) {
  uint8_t tx[1 + RFM95W_MAX_PAYLOAD_LEN];
  tx[0] = (uint8_t)(RFM95W_REG_FIFO | RFM95W_SPI_WRITE_BIT);
  memcpy(&tx[1], data, len);

  spi_transaction_t t;
  memset(&t, 0, sizeof(t));
  t.length = (len + 1U) * 8U;
  t.tx_buffer = tx;
  return spi_device_transmit(radio->spi, &t);
}

static esp_err_t rfm95w_read_fifo(const rfm95w_t *radio, uint8_t *out,
                                  size_t len) {
  uint8_t tx[1 + RFM95W_MAX_PAYLOAD_LEN];
  uint8_t rx[1 + RFM95W_MAX_PAYLOAD_LEN];
  memset(tx, 0, len + 1U);
  tx[0] = (uint8_t)(RFM95W_REG_FIFO & RFM95W_SPI_ADDR_MASK);

  spi_transaction_t t;
  memset(&t, 0, sizeof(t));
  t.length = (len + 1U) * 8U;
  t.tx_buffer = tx;
  t.rx_buffer = rx;

  esp_err_t err = spi_device_transmit(radio->spi, &t);
  if (err != ESP_OK) {
    return err;
  }

  memcpy(out, &rx[1], len);
  return ESP_OK;
}

static esp_err_t rfm95w_hw_reset(gpio_num_t pin_reset) {
  if (pin_reset == GPIO_NUM_NC || (int)pin_reset < 0) {
    return ESP_OK;
  }

  gpio_config_t cfg = {
      .pin_bit_mask = (1ULL << (uint32_t)pin_reset),
      .mode = GPIO_MODE_OUTPUT,
      .pull_up_en = GPIO_PULLUP_DISABLE,
      .pull_down_en = GPIO_PULLDOWN_DISABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  esp_err_t err = gpio_config(&cfg);
  if (err != ESP_OK) {
    return err;
  }

  /* Datasheet SX1276 §7.2.2: RESET baixo >= 100 us, depois alto >= 5 ms. */
  gpio_set_level(pin_reset, 0);
  rfm95w_delay_ms(10);
  gpio_set_level(pin_reset, 1);
  rfm95w_delay_ms(10);
  return ESP_OK;
}

static esp_err_t rfm95w_config_dio0(gpio_num_t pin_dio0) {
  if (pin_dio0 == GPIO_NUM_NC || (int)pin_dio0 < 0) {
    return ESP_OK;
  }

  gpio_config_t cfg = {
      .pin_bit_mask = (1ULL << (uint32_t)pin_dio0),
      .mode = GPIO_MODE_INPUT,
      .pull_up_en = GPIO_PULLUP_DISABLE,
      .pull_down_en = GPIO_PULLDOWN_DISABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  return gpio_config(&cfg);
}

esp_err_t rfm95w_read_reg(const rfm95w_t *radio, uint8_t reg, uint8_t *out) {
  if (radio == NULL || radio->spi == NULL || out == NULL) {
    return ESP_ERR_INVALID_ARG;
  }

  spi_transaction_t t;
  memset(&t, 0, sizeof(t));
  t.flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA;
  t.length = 16;
  t.tx_data[0] = (uint8_t)(reg & RFM95W_SPI_ADDR_MASK);
  t.tx_data[1] = 0x00;

  esp_err_t err = spi_device_transmit(radio->spi, &t);
  if (err != ESP_OK) {
    return err;
  }

  *out = t.rx_data[1];
  return ESP_OK;
}

esp_err_t rfm95w_write_reg(const rfm95w_t *radio, uint8_t reg, uint8_t value) {
  if (radio == NULL || radio->spi == NULL) {
    return ESP_ERR_INVALID_ARG;
  }

  spi_transaction_t t;
  memset(&t, 0, sizeof(t));
  t.flags = SPI_TRANS_USE_TXDATA;
  t.length = 16;
  t.tx_data[0] = (uint8_t)(reg | RFM95W_SPI_WRITE_BIT);
  t.tx_data[1] = value;

  return spi_device_transmit(radio->spi, &t);
}

esp_err_t rfm95w_init(rfm95w_t *radio, const rfm95w_config_t *config) {
  if (radio == NULL || config == NULL || config->spi == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (config->freq_hz == 0) {
    return ESP_ERR_INVALID_ARG;
  }

  memset(radio, 0, sizeof(*radio));
  radio->spi = config->spi;
  radio->pin_reset = config->pin_reset;
  radio->pin_dio0 = config->pin_dio0;
  radio->low_freq_band = (config->freq_hz <= RFM95W_LOW_FREQ_THRESHOLD_HZ);

  /* 1. Reset de hardware (opcional) e configuração de DIO0 (opcional). */
  esp_err_t err = rfm95w_hw_reset(config->pin_reset);
  if (err != ESP_OK) {
    memset(radio, 0, sizeof(*radio));
    return err;
  }
  err = rfm95w_config_dio0(config->pin_dio0);
  if (err != ESP_OK) {
    memset(radio, 0, sizeof(*radio));
    return err;
  }

  /* 2. Verifica identidade do silício SX1276 / RFM95W (esperado 0x12). */
  uint8_t version = 0;
  err = rfm95w_read_reg(radio, RFM95W_REG_VERSION, &version);
  if (err != ESP_OK) {
    memset(radio, 0, sizeof(*radio));
    return err;
  }
  if (version != RFM95W_CHIP_VERSION) {
    ESP_LOGE(TAG,
             "RegVersion inesperado: 0x%02X (esperado 0x%02X do SX1276/RFM95W)",
             version, RFM95W_CHIP_VERSION);
    memset(radio, 0, sizeof(*radio));
    return ESP_FAIL;
  }
  ESP_LOGI(TAG, "RegVersion = 0x%02X (SX1276/RFM95W)", version);

  /* 3. Entra em Sleep para poder ativar LongRangeMode (LoRa) com segurança. */
  err = rfm95w_write_reg(radio, RFM95W_REG_OP_MODE, RFM95W_MODE_SLEEP);
  if (err != ESP_OK) {
    memset(radio, 0, sizeof(*radio));
    return err;
  }
  err = rfm95w_write_reg(radio, RFM95W_REG_OP_MODE,
                         (uint8_t)(rfm95w_opmode_base(radio) | RFM95W_MODE_SLEEP));
  if (err != ESP_OK) {
    memset(radio, 0, sizeof(*radio));
    return err;
  }
  rfm95w_delay_ms(10);

  /* 4. Passa para Standby e configura FIFO, LNA, AGC e parâmetros RF. */
  err = rfm95w_write_reg(radio, RFM95W_REG_OP_MODE,
                         (uint8_t)(rfm95w_opmode_base(radio) | RFM95W_MODE_STDBY));
  if (err != ESP_OK) {
    memset(radio, 0, sizeof(*radio));
    return err;
  }

  err = rfm95w_write_reg(radio, RFM95W_REG_FIFO_TX_BASE_ADDR, 0x00);
  if (err != ESP_OK) {
    memset(radio, 0, sizeof(*radio));
    return err;
  }
  err = rfm95w_write_reg(radio, RFM95W_REG_FIFO_RX_BASE_ADDR, 0x00);
  if (err != ESP_OK) {
    memset(radio, 0, sizeof(*radio));
    return err;
  }
  err = rfm95w_write_reg(radio, RFM95W_REG_LNA, RFM95W_LNA_MAX_BOOST);
  if (err != ESP_OK) {
    memset(radio, 0, sizeof(*radio));
    return err;
  }
  err = rfm95w_write_reg(radio, RFM95W_REG_IRQ_FLAGS_MASK, 0x00);
  if (err != ESP_OK) {
    memset(radio, 0, sizeof(*radio));
    return err;
  }
  err = rfm95w_write_reg(radio, RFM95W_REG_IRQ_FLAGS, RFM95W_IRQ_ALL);
  if (err != ESP_OK) {
    memset(radio, 0, sizeof(*radio));
    return err;
  }

  /* Marca inicializado antes de reutilizar os setters públicos. */
  radio->initialized = true;

  err = rfm95w_set_frequency(radio, config->freq_hz);
  if (err == ESP_OK) {
    err = rfm95w_set_modem_config(radio, config->bandwidth,
                                  config->spreading_factor, config->coding_rate,
                                  config->enable_crc);
  }
  if (err == ESP_OK) {
    err = rfm95w_set_preamble_length(radio, config->preamble_len);
  }
  if (err == ESP_OK) {
    err = rfm95w_set_sync_word(radio, config->sync_word);
  }
  if (err == ESP_OK) {
    err = rfm95w_set_tx_power(radio, config->tx_power_dbm);
  }

  if (err != ESP_OK) {
    memset(radio, 0, sizeof(*radio));
    return err;
  }

  ESP_LOGI(TAG,
           "LoRa pronto: %" PRIu32 " Hz | SF%u | BW=%" PRIu32
           " Hz | CR=4/%u | TX=%d dBm | Sync=0x%02X | CRC=%s",
           config->freq_hz, (unsigned)config->spreading_factor,
           rfm95w_bw_to_hz(config->bandwidth),
           (unsigned)(config->coding_rate + 4), (int)config->tx_power_dbm,
           config->sync_word, config->enable_crc ? "ON" : "OFF");

  return ESP_OK;
}

esp_err_t rfm95w_set_frequency(rfm95w_t *radio, uint32_t freq_hz) {
  if (radio == NULL || freq_hz == 0) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!radio->initialized) {
    return ESP_ERR_INVALID_STATE;
  }

  bool new_low_freq = (freq_hz <= RFM95W_LOW_FREQ_THRESHOLD_HZ);
  esp_err_t err = (new_low_freq != radio->low_freq_band)
                      ? rfm95w_set_mode_sleep(radio)
                      : rfm95w_set_mode_standby(radio);
  if (err != ESP_OK) {
    return err;
  }

  radio->freq_hz = freq_hz;
  radio->low_freq_band = new_low_freq;

  /* FRF = round(freq_hz * 2^19 / 32 MHz). */
  uint64_t frf =
      (((uint64_t)freq_hz << 19) + (RFM95W_FXOSC_HZ / 2ULL)) / RFM95W_FXOSC_HZ;

  err = rfm95w_write_reg(radio, RFM95W_REG_FRF_MSB,
                         (uint8_t)((frf >> 16) & 0xFFULL));
  if (err != ESP_OK) {
    return err;
  }
  err = rfm95w_write_reg(radio, RFM95W_REG_FRF_MID,
                         (uint8_t)((frf >> 8) & 0xFFULL));
  if (err != ESP_OK) {
    return err;
  }
  err = rfm95w_write_reg(radio, RFM95W_REG_FRF_LSB, (uint8_t)(frf & 0xFFULL));
  if (err != ESP_OK) {
    return err;
  }

  /* Retorna para Standby com LowFrequencyModeOn coerente com a banda. */
  return rfm95w_set_mode_standby(radio);
}

esp_err_t rfm95w_set_tx_power(rfm95w_t *radio, int8_t power_dbm) {
  if (radio == NULL || power_dbm < 2 || power_dbm > 20) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!radio->initialized) {
    return ESP_ERR_INVALID_STATE;
  }

  /* RFM95W roteia RF exclusivamente pelo pino PA_BOOST (RegPaConfig[7]=1). */
  uint8_t pa_dac = RFM95W_PA_DAC_DEFAULT;
  uint8_t ocp = RFM95W_OCP_100MA;
  uint8_t output_power = 0;

  if (power_dbm > 17) {
    pa_dac = RFM95W_PA_DAC_HIGH_POWER;
    ocp = RFM95W_OCP_140MA;
    output_power = (uint8_t)(power_dbm - 5); /* 18..20 dBm -> 13..15 */
  } else {
    output_power = (uint8_t)(power_dbm - 2); /* 2..17 dBm -> 0..15 */
  }

  esp_err_t err = rfm95w_write_reg(radio, RFM95W_REG_PA_DAC, pa_dac);
  if (err != ESP_OK) {
    return err;
  }
  err = rfm95w_write_reg(radio, RFM95W_REG_OCP, ocp);
  if (err != ESP_OK) {
    return err;
  }

  /* PaSelect=1 (0x80), MaxPower=7 (0x70), OutputPower[3:0]. */
  uint8_t pa_config = (uint8_t)(0x80U | 0x70U | (output_power & 0x0FU));
  return rfm95w_write_reg(radio, RFM95W_REG_PA_CONFIG, pa_config);
}

esp_err_t rfm95w_set_modem_config(rfm95w_t *radio, rfm95w_bw_t bw, uint8_t sf,
                                  rfm95w_cr_t cr, bool enable_crc) {
  if (radio == NULL || sf < 6 || sf > 12 || cr < RFM95W_CR_4_5 ||
      cr > RFM95W_CR_4_8) {
    return ESP_ERR_INVALID_ARG;
  }
  uint32_t bw_hz = rfm95w_bw_to_hz(bw);
  if (bw_hz == 0) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!radio->initialized) {
    return ESP_ERR_INVALID_STATE;
  }

  /* SF6 exige cabeçalho implícito e ajustes específicos de detecção. */
  uint8_t implicit_hdr = (sf == 6) ? 1U : 0U;
  uint8_t cfg1 = (uint8_t)((((uint8_t)bw & 0x0FU) << 4) |
                           (((uint8_t)cr & 0x07U) << 1) | implicit_hdr);

  /* Preserva SymbTimeout[9:8] (padrão 0x00) em RegModemConfig2. */
  uint8_t cfg2 =
      (uint8_t)(((sf & 0x0FU) << 4) | (enable_crc ? 0x04U : 0x00U));

  /* LowDataRateOptimize obrigatório quando Ts = (2^SF / BW) >= 16 ms.
   * Equivalente em inteiros: (1000 * 2^SF) >= (16 * bw_hz). */
  uint64_t sym_ms_num = 1000ULL << sf;
  bool ldro = (sym_ms_num >= (16ULL * (uint64_t)bw_hz));
  uint8_t cfg3 = (uint8_t)(0x04U | (ldro ? 0x08U : 0x00U)); /* AgcAutoOn=1 */

  esp_err_t err = rfm95w_write_reg(radio, RFM95W_REG_MODEM_CONFIG_1, cfg1);
  if (err != ESP_OK) {
    return err;
  }
  err = rfm95w_write_reg(radio, RFM95W_REG_MODEM_CONFIG_2, cfg2);
  if (err != ESP_OK) {
    return err;
  }
  err = rfm95w_write_reg(radio, RFM95W_REG_MODEM_CONFIG_3, cfg3);
  if (err != ESP_OK) {
    return err;
  }

  /* Ajustes de detecção do datasheet SX1276 para SF6 vs SF7..12. */
  err = rfm95w_write_reg(radio, RFM95W_REG_DETECT_OPTIMIZE,
                         (sf == 6) ? 0xC5U : 0xC3U);
  if (err != ESP_OK) {
    return err;
  }
  return rfm95w_write_reg(radio, RFM95W_REG_DETECTION_THRESHOLD,
                          (sf == 6) ? 0x0CU : 0x0AU);
}

esp_err_t rfm95w_set_preamble_length(rfm95w_t *radio, uint16_t symbols) {
  if (radio == NULL || symbols < 6) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!radio->initialized) {
    return ESP_ERR_INVALID_STATE;
  }

  esp_err_t err =
      rfm95w_write_reg(radio, RFM95W_REG_PREAMBLE_MSB, (uint8_t)(symbols >> 8));
  if (err != ESP_OK) {
    return err;
  }
  return rfm95w_write_reg(radio, RFM95W_REG_PREAMBLE_LSB,
                          (uint8_t)(symbols & 0xFFU));
}

esp_err_t rfm95w_set_sync_word(rfm95w_t *radio, uint8_t sync_word) {
  if (radio == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!radio->initialized) {
    return ESP_ERR_INVALID_STATE;
  }
  return rfm95w_write_reg(radio, RFM95W_REG_SYNC_WORD, sync_word);
}

esp_err_t rfm95w_set_mode_sleep(rfm95w_t *radio) {
  if (radio == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!radio->initialized) {
    return ESP_ERR_INVALID_STATE;
  }
  return rfm95w_write_reg(
      radio, RFM95W_REG_OP_MODE,
      (uint8_t)(rfm95w_opmode_base(radio) | RFM95W_MODE_SLEEP));
}

esp_err_t rfm95w_set_mode_standby(rfm95w_t *radio) {
  if (radio == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!radio->initialized) {
    return ESP_ERR_INVALID_STATE;
  }
  return rfm95w_write_reg(
      radio, RFM95W_REG_OP_MODE,
      (uint8_t)(rfm95w_opmode_base(radio) | RFM95W_MODE_STDBY));
}

esp_err_t rfm95w_set_mode_rx_continuous(rfm95w_t *radio) {
  if (radio == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!radio->initialized) {
    return ESP_ERR_INVALID_STATE;
  }

  esp_err_t err =
      rfm95w_write_reg(radio, RFM95W_REG_DIO_MAPPING_1, RFM95W_DIO0_RX_DONE);
  if (err != ESP_OK) {
    return err;
  }
  err = rfm95w_write_reg(radio, RFM95W_REG_IRQ_FLAGS, RFM95W_IRQ_ALL);
  if (err != ESP_OK) {
    return err;
  }
  return rfm95w_write_reg(
      radio, RFM95W_REG_OP_MODE,
      (uint8_t)(rfm95w_opmode_base(radio) | RFM95W_MODE_RX_CONTINUOUS));
}

esp_err_t rfm95w_send(rfm95w_t *radio, const uint8_t *data, size_t len,
                      uint32_t timeout_ms) {
  if (radio == NULL || data == NULL || len == 0 ||
      len > RFM95W_MAX_PAYLOAD_LEN) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!radio->initialized) {
    return ESP_ERR_INVALID_STATE;
  }

  esp_err_t err = rfm95w_set_mode_standby(radio);
  if (err != ESP_OK) {
    return err;
  }
  err = rfm95w_write_reg(radio, RFM95W_REG_DIO_MAPPING_1, RFM95W_DIO0_TX_DONE);
  if (err != ESP_OK) {
    return err;
  }
  err = rfm95w_write_reg(radio, RFM95W_REG_IRQ_FLAGS, RFM95W_IRQ_ALL);
  if (err != ESP_OK) {
    return err;
  }
  err = rfm95w_write_reg(radio, RFM95W_REG_FIFO_ADDR_PTR, 0x00);
  if (err != ESP_OK) {
    return err;
  }
  err = rfm95w_write_fifo(radio, data, len);
  if (err != ESP_OK) {
    return err;
  }
  err = rfm95w_write_reg(radio, RFM95W_REG_PAYLOAD_LENGTH, (uint8_t)len);
  if (err != ESP_OK) {
    return err;
  }
  err = rfm95w_write_reg(radio, RFM95W_REG_OP_MODE,
                         (uint8_t)(rfm95w_opmode_base(radio) | RFM95W_MODE_TX));
  if (err != ESP_OK) {
    return err;
  }

  int64_t deadline_us =
      esp_timer_get_time() + ((int64_t)timeout_ms * 1000LL);
  uint32_t poll_iter = 0;

  while (true) {
    uint8_t irq = 0;
    /* Usa DIO0 quando conectado, mas faz fallback por SPI a cada 50 ms para
     * manter robustez caso o fio de DIO0 se solte em bancada ou voo. */
    bool check_spi = (radio->pin_dio0 == GPIO_NUM_NC ||
                      (int)radio->pin_dio0 < 0 ||
                      gpio_get_level(radio->pin_dio0) != 0 ||
                      (poll_iter % 5U) == 4U);
    if (check_spi) {
      err = rfm95w_read_reg(radio, RFM95W_REG_IRQ_FLAGS, &irq);
      if (err != ESP_OK) {
        (void)rfm95w_set_mode_standby(radio);
        return err;
      }
      if ((irq & RFM95W_IRQ_TX_DONE) != 0) {
        (void)rfm95w_write_reg(radio, RFM95W_REG_IRQ_FLAGS, RFM95W_IRQ_TX_DONE);
        (void)rfm95w_set_mode_standby(radio);
        return ESP_OK;
      }
    }

    if (esp_timer_get_time() >= deadline_us) {
      ESP_LOGW(TAG, "Timeout aguardando TxDone (%" PRIu32 " ms)", timeout_ms);
      (void)rfm95w_write_reg(radio, RFM95W_REG_IRQ_FLAGS, RFM95W_IRQ_ALL);
      (void)rfm95w_set_mode_standby(radio);
      return ESP_ERR_TIMEOUT;
    }

    poll_iter++;
    rfm95w_delay_ms(RFM95W_POLL_INTERVAL_MS);
  }
}

esp_err_t rfm95w_receive(rfm95w_t *radio, rfm95w_rx_packet_t *out,
                         uint32_t timeout_ms) {
  if (radio == NULL || out == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!radio->initialized) {
    return ESP_ERR_INVALID_STATE;
  }

  /* Garante que o rádio esteja em RXCONTINUOUS sem descartar um pacote já
   * pendente caso a aplicação já tenha chamado rfm95w_set_mode_rx_continuous(). */
  uint8_t opmode = 0;
  esp_err_t err = rfm95w_read_reg(radio, RFM95W_REG_OP_MODE, &opmode);
  if (err != ESP_OK) {
    return err;
  }
  if ((opmode & 0x07U) != RFM95W_MODE_RX_CONTINUOUS) {
    err = rfm95w_set_mode_rx_continuous(radio);
    if (err != ESP_OK) {
      return err;
    }
  }

  int64_t deadline_us =
      esp_timer_get_time() + ((int64_t)timeout_ms * 1000LL);
  uint32_t poll_iter = 0;

  while (true) {
    uint8_t irq = 0;
    bool check_spi = (radio->pin_dio0 == GPIO_NUM_NC ||
                      (int)radio->pin_dio0 < 0 ||
                      gpio_get_level(radio->pin_dio0) != 0 ||
                      timeout_ms == 0 || (poll_iter % 5U) == 4U);
    if (check_spi) {
      err = rfm95w_read_reg(radio, RFM95W_REG_IRQ_FLAGS, &irq);
      if (err != ESP_OK) {
        return err;
      }

      if ((irq & RFM95W_IRQ_RX_DONE) != 0) {
        (void)rfm95w_write_reg(radio, RFM95W_REG_IRQ_FLAGS,
                               (uint8_t)(RFM95W_IRQ_RX_DONE |
                                         RFM95W_IRQ_PAYLOAD_CRC_ERROR |
                                         RFM95W_IRQ_VALID_HEADER));

        if ((irq & RFM95W_IRQ_PAYLOAD_CRC_ERROR) != 0) {
          ESP_LOGW(TAG, "Pacote descartado: erro de CRC");
          return ESP_ERR_INVALID_CRC;
        }

        uint8_t rx_bytes = 0;
        uint8_t fifo_cur = 0;
        uint8_t snr_raw = 0;
        uint8_t rssi_raw = 0;

        err = rfm95w_read_reg(radio, RFM95W_REG_RX_NB_BYTES, &rx_bytes);
        if (err == ESP_OK) {
          err = rfm95w_read_reg(radio, RFM95W_REG_FIFO_RX_CURRENT_ADDR,
                                &fifo_cur);
        }
        if (err == ESP_OK) {
          err = rfm95w_write_reg(radio, RFM95W_REG_FIFO_ADDR_PTR, fifo_cur);
        }
        if (err == ESP_OK && rx_bytes > 0) {
          err = rfm95w_read_fifo(radio, out->data, rx_bytes);
        }
        if (err == ESP_OK) {
          err = rfm95w_read_reg(radio, RFM95W_REG_PKT_SNR_VALUE, &snr_raw);
        }
        if (err == ESP_OK) {
          err = rfm95w_read_reg(radio, RFM95W_REG_PKT_RSSI_VALUE, &rssi_raw);
        }
        if (err != ESP_OK) {
          return err;
        }

        int8_t snr_signed = (int8_t)snr_raw;
        int16_t rssi_offset =
            radio->low_freq_band ? RFM95W_RSSI_OFFSET_LF : RFM95W_RSSI_OFFSET_HF;
        /* SX1276 datasheet §5.5.5: corrige RSSI quando SNR < 0. */
        int16_t rssi_dbm = (int16_t)(rssi_offset + (int16_t)rssi_raw);
        if (snr_signed < 0) {
          rssi_dbm = (int16_t)(rssi_dbm + (snr_signed / 4));
        }

        out->len = rx_bytes;
        out->snr_db = (float)snr_signed / 4.0f;
        out->rssi_dbm = rssi_dbm;
        return ESP_OK;
      }
    }

    if (timeout_ms == 0 || esp_timer_get_time() >= deadline_us) {
      return ESP_ERR_TIMEOUT;
    }

    poll_iter++;
    rfm95w_delay_ms(RFM95W_POLL_INTERVAL_MS);
  }
}
