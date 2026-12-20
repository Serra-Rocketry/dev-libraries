/**
 * @file rfm95w.h
 * @brief Driver do transceptor LoRa HopeRF RFM95W (Semtech SX1276) para
 *        ESP-IDF, compatível com a placa adaptadora PLACALORA (915 MHz + SMA).
 *
 * Seguindo o padrão arquitetural de `sensor_lsm6ds3` e `bmp280`, o componente
 * **não cria o barramento SPI**: a aplicação inicializa o barramento com
 * `spi_bus_initialize()` e registra o rádio com `spi_bus_add_device()` (SPI
 * modo 0, `address_bits = 0`, `command_bits = 0`, até 10 MHz) passando o
 * handle `spi_device_handle_t` em `rfm95w_init()`.
 *
 * ## Pinagem da placa adaptadora `PLACALORA` (`kicad/symbols/PLACALORA.kicad_sym`)
 *
 * | Header J1 | Sinal | Header J2 | Sinal |
 * | --------- | ----- | --------- | ----- |
 * | 1         | ANT*  | 9         | GND   |
 * | 2         | GND   | 10        | DIO5  |
 * | 3         | DIO3  | 11        | RESET |
 * | 4         | DIO4  | 12        | NSS   |
 * | 5         | VCC (3,3 V) | 13  | SCK   |
 * | 6         | DIO0  | 14        | MOSI  |
 * | 7         | DIO1  | 15        | MISO  |
 * | 8         | DIO2  | 16        | GND   |
 *
 * - *Na `placalora rev 1` (ver `kicad/README.md`), o pino `ANT` (J1.1) não tem
 *   trilha na PCB: a saída RF do RFM95W vai diretamente ao conector SMA
 *   (pinos 17 `SMA_ANT` e 18 `SMA_GND`).
 * - **AVISO DE RF:** nunca transmita (`rfm95w_send()`) sem uma antena de
 *   915 MHz conectada ao SMA da PLACALORA (ou carga casada de 50 Ω), sob risco
 *   de danificar o amplificador de potência (`PA_BOOST`).
 * - **Tensão:** o RFM95W opera em **1,8–3,7 V** (típico **3,3 V**, lógica de
 *   3,3 V — não tolera 5 V). Em +20 dBm o pico de corrente chega a ~120 mA;
 *   garanta alimentação de 3,3 V com boa capacitância de desacoplamento.
 *
 * ## Registradores e configurações padrão (`rfm95w_init`)
 *
 * - **Identificação (`RegVersion`, `0x42`):** o SX1276/RFM95W responde `0x12`.
 * - **Frequência padrão:** `915 MHz` (faixa ISM Brasil / ANATEL 902–928 MHz,
 *   `LowFrequencyModeOn = 0` no bit 3 de `RegOpMode`).
 * - **Potência de saída:** o RFM95W conecta sua saída RF exclusivamente ao
 *   pino `PA_BOOST` (`RegPaConfig[7] = 1`). Suporta **2 a 20 dBm**:
 *   - 2–17 dBm: `RegPaDac = 0x84`, `RegOcp = 0x2B` (100 mA);
 *   - 18–20 dBm: `RegPaDac = 0x87` (boost +20 dBm), `RegOcp = 0x31` (140 mA).
 * - **Modem padrão:** `BW = 125 kHz`, `SF = 7`, `CR = 4/5`, header explícito,
 *   CRC habilitado, preâmbulo de 8 símbolos, `SyncWord = 0x12` (rede privada;
 *   use `0x34` apenas para LoRaWAN público) e `AgcAutoOn = 1`.
 * - **`LowDataRateOptimize`:** habilitado automaticamente em `RegModemConfig3`
 *   sempre que a duração de símbolo `Ts = 2^SF / BW >= 16 ms` (ex.: SF11/SF12
 *   em 125 kHz), conforme exigência do datasheet Semtech SX1276.
 */
