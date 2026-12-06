/**
 * @file icm20602.h
 * @brief Driver da IMU ICM20602 (acelerômetro + giroscópio) para ESP-IDF.
 *
 * Componente I2C, no mesmo padrão do `lsm6ds3`: o driver não cria o
 * barramento — a aplicação registra o dispositivo com o driver `i2c_master`
 * do ESP-IDF e passa o handle para as funções abaixo. A interface SPI existe
 * no chip, mas não é exposta por este driver: nos designs da Serra
 * (Helike I/II e flight computer) o ICM20602 fica no barramento I2C
 * compartilhado com os demais sensores, com CS amarrado a VDDIO.
 *
 * Referência: TDK InvenSense DS-000176 Rev. 1.0 (mapa de registradores nas
 * Seções 8 e 9; temporização na Seção 10; endereço I2C na Seção 6.2).
 */
#ifndef ICM20602_H
#define ICM20602_H

#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Endereço I2C de 7 bits, selecionado pelo pino SA0 (datasheet p. 24, 48). */
#define ICM20602_I2C_ADDR_SA0_LOW 0x68
#define ICM20602_I2C_ADDR_SA0_HIGH 0x69
#define ICM20602_I2C_ADDR_DEFAULT ICM20602_I2C_ADDR_SA0_HIGH

/* Identificação do sensor (datasheet p. 48: WHO_AM_I = 0x12). */
#define ICM20602_REG_WHO_AM_I 0x75
#define ICM20602_WHO_AM_I_VALUE 0x12

/* Registradores de configuração e status (datasheet Tab. 15, p. 29-30). */
#define ICM20602_REG_SMPLRT_DIV 0x19     /* Divisor do sample rate.        */
#define ICM20602_REG_CONFIG 0x1A         /* Bit 7 deve ser zerado no init. */
#define ICM20602_REG_GYRO_CONFIG 0x1B    /* FS_SEL e FCHOICE_B.            */
#define ICM20602_REG_ACCEL_CONFIG 0x1C   /* ACCEL_FS_SEL.                  */
#define ICM20602_REG_ACCEL_CONFIG2 0x1D  /* A_DLPF_CFG do acelerômetro.    */
#define ICM20602_REG_ACCEL_INTEL_CTRL 0x69 /* OUTPUT_LIMIT (bit 1).        */
#define ICM20602_REG_PWR_MGMT_1 0x6B     /* SLEEP e CLKSEL.                */
#define ICM20602_REG_INT_STATUS 0x3A     /* DATA_RDY_INT (read-to-clear).  */

/* Base dos registradores de saída: big-endian (byte alto no endereço menor).
 * Burst recomendado: 14 bytes a partir de ACCEL_XOUT_H (p. 25-26). */
#define ICM20602_REG_ACCEL_XOUT_H 0x3B
#define ICM20602_REG_TEMP_OUT_H 0x41
#define ICM20602_REG_GYRO_XOUT_H 0x43

/* Valores de configuração aplicados por icm20602_init(). */
#define ICM20602_CONFIG 0x03    /* Bit 7 zerado; DLPF_CFG=3 (BW 41 Hz).    */
#define ICM20602_GYRO_CONFIG 0x18 /* FS_SEL=3 (±2000 dps), FCHOICE_B=00.  */
#define ICM20602_ACCEL_CONFIG 0x18 /* ACCEL_FS_SEL=3 (±16 g).             */
#define ICM20602_ACCEL_CONFIG2 0x00 /* A_DLPF_CFG=0 (BW 218 Hz).          */
#define ICM20602_PWR_MGMT_1_WAKE 0x01 /* SLEEP=0 e CLKSEL=001 (p. 46).    */
#define ICM20602_ACCEL_INTEL_CTRL 0x02 /* OUTPUT_LIMIT=1 a cada power-up. */
#define ICM20602_SMPLRT_DIV 0x00  /* 1 kHz / (1+0) = 1 kHz de ODR.        */

/* Sensibilidades típicas (datasheet Tab. 1/2, p. 9-10), por fundo de escala.
 * A conversão para unidade física é: raw / sensibilidade. */
#define ICM20602_GYRO_SENS_250DPS 131.0f  /* LSB/(dps), FS_SEL=0 */
#define ICM20602_GYRO_SENS_500DPS 65.5f   /* FS_SEL=1 */
#define ICM20602_GYRO_SENS_1000DPS 32.8f  /* FS_SEL=2 */
#define ICM20602_GYRO_SENS_2000DPS 16.4f  /* FS_SEL=3 (valor do init) */
#define ICM20602_ACCEL_SENS_2G 16384.0f   /* LSB/g, AFS_SEL=0 */
#define ICM20602_ACCEL_SENS_4G 8192.0f    /* AFS_SEL=1 */
#define ICM20602_ACCEL_SENS_8G 4096.0f    /* AFS_SEL=2 */
#define ICM20602_ACCEL_SENS_16G 2048.0f   /* AFS_SEL=3 (valor do init) */
#define ICM20602_TEMP_SENS_LSB_PER_C 326.8f
#define ICM20602_TEMP_OFFSET_C 25.0f

