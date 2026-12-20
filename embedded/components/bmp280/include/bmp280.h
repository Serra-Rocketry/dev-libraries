/**
 * @file bmp280.h
 * @brief Driver do barômetro Bosch BMP280 (pressão e temperatura) para ESP-IDF.
 *
 * O componente não cria o barramento I2C: a aplicação registra o barramento e
 * o dispositivo com o driver `i2c_master` do ESP-IDF e passa o handle para
 * `bmp280_init()`. Dessa forma o mesmo driver serve para qualquer porta/pinos
 * e compartilha o barramento com o IMU (ex.: `sensor_lsm6ds3`).
 *
 * ## Papel na aviônica — BMP280 vs. BMP390 (decisão de projeto)
 *
 * Na arquitetura de telemetria da Serra Rocketry, o **BMP390** é recomendado
 * como **barômetro principal** (altimetria de precisão e detecção de apogeu),
 * enquanto o **BMP280** atua como **barômetro secundário / backup** (validação
 * cruzada em voo e testes de bancada de baixo custo):
 *
 * | Parâmetro (datasheet Bosch) | BMP280 (backup)               | BMP390 (principal)              |
 * | --------------------------- | ----------------------------- | ------------------------------- |
 * | Faixa de pressão            | 300–1100 hPa                  | 300–1250 hPa                    |
 * | Acurácia relativa           | ±12 Pa (~±1,0 m)              | ±3 Pa (~±0,25 m) — 4× melhor    |
 * | Acurácia absoluta típica    | ±100 Pa                       | ±50 Pa                          |
 * | Ruído RMS típico            | ~1,3 Pa (sem filtro) / ~0,5 Pa (IIR 4) | ~0,02–0,9 Pa (conforme OSR) |
 * | Deriva térmica (TCO)        | ±1,5 Pa/K                     | ±0,6 Pa/K                       |
 * | ODR máxima                  | ~157 Hz (~26 Hz @ OSR ×16)    | 200 Hz (com FIFO de 512 bytes)  |
 *
 * ## Notas de hardware (módulo genérico GY-BMP280)
 *
 * - **Tensão:** o CI BMP280 trabalha em 1,71–3,6 V (não tolera 5 V). Confira se
 *   o seu GY-BMP280 possui regulador LDO + level shifter a bordo antes de
 *   alimentá-lo com 5 V; a variante GY-BMP280-3.3 exige estritamente 3,3 V.
 * - **Pull-ups I2C:** instale resistores externos de **4,7 kΩ** em SDA→3,3 V e
 *   SCL→3,3 V caso o módulo não os tenha a bordo.
 * - **Pino `CSB`:** deve permanecer em nível alto (3,3 V) para habilitar I2C.
 * - **Pino `SDO`:** define o endereço I2C (`0x76` em GND, `0x77` em 3,3 V).
 *
 * ## Registradores, escalas e preset padrão
 *
 * - **Chip ID (`0xD0`):** o BMP280 responde `0x58` (diferente do BME280, que
 *   possui sensor de umidade e responde `0x60`).
 * - **Reset por software (`0xE0`):** escrever `0xB6` executa reset completo;
 *   o driver aguarda o bit `im_update` (`0xF3[0]`) limpar antes de ler os
 *   24 bytes de calibração de fábrica em NVM (`0x88..0x9F`, little-endian).
 * - **Preset de `bmp280_init()`:**
 *   - `config` (`0xF5`) = `0x08`: standby `t_sb = 0,5 ms` (`000`), filtro IIR
 *     coeficiente 4 (`010`) — baixa latência na subida/apogeu com boa redução
 *     de ruído (~0,5 Pa RMS ≈ 4 cm).
 *   - `ctrl_meas` (`0xF4`) = `0x57`: `osrs_t = ×2` (17 bits, 0,0025 °C/LSB),
 *     `osrs_p = ×16` (20 bits, 0,16 Pa/LSB), modo Normal (`11`) → ~26,3 Hz.
 * - **Leitura atômica (burst read):** os 6 bytes `0xF7..0xFC` (`press_msb` a
 *   `temp_xlsb`, big-endian de 20 bits) são lidos em uma única transação I2C,
 *   acionando o shadowing interno do BMP280 (equivalente a BDU +
 *   auto-incremento) para garantir coerência entre pressão e temperatura.
 * - **Altitude relativa ao launchpad:** calculada pela equação hipsométrica
 *   `h = 44330 * (1 - (P / P0)^(1 / 5.255))`, onde `P0` deve ser capturado na
 *   base de lançamento no dia do voo via `bmp280_set_reference_pressure()` ou
 *   `bmp280_calibrate_reference_pressure()`.
 */