#ifndef RFM95W_H
#define RFM95W_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Mapa de registradores SX1276 / RFM95W em modo LoRa. */
#define RFM95W_REG_FIFO 0x00
#define RFM95W_REG_OP_MODE 0x01
#define RFM95W_REG_FRF_MSB 0x06
#define RFM95W_REG_FRF_MID 0x07
#define RFM95W_REG_FRF_LSB 0x08
#define RFM95W_REG_PA_CONFIG 0x09
#define RFM95W_REG_OCP 0x0B
#define RFM95W_REG_LNA 0x0C
#define RFM95W_REG_FIFO_ADDR_PTR 0x0D
#define RFM95W_REG_FIFO_TX_BASE_ADDR 0x0E
#define RFM95W_REG_FIFO_RX_BASE_ADDR 0x0F
#define RFM95W_REG_FIFO_RX_CURRENT_ADDR 0x10
#define RFM95W_REG_IRQ_FLAGS_MASK 0x11
#define RFM95W_REG_IRQ_FLAGS 0x12
#define RFM95W_REG_RX_NB_BYTES 0x13
#define RFM95W_REG_PKT_SNR_VALUE 0x19
#define RFM95W_REG_PKT_RSSI_VALUE 0x1A
#define RFM95W_REG_MODEM_CONFIG_1 0x1D
#define RFM95W_REG_MODEM_CONFIG_2 0x1E
#define RFM95W_REG_PREAMBLE_MSB 0x20
#define RFM95W_REG_PREAMBLE_LSB 0x21
#define RFM95W_REG_PAYLOAD_LENGTH 0x22
#define RFM95W_REG_MODEM_CONFIG_3 0x26
#define RFM95W_REG_DETECT_OPTIMIZE 0x31
#define RFM95W_REG_DETECTION_THRESHOLD 0x37
#define RFM95W_REG_SYNC_WORD 0x39
#define RFM95W_REG_DIO_MAPPING_1 0x40
#define RFM95W_REG_VERSION 0x42
#define RFM95W_REG_PA_DAC 0x4D

/* Versão esperada do silício SX1276 / RFM95W em RegVersion (0x42). */
#define RFM95W_CHIP_VERSION 0x12

/* Bits de RegOpMode (0x01). */
#define RFM95W_LONG_RANGE_MODE 0x80U
#define RFM95W_LOW_FREQ_MODE_ON 0x08U
#define RFM95W_MODE_SLEEP 0x00U
#define RFM95W_MODE_STDBY 0x01U
#define RFM95W_MODE_TX 0x03U
#define RFM95W_MODE_RX_CONTINUOUS 0x05U
#define RFM95W_MODE_RX_SINGLE 0x06U

/* Flags de interrupção em RegIrqFlags (0x12). */
#define RFM95W_IRQ_RX_TIMEOUT 0x80U
#define RFM95W_IRQ_RX_DONE 0x40U
#define RFM95W_IRQ_PAYLOAD_CRC_ERROR 0x20U
#define RFM95W_IRQ_VALID_HEADER 0x10U
#define RFM95W_IRQ_TX_DONE 0x08U
#define RFM95W_IRQ_CAD_DONE 0x04U
#define RFM95W_IRQ_FHSS_CHANGE_CH 0x02U
#define RFM95W_IRQ_CAD_DETECTED 0x01U
#define RFM95W_IRQ_ALL 0xFFU

/* Valores típicos de SyncWord (RegSyncWord, 0x39). */
#define RFM95W_SYNC_WORD_PRIVATE 0x12U /* Telemetria própria (padrão) */
#define RFM95W_SYNC_WORD_LORAWAN 0x34U /* Redes públicas LoRaWAN      */

/* Limites do rádio. */
#define RFM95W_MAX_PAYLOAD_LEN 255
#define RFM95W_DEFAULT_FREQ_HZ 915000000U
#define RFM95W_DEFAULT_TX_POWER_DBM 17
#define RFM95W_DEFAULT_SF 7
#define RFM95W_DEFAULT_PREAMBLE_LEN 8

/** Larguras de banda LoRa suportadas (`RegModemConfig1[7:4]`). */
typedef enum {
  RFM95W_BW_7_8_KHZ = 0,
  RFM95W_BW_10_4_KHZ = 1,
  RFM95W_BW_15_6_KHZ = 2,
  RFM95W_BW_20_8_KHZ = 3,
  RFM95W_BW_31_25_KHZ = 4,
  RFM95W_BW_41_7_KHZ = 5,
  RFM95W_BW_62_5_KHZ = 6,
  RFM95W_BW_125_KHZ = 7,
  RFM95W_BW_250_KHZ = 8,
  RFM95W_BW_500_KHZ = 9,
} rfm95w_bw_t;