/* Sensibilidade do fundo de escala aplicado pelo icm20602_init(), no formato
 * usado pelo README (mg/LSB e mdps/LSB). Se mudar os registradores de escala
 * acima, atualize também estas macros. */
#define ICM20602_ACCEL_MG_PER_LSB 0.4883f  /* 1000 mg/g ÷ 2048 LSB/g     */
#define ICM20602_GYRO_MDPS_PER_LSB 60.98f  /* 1000 mdps/dps ÷ 16.4 LSB   */

/** Vetor de três eixos com a leitura crua (int16_t, como sai do sensor). */
typedef struct {
  int16_t x;
  int16_t y;
  int16_t z;
} icm20602_vec3_t;

/**
 * @brief Escreve um único registrador.
 *
 * @param dev Handle do dispositivo I2C já adicionado ao barramento.
 * @param reg Endereço do registrador.
 * @param value Valor a escrever.
 * @return ESP_OK ou erro do I2C.
 */
esp_err_t icm20602_write_reg(i2c_master_dev_handle_t dev, uint8_t reg,
                             uint8_t value);

/**
 * @brief Verifica o WHO_AM_I e configura a IMU para voo.
 *
 * Sequência do datasheet (p. 45-47): desperta o chip com CLKSEL=001
 * (exigido para performance total do giroscópio), zera o bit 7 do CONFIG
 * (default 0x80), aplica OUTPUT_LIMIT=1 (obrigatório a cada power-up para
 * não limitar a saída do acelerômetro a 0x7FFF), configura ±16 g /
 * ±2000 dps com DLPF e ODR de 1 kHz.
 *
 * @param dev Handle do dispositivo I2C já adicionado ao barramento.
 * @return ESP_OK em caso de sucesso; ESP_FAIL se o WHO_AM_I não for 0x12;
 *         ou o erro do I2C retornado pelo ESP-IDF.
 */
esp_err_t icm20602_init(i2c_master_dev_handle_t dev);

/**
 * @brief Lê a aceleração crua nos três eixos (registrador 0x3B, big-endian).
 */
esp_err_t icm20602_read_accel_raw(i2c_master_dev_handle_t dev,
                                  icm20602_vec3_t *out);

/**
 * @brief Lê as velocidades angulares cruas nos três eixos (0x43, big-endian).
 */
esp_err_t icm20602_read_gyro_raw(i2c_master_dev_handle_t dev,
                                 icm20602_vec3_t *out);

/**
 * @brief Lê a temperatura crua (registrador 0x41).
 *
 * Conversão: temperatura = raw / 326.8 + 25 (°C, datasheet p. 43).
 */
esp_err_t icm20602_read_temp_raw(i2c_master_dev_handle_t dev, int16_t *out);

/**
 * @brief Lê accel + temp + gyro em um único burst de 14 bytes (0x3B..0x48).
 *
 * O chip não tem BDU: a única garantia de coerência entre os eixos é ler os
 * pares alto/baixo na mesma transação (datasheet p. 25-26). Para telemetria,
 * prefira esta função às leituras separadas — evita "tearing" entre amostras
 * e usa ~metade do tempo de barramento.
 */
esp_err_t icm20602_read_all_raw(i2c_master_dev_handle_t dev,
                                icm20602_vec3_t *accel,
                                icm20602_vec3_t *gyro, int16_t *temp);

/**
 * @brief Estima o bias do giroscópio em repouso.
 *
 * Média @p samples leituras (não bloqueante entre elas: cada amostra é uma
 * transação curta) e devolve o offset médio em LSB. Aplique o resultado
 * subtraindo o bias de cada leitura crua, ou escreva nos registradores de
 * offset do usuário (0x13..0x18). O chip deve estar parado e já aquecido
 * (~2 min) para o melhor resultado.
 *
 * @param dev Handle do dispositivo I2C.
 * @param samples Número de amostras (> 0; 200 é um bom padrão).
 * @param bias Saída: bias médio por eixo, em LSB.
 * @return ESP_OK ou erro da última leitura.
 */
esp_err_t icm20602_calibrate_gyro(i2c_master_dev_handle_t dev,
                                  uint16_t samples, icm20602_vec3_t *bias);

#ifdef __cplusplus
}
#endif

#endif /* ICM20602_H */