#ifndef BMP280_H
#define BMP280_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Endereços I2C de 7 bits, selecionados pelo pino SDO do sensor. */
#define BMP280_I2C_ADDR_SDO_LOW 0x76  /* SDO ligado ao GND (padrão GY-BMP280) */
#define BMP280_I2C_ADDR_SDO_HIGH 0x77 /* SDO ligado ao VDDIO (3,3 V)          */
#define BMP280_I2C_ADDR_DEFAULT BMP280_I2C_ADDR_SDO_LOW

/* Identificação do sensor (registrador 0xD0). */
#define BMP280_REG_ID 0xD0
#define BMP280_CHIP_ID 0x58    /* BMP280 (pressão + temperatura)          */
#define BMP280_CHIP_ID_BME 0x60 /* BME280 (possui umidade — rejeitado)    */

/* Reset por software (registrador 0xE0). */
#define BMP280_REG_RESET 0xE0
#define BMP280_SOFT_RESET_CMD 0xB6

/* Bloco de calibração de fábrica em NVM (24 bytes: 0x88..0x9F, little-endian).
 * Contém dig_T1..dig_T3 (6 bytes) seguidos de dig_P1..dig_P9 (18 bytes). */
#define BMP280_REG_CALIB_START 0x88
#define BMP280_CALIB_DATA_LEN 24

/* Registradores de status e controle. */
#define BMP280_REG_STATUS 0xF3    /* Bit 3: measuring, Bit 0: im_update.   */
#define BMP280_REG_CTRL_MEAS 0xF4 /* osrs_t[7:5], osrs_p[4:2], mode[1:0].  */
#define BMP280_REG_CONFIG 0xF5    /* t_sb[7:5], filter[4:2], spi3w_en[0].  */

/* Base do bloco de saída (6 bytes: 0xF7..0xFC, big-endian, 20 bits cada).
 * 0xF7..0xF9: press_msb, press_lsb, press_xlsb[7:4]
 * 0xFA..0xFC: temp_msb,  temp_lsb,  temp_xlsb[7:4] */
#define BMP280_REG_DATA_START 0xF7
#define BMP280_DATA_LEN 6

/* Bits do registrador STATUS (0xF3). */
#define BMP280_STATUS_MEASURING (1U << 3)
#define BMP280_STATUS_IM_UPDATE (1U << 0)

/* Campos de oversampling (osrs_t e osrs_p em ctrl_meas). */
#define BMP280_OSRS_SKIP 0x00U
#define BMP280_OSRS_X1 0x01U  /* 16 bits */
#define BMP280_OSRS_X2 0x02U  /* 17 bits */
#define BMP280_OSRS_X4 0x03U  /* 18 bits */
#define BMP280_OSRS_X8 0x04U  /* 19 bits */
#define BMP280_OSRS_X16 0x05U /* 20 bits (resolução 0,16 Pa) */

/* Modos de operação (mode[1:0] em ctrl_meas). */
#define BMP280_MODE_SLEEP 0x00U
#define BMP280_MODE_FORCED 0x01U
#define BMP280_MODE_NORMAL 0x03U

/* Standby time no modo Normal (t_sb[7:5] em config). */
#define BMP280_STANDBY_0_5_MS 0x00U
#define BMP280_STANDBY_62_5_MS 0x01U
#define BMP280_STANDBY_125_MS 0x02U
#define BMP280_STANDBY_250_MS 0x03U
#define BMP280_STANDBY_500_MS 0x04U
#define BMP280_STANDBY_1000_MS 0x05U
#define BMP280_STANDBY_2000_MS 0x06U
#define BMP280_STANDBY_4000_MS 0x07U

/* Coeficiente do filtro IIR interno (filter[4:2] em config). */
#define BMP280_FILTER_OFF 0x00U
#define BMP280_FILTER_2 0x01U
#define BMP280_FILTER_4 0x02U
#define BMP280_FILTER_8 0x03U
#define BMP280_FILTER_16 0x04U