/** Taxas de codificação de erro LoRa (`RegModemConfig1[3:1]`). */
typedef enum {
  RFM95W_CR_4_5 = 1,
  RFM95W_CR_4_6 = 2,
  RFM95W_CR_4_7 = 3,
  RFM95W_CR_4_8 = 4,
} rfm95w_cr_t;

/**
 * @brief Configuração de inicialização do transceptor RFM95W.
 *
 * Use `RFM95W_CONFIG_DEFAULT()` e atribua o `spi` (criado pela aplicação via
 * `spi_bus_add_device()`) e os pinos auxiliares (`pin_reset`, `pin_dio0`).
 */
typedef struct {
  spi_device_handle_t spi; /**< Handle SPI já registrado pela aplicação. */
  gpio_num_t pin_reset;    /**< Pino RESET (PLACALORA pino 11; ou GPIO_NUM_NC). */
  gpio_num_t pin_dio0;     /**< Pino DIO0 (PLACALORA pino 6; ou GPIO_NUM_NC). */
  uint32_t freq_hz;        /**< Frequência RF em Hz (padrão 915000000). */
  int8_t tx_power_dbm;     /**< Potência TX via PA_BOOST: 2..20 dBm. */
  rfm95w_bw_t bandwidth;   /**< Largura de banda LoRa (padrão 125 kHz). */
  uint8_t spreading_factor; /**< Spreading Factor: 6..12 (padrão 7). */
  rfm95w_cr_t coding_rate; /**< Coding Rate: 4/5..4/8 (padrão 4/5). */
  uint16_t preamble_len;   /**< Comprimento do preâmbulo em símbolos (6..65535). */
  uint8_t sync_word;       /**< Sync word (0x12 privado, 0x34 LoRaWAN). */
  bool enable_crc;         /**< Habilita CRC de hardware no payload. */
} rfm95w_config_t;

/** Inicializador padrão para 915 MHz (telemetria privada Serra Rocketry). */
#define RFM95W_CONFIG_DEFAULT()                                                \
  {                                                                            \
      .spi = NULL,                                                             \
      .pin_reset = GPIO_NUM_NC,                                                \
      .pin_dio0 = GPIO_NUM_NC,                                                 \
      .freq_hz = RFM95W_DEFAULT_FREQ_HZ,                                       \
      .tx_power_dbm = RFM95W_DEFAULT_TX_POWER_DBM,                             \
      .bandwidth = RFM95W_BW_125_KHZ,                                          \
      .spreading_factor = RFM95W_DEFAULT_SF,                                   \
      .coding_rate = RFM95W_CR_4_5,                                            \
      .preamble_len = RFM95W_DEFAULT_PREAMBLE_LEN,                             \
      .sync_word = RFM95W_SYNC_WORD_PRIVATE,                                   \
      .enable_crc = true,                                                      \
  }

/**
 * @brief Pacote LoRa recebido com métricas de enlace (RSSI e SNR).
 */
typedef struct {
  uint8_t data[RFM95W_MAX_PAYLOAD_LEN];
  size_t len;     /**< Número de bytes recebidos (0..255). */
  int16_t rssi_dbm; /**< RSSI estimado do pacote [dBm]. */
  float snr_db;   /**< Relação sinal-ruído do pacote [dB]. */
} rfm95w_rx_packet_t;

/**
 * @brief Contexto de execução do driver RFM95W.
 */
typedef struct {
  spi_device_handle_t spi;
  gpio_num_t pin_reset;
  gpio_num_t pin_dio0;
  uint32_t freq_hz;
  bool low_freq_band;
  bool initialized;
} rfm95w_t;

/**
 * @brief Lê um único registrador do RFM95W via SPI.
 */
esp_err_t rfm95w_read_reg(const rfm95w_t *radio, uint8_t reg, uint8_t *out);

/**
 * @brief Escreve um único registrador do RFM95W via SPI.
 */
esp_err_t rfm95w_write_reg(const rfm95w_t *radio, uint8_t reg, uint8_t value);