/* Macros auxiliares para montar os registradores config e ctrl_meas. */
#define BMP280_MAKE_CTRL_MEAS(osrs_t, osrs_p, mode)                            \
  ((uint8_t)((((osrs_t) & 0x07U) << 5) | (((osrs_p) & 0x07U) << 2) |           \
             ((mode) & 0x03U)))
#define BMP280_MAKE_CONFIG(t_sb, filter)                                       \
  ((uint8_t)((((t_sb) & 0x07U) << 5) | (((filter) & 0x07U) << 2)))

/* Configuração padrão aplicada por bmp280_init():
 *   config    = 0x08 -> standby 0,5 ms, filtro IIR = 4, SPI 3-wire = 0
 *   ctrl_meas = 0x57 -> osrs_t = ×2, osrs_p = ×16, modo Normal (~26,3 Hz) */
#define BMP280_CONFIG_DEFAULT                                                  \
  BMP280_MAKE_CONFIG(BMP280_STANDBY_0_5_MS, BMP280_FILTER_4)
#define BMP280_CTRL_MEAS_DEFAULT                                               \
  BMP280_MAKE_CTRL_MEAS(BMP280_OSRS_X2, BMP280_OSRS_X16, BMP280_MODE_NORMAL)

/* Pressão atmosférica padrão ao nível do mar (ISA), usada como referência
 * inicial até a calibração no launchpad. */
#define BMP280_SEA_LEVEL_PRESSURE_PA 101325.0f

/**
 * @brief Coeficientes de calibração de fábrica lidos da NVM (`0x88..0x9F`).
 */
typedef struct {
  uint16_t dig_T1;
  int16_t dig_T2;
  int16_t dig_T3;
  uint16_t dig_P1;
  int16_t dig_P2;
  int16_t dig_P3;
  int16_t dig_P4;
  int16_t dig_P5;
  int16_t dig_P6;
  int16_t dig_P7;
  int16_t dig_P8;
  int16_t dig_P9;
} bmp280_calib_t;

/**
 * @brief Leituras cruas de 20 bits (ADC não compensado) de pressão e
 * temperatura.
 */
typedef struct {
  int32_t press; /**< ADC bruto de pressão (20 bits, 0xF7..0xF9).     */
  int32_t temp;  /**< ADC bruto de temperatura (20 bits, 0xFA..0xFC). */
} bmp280_raw_t;

/**
 * @brief Leitura compensada completa de um ciclo de medição.
 */
typedef struct {
  float pressure_pa; /**< Pressão barométrica compensada [Pa].              */
  float temp_c;      /**< Temperatura compensada [°C].                      */
  float altitude_m;  /**< Altitude relativa à pressão de referência [m].    */
} bmp280_data_t;

/**
 * @brief Contexto de execução do driver BMP280.
 *
 * Guarda o handle I2C fornecido pela aplicação, os coeficientes NVM lidos em
 * `bmp280_init()` e a pressão de referência do launchpad. Permite múltiplos
 * sensores BMP280 simultâneos (ex.: `0x76` e `0x77`) sem estado global.
 */
typedef struct {
  i2c_master_dev_handle_t dev;
  bmp280_calib_t calib;
  float ref_pressure_pa;
  bool initialized;
} bmp280_t;

/**
 * @brief Escreve um único registrador do BMP280 via I2C.
 *
 * Atenção: conforme o datasheet Bosch, alterações no registrador `config`
 * (`0xF5`) só são garantidas em modo Sleep (`BMP280_MODE_SLEEP`).
 */
esp_err_t bmp280_write_reg(i2c_master_dev_handle_t dev, uint8_t reg,
                           uint8_t value);

/**
 * @brief Valida o Chip ID (`0x58`), executa soft reset, lê a calibração NVM e
 *        aplica a configuração padrão de voo.
 *
 * A pressão de referência é inicializada com `BMP280_SEA_LEVEL_PRESSURE_PA`
 * (`101325.0 Pa`). Antes do lançamento, capture a pressão local no launchpad
 * com `bmp280_set_reference_pressure()` ou
 * `bmp280_calibrate_reference_pressure()`.
 *
 * @param bmp Contexto do driver a inicializar (não pode ser NULL).
 * @param dev Handle do dispositivo I2C já adicionado ao barramento.
 * @return `ESP_OK` em caso de sucesso; `ESP_ERR_INVALID_ARG` para ponteiros
 *         nulos; `ESP_FAIL` se o Chip ID não for `0x58` (ex.: `0x60` do
 *         BME280) ou se a NVM estiver inválida; `ESP_ERR_TIMEOUT` se `im_update`
 *         não concluir; ou o erro de I2C retornado pelo ESP-IDF.
 */
esp_err_t bmp280_init(bmp280_t *bmp, i2c_master_dev_handle_t dev);

/**
 * @brief Lê em burst (6 bytes, `0xF7..0xFC`) os valores brutos de pressão e
 *        temperatura (20 bits cada).
 *
 * O burst read aciona o shadowing interno do BMP280, garantindo que pressão e
 * temperatura venham do mesmo ciclo de conversão.
 */
esp_err_t bmp280_read_raw(const bmp280_t *bmp, bmp280_raw_t *out);

/**
 * @brief Aplica as fórmulas oficiais de compensação do datasheet Bosch
 *        (temperatura em 32 bits e pressão em 64 bits Q24.8).
 *
 * Função pura (não acessa I2C): útil para testes unitários com o vetor de
 * validação do datasheet (`dig_T1..3`, `dig_P1..9`, `adc_T = 519888`,
 * `adc_P = 415148` → `25,08 °C` e `100653,22 Pa`).
 *
 * @param calib      Coeficientes NVM do sensor.
 * @param raw        Valores brutos de 20 bits (temperatura é sempre necessária
 *                   para gerar `t_fine` na compensação da pressão).
 * @param out_temp_c Saída de temperatura em °C (pode ser NULL).
 * @param out_pa     Saída de pressão em Pa (pode ser NULL).
 * @return `ESP_OK`, `ESP_ERR_INVALID_ARG`, `ESP_ERR_INVALID_STATE` (divisão
 *         por zero evitada) ou `ESP_ERR_INVALID_RESPONSE` (pressão negativa).
 */
esp_err_t bmp280_compensate(const bmp280_calib_t *calib,
                            const bmp280_raw_t *raw, float *out_temp_c,
                            float *out_pa);

/**
 * @brief Lê pressão [Pa], temperatura [°C] e altitude relativa [m] em um único
 *        burst read I2C.
 */
esp_err_t bmp280_read(bmp280_t *bmp, bmp280_data_t *out);

/**
 * @brief Lê a pressão barométrica compensada em Pascal [Pa].
 */
esp_err_t bmp280_read_pa(bmp280_t *bmp, float *out_pa);

/**
 * @brief Lê a temperatura compensada em graus Celsius [°C].
 */
esp_err_t bmp280_read_temp_c(bmp280_t *bmp, float *out_temp_c);

/**
 * @brief Lê a altitude em metros [m] relativa à pressão de referência atual.
 */
esp_err_t bmp280_read_altitude_m(bmp280_t *bmp, float *out_altitude_m);

/**
 * @brief Define a pressão de referência (`P0`, em Pa) para o cálculo de
 *        altitude (ex.: pressão medida no launchpad no dia do voo).
 *
 * @param bmp    Contexto inicializado.
 * @param ref_pa Pressão de referência em Pa (deve ser > 0).
 * @return `ESP_OK`, `ESP_ERR_INVALID_ARG` ou `ESP_ERR_INVALID_STATE`.
 */
esp_err_t bmp280_set_reference_pressure(bmp280_t *bmp, float ref_pa);

/**
 * @brief Captura a média de @p samples leituras de pressão no launchpad e a
 *        define como nova pressão de referência (`0 m AGL`).
 *
 * @param bmp        Contexto inicializado.
 * @param samples    Quantidade de amostras para média (ex.: 20; deve ser >= 1).
 * @param out_ref_pa Se não NULL, recebe a pressão de referência calculada [Pa].
 */
esp_err_t bmp280_calibrate_reference_pressure(bmp280_t *bmp, size_t samples,
                                              float *out_ref_pa);

/**
 * @brief Converte pressão barométrica em altitude [m] usando a fórmula
 *        hipsométrica padrão: `44330 * (1 - (P / P0)^(1 / 5.255))`.
 *
 * Retorna `0.0f` caso `pressure_pa <= 0` ou `ref_pressure_pa <= 0`.
 */
float bmp280_pressure_to_altitude_m(float pressure_pa, float ref_pressure_pa);

#ifdef __cplusplus
}
#endif

#endif /* BMP280_H */