/**
 * @brief Reinicia o módulo (se `pin_reset != GPIO_NUM_NC`), valida
 *        `RegVersion == 0x12`, ativa o modo LoRa e aplica a configuração RF.
 *
 * Ao concluir com sucesso, deixa o rádio em modo Standby pronto para TX ou RX.
 */
esp_err_t rfm95w_init(rfm95w_t *radio, const rfm95w_config_t *config);

/**
 * @brief Configura a frequência da portadora em Hz (ex.: `915000000`).
 */
esp_err_t rfm95w_set_frequency(rfm95w_t *radio, uint32_t freq_hz);

/**
 * @brief Configura a potência de transmissão via `PA_BOOST` (`2..20 dBm`).
 *
 * Para 18–20 dBm ativa automaticamente o boost em `RegPaDac` (`0x87`) e ajusta
 * a proteção de sobrecorrente `RegOcp` para 140 mA.
 */
esp_err_t rfm95w_set_tx_power(rfm95w_t *radio, int8_t power_dbm);

/**
 * @brief Configura largura de banda, spreading factor (`6..12`), coding rate e
 *        CRC, ajustando `LowDataRateOptimize` automaticamente.
 */
esp_err_t rfm95w_set_modem_config(rfm95w_t *radio, rfm95w_bw_t bw, uint8_t sf,
                                  rfm95w_cr_t cr, bool enable_crc);

/**
 * @brief Define o comprimento do preâmbulo em símbolos (`6..65535`).
 */
esp_err_t rfm95w_set_preamble_length(rfm95w_t *radio, uint16_t symbols);

/**
 * @brief Define o Sync Word LoRa (`0x12` privado, `0x34` LoRaWAN).
 */
esp_err_t rfm95w_set_sync_word(rfm95w_t *radio, uint8_t sync_word);

/**
 * @brief Coloca o transceptor em modo Sleep (menor consumo; permite trocar
 *        LongRangeMode).
 */
esp_err_t rfm95w_set_mode_sleep(rfm95w_t *radio);

/**
 * @brief Coloca o transceptor em modo Standby (oscilador ativo, pronto para
 *        carregar FIFO ou mudar parâmetros).
 */
esp_err_t rfm95w_set_mode_standby(rfm95w_t *radio);

/**
 * @brief Coloca o transceptor em recepção contínua (`RXCONTINUOUS`) com
 *        `DIO0` mapeado para `RxDone`.
 */
esp_err_t rfm95w_set_mode_rx_continuous(rfm95w_t *radio);

/**
 * @brief Transmite um pacote LoRa de `1..255` bytes e aguarda `TxDone`.
 *
 * Ao finalizar (sucesso ou timeout), retorna o rádio para Standby.
 *
 * @param radio      Contexto inicializado.
 * @param data       Buffer de payload (1..255 bytes).
 * @param len        Tamanho do payload em bytes.
 * @param timeout_ms Tempo máximo de espera por `TxDone` (ex.: `2000` ms).
 * @return `ESP_OK` se enviado; `ESP_ERR_TIMEOUT` se `TxDone` não ocorrer no
 *         prazo; `ESP_ERR_INVALID_ARG` / `ESP_ERR_INVALID_STATE`; ou erro SPI.
 */
esp_err_t rfm95w_send(rfm95w_t *radio, const uint8_t *data, size_t len,
                      uint32_t timeout_ms);

/**
 * @brief Aguarda e lê um pacote LoRa em recepção contínua.
 *
 * Se `timeout_ms == 0`, realiza apenas uma verificação não-bloqueante (útil em
 * laços de telemetria). Em caso de erro de CRC, limpa as flags e retorna
 * `ESP_ERR_INVALID_CRC`.
 *
 * @param radio      Contexto inicializado.
 * @param out        Estrutura preenchida com payload, tamanho, RSSI e SNR.
 * @param timeout_ms Tempo máximo de espera em ms (`0` = não-bloqueante).
 * @return `ESP_OK` quando um pacote válido é lido; `ESP_ERR_TIMEOUT` se nenhum
 *         pacote chegou dentro do prazo; `ESP_ERR_INVALID_CRC` se o CRC falhar;
 *         ou erro SPI.
 */
esp_err_t rfm95w_receive(rfm95w_t *radio, rfm95w_rx_packet_t *out,
                         uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* RFM95W_H */
