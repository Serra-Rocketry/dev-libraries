/**
 * @file microsd.h
 * @brief Wrapper de log de voo em cartão MicroSD (SPI + FAT32) para ESP-IDF.
 *
 * O ESP-IDF já fornece o stack completo de cartão SD via SPI
 * (`esp_vfs_fat_sdspi` + `sdmmc` + `fatfs`). Este componente encapsula a
 * montagem, abertura de arquivo de log, escrita CSV em buffer, flush seguro
 * (`fflush` + `fsync`) e desmontagem para uso em aviônica de foguetes.
 *
 * ## Decisão de arquitetura — gerenciamento do barramento SPI
 *
 * Diferente do `sensor_lsm6ds3` (que compartilha o barramento I2C com vários
 * sensores e por isso recebe o handle pronto), o cartão MicroSD normalmente
 * opera em um barramento SPI dedicado (ex.: `SPI2_HOST`). Além disso, módulos
 * breakout baratos frequentemente não colocam MISO em alta impedância quando
 * CS está alto, inviabilizando o compartilhamento na bancada.
 *
 * Por isso, por padrão (`spi_bus_already_initialized = false`), este componente
 * inicializa o barramento SPI em `microsd_mount()` e o libera em
 * `microsd_unmount()` (ou em caso de falha na montagem). Caso a PCB final
 * compartilhe o barramento SPI com outro periférico (ex.: rádio LoRa), basta
 * inicializar o barramento antes na aplicação e definir
 * `spi_bus_already_initialized = true`.
 *
 * ## Compatibilidade entre módulo breakout e conector SMD na PCB
 *
 * O componente não depende de pinos de detecção mecânica de cartão (CD) nem de
 * proteção contra escrita (WP), utilizando `SDSPI_DEVICE_CONFIG_DEFAULT()`. A
 * presença e integridade do cartão são verificadas via protocolo SPI, mantendo
 * comportamento idêntico em módulos breakout e em conectores SMD soldados na
 * PCB. Em conectores SMD sem pull-ups a bordo, instale resistores externos de
 * 10 kΩ para 3,3 V em CS (DAT3), MOSI (CMD) e MISO (DAT0).
 *
 * ## Comportamento sem cartão (degradação graciosa)
 *
 * Em voo, a telemetria RF é o caminho principal e a ausência ou falha do cartão
 * MicroSD **nunca** deve travar o firmware:
 *
 * - O cartão deve estar previamente formatado em **FAT32**
 *   (`format_if_mount_failed` fica desabilitado para evitar apagar logs de voos
 *   anteriores em caso de mau contato).
 * - Se `microsd_mount()` falhar (cartão ausente, mal encaixado, sem pull-up ou
 *   não formatado em FAT32), retorna o erro do ESP-IDF (ex.: `ESP_ERR_TIMEOUT`
 *   ou `ESP_FAIL`), libera o barramento SPI se foi criado por ele e deixa
 *   `sd->mounted = false`. Nenhuma função chama `ESP_ERROR_CHECK()` ou `abort()`.
 * - Chamadas subsequentes a `microsd_log_open()`, `microsd_log_write_line()`,
 *   `microsd_log_write_sample()` e `microsd_log_flush()` em um contexto não
 *   montado (ou sem arquivo aberto) retornam `ESP_ERR_INVALID_STATE` sem
 *   acessar o hardware.
 * - `microsd_log_close()` e `microsd_unmount()` são idempotentes e seguros
 *   mesmo quando o cartão não está montado (retornam `ESP_OK`).
 *
 * ## Formato do CSV de voo (colunas e ordem)
 *
 * Quando `microsd_log_open()` cria um novo arquivo com `csv_header = NULL`,
 * escreve automaticamente o cabeçalho `MICROSD_CSV_HEADER`:
 *
 * ```
 * timestamp_ms,ax_g,ay_g,az_g,gx_dps,gy_dps,gz_dps,pressure_pa,altitude_m,temp_c,gps_lat,gps_lon,gps_alt_m,gps_sats
 * ```
 *
 * | #  | Coluna        | Unidade / Formato | Tipo C     | Descrição                                       |
 * | -- | ------------- | ----------------- | ---------- | ----------------------------------------------- |
 * | 1  | `timestamp_ms`| ms                | `uint64_t` | Tempo desde o boot (`esp_timer_get_time()/1000`)|
 * | 2  | `ax_g`        | g (`%.4f`)        | `float`    | Aceleração eixo X                               |
 * | 3  | `ay_g`        | g (`%.4f`)        | `float`    | Aceleração eixo Y                               |
 * | 4  | `az_g`        | g (`%.4f`)        | `float`    | Aceleração eixo Z                               |
 * | 5  | `gx_dps`      | °/s (`%.2f`)      | `float`    | Velocidade angular eixo X                       |
 * | 6  | `gy_dps`      | °/s (`%.2f`)      | `float`    | Velocidade angular eixo Y                       |
 * | 7  | `gz_dps`      | °/s (`%.2f`)      | `float`    | Velocidade angular eixo Z                       |
 * | 8  | `pressure_pa` | Pa (`%.2f`)       | `float`    | Pressão barométrica                             |
 * | 9  | `altitude_m`  | m (`%.2f`)        | `float`    | Altitude barométrica                            |
 * | 10 | `temp_c`      | °C (`%.2f`)       | `float`    | Temperatura ambiente/aviônica                   |
 * | 11 | `gps_lat`     | graus (`%.6f`)    | `double`   | Latitude GPS em graus decimais                  |
 * | 12 | `gps_lon`     | graus (`%.6f`)    | `double`   | Longitude GPS em graus decimais                 |
 * | 13 | `gps_alt_m`   | m (`%.2f`)        | `float`    | Altitude GPS                                    |
 * | 14 | `gps_sats`    | inteiro (`%u`)    | `uint8_t`  | Satélites GPS em uso (`0` = sem fix)            |
 *
 * ## Nomes de arquivo (compatibilidade FAT 8.3)
 *
 * Por padrão no ESP-IDF (`CONFIG_FATFS_LFN_NONE`), o FatFs aceita apenas nomes
 * curtos no formato 8.3 (até 8 caracteres + `.` + 3 caracteres). Quando
 * `filename = NULL`, `microsd_log_open()` gera automaticamente nomes
 * sequenciais compatíveis com 8.3 (`FLT_0001.CSV` a `FLT_9999.CSV`), sem
 * sobrescrever voos anteriores.
 */
#ifndef MICROSD_H
#define MICROSD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "driver/gpio.h"
#include "driver/spi_common.h"
#include "esp_err.h"
#include "sdmmc_cmd.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Ponto de montagem padrão no VFS do ESP-IDF. */
#define MICROSD_DEFAULT_MOUNT_POINT "/sdcard"

/* Limites de tamanho para caminhos armazenados no contexto. */
#define MICROSD_MOUNT_POINT_MAX_LEN 32
#define MICROSD_PATH_MAX_LEN 64

/* Tamanho do buffer de escrita stdio (4 KB = 8 setores de 512 B do SD).
 * Reduz transações parciais sobre SPI e melhora a vazão de escrita em voo. */
#define MICROSD_WRITE_BUF_SIZE 4096

/* Padrão de nome sequencial 8.3: FLT_0001.CSV .. FLT_9999.CSV. */
#define MICROSD_LOG_PREFIX "FLT_"
#define MICROSD_LOG_EXT ".CSV"

/* Cabeçalho CSV padrão (14 colunas), alinhado a microsd_flight_sample_t. */
#define MICROSD_CSV_HEADER                                                     \
  "timestamp_ms,ax_g,ay_g,az_g,gx_dps,gy_dps,gz_dps,"                          \
  "pressure_pa,altitude_m,temp_c,gps_lat,gps_lon,gps_alt_m,gps_sats"

/**
 * @brief Configuração de hardware e montagem do cartão MicroSD.
 *
 * Use `MICROSD_CONFIG_DEFAULT()` para inicializar com valores padrão seguros e
 * preencha os pinos SPI da sua placa.
 */
typedef struct {
  spi_host_device_t spi_host; /**< Controlador SPI (ex.: `SPI2_HOST`). */
  gpio_num_t pin_mosi; /**< GPIO MOSI/CMD (ignorado se barramento já ativo). */
  gpio_num_t pin_miso; /**< GPIO MISO/DAT0 (ignorado se barramento já ativo). */
  gpio_num_t pin_clk;  /**< GPIO SCLK/CLK (ignorado se barramento já ativo). */
  gpio_num_t pin_cs;   /**< GPIO CS/DAT3 (Chip Select do cartão). */
  const char *mount_point; /**< Ponto de montagem VFS (NULL = `"/sdcard"`). */
  int max_freq_khz; /**< Clock SPI máximo em kHz (0 = padrão 20000 kHz). */
  bool spi_bus_already_initialized; /**< `false` (padrão): o componente cria e
                                     * libera o barramento SPI. `true`: a
                                     * aplicação já inicializou um barramento
                                     * SPI compartilhado. */
} microsd_config_t;

/** Inicializador padrão para `microsd_config_t`. */
#define MICROSD_CONFIG_DEFAULT()                                               \
  {                                                                            \
      .spi_host = SPI2_HOST,                                                   \
      .pin_mosi = GPIO_NUM_NC,                                                 \
      .pin_miso = GPIO_NUM_NC,                                                 \
      .pin_clk = GPIO_NUM_NC,                                                  \
      .pin_cs = GPIO_NUM_NC,                                                   \
      .mount_point = MICROSD_DEFAULT_MOUNT_POINT,                              \
      .max_freq_khz = 0,                                                       \
      .spi_bus_already_initialized = false,                                    \
  }

/**
 * @brief Uma amostra estruturada de telemetria de voo.
 *
 * A ordem dos campos corresponde exatamente às colunas de `MICROSD_CSV_HEADER`.
 */
typedef struct {
  uint64_t timestamp_ms; /**< Tempo desde o boot em milissegundos. */
  float ax_g;            /**< Aceleração X [g]. */
  float ay_g;            /**< Aceleração Y [g]. */
  float az_g;            /**< Aceleração Z [g]. */
  float gx_dps;          /**< Giroscópio X [°/s]. */
  float gy_dps;          /**< Giroscópio Y [°/s]. */
  float gz_dps;          /**< Giroscópio Z [°/s]. */
  float pressure_pa;     /**< Pressão barométrica [Pa]. */
  float altitude_m;      /**< Altitude barométrica [m]. */
  float temp_c;          /**< Temperatura [°C]. */
  double gps_lat;        /**< Latitude GPS [graus decimais]. */
  double gps_lon;        /**< Longitude GPS [graus decimais]. */
  float gps_alt_m;       /**< Altitude GPS [m]. */
  uint8_t gps_sats;      /**< Número de satélites GPS em uso (0 = sem fix). */
} microsd_flight_sample_t;

/**
 * @brief Contexto de execução do componente MicroSD.
 *
 * Deve ser inicializado com zero (`microsd_t sd = {0};`) antes do uso. Trate os
 * campos internos como opacos e utilize as funções `microsd_*`.
 */
typedef struct {
  bool mounted;
  bool bus_owned;
  spi_host_device_t spi_host;
  sdmmc_card_t *card;
  FILE *log_file;
  char *io_buf;
  char mount_point[MICROSD_MOUNT_POINT_MAX_LEN];
  char log_path[MICROSD_PATH_MAX_LEN];
  uint32_t lines_written;
} microsd_t;

/**
 * @brief Monta o cartão MicroSD em FAT32 via SPI (`esp_vfs_fat_sdspi_mount`).
 *
 * Nunca formata automaticamente o cartão (`format_if_mount_failed = false`) e
 * nunca aborta o firmware em caso de ausência de cartão. Se a montagem falhar,
 * limpa recursos alocados (incluindo o barramento SPI, se criado por esta
 * função) e mantém `sd->mounted = false`.
 *
 * @param sd     Contexto a inicializar (não pode ser NULL).
 * @param config Parâmetros de SPI e ponto de montagem (não pode ser NULL).
 * @return `ESP_OK` em caso de sucesso; `ESP_ERR_INVALID_ARG` para argumentos
 *         inválidos; `ESP_FAIL` se o sistema de arquivos não for FAT válido; ou
 *         outro erro do ESP-IDF (ex.: `ESP_ERR_TIMEOUT` se o cartão estiver
 *         ausente ou com falha de comunicação SPI).
 */
esp_err_t microsd_mount(microsd_t *sd, const microsd_config_t *config);

/**
 * @brief Cria ou abre o arquivo de log CSV no cartão montado.
 *
 * - Se `filename == NULL` ou `""`, seleciona o próximo nome sequencial livre no
 *   formato 8.3 (`FLT_0001.CSV` .. `FLT_9999.CSV`) sem sobrescrever arquivos
 *   existentes.
 * - Se `filename != NULL`, abre `<mount_point>/<filename>` em modo append
 *   (`"a"`). Com `CONFIG_FATFS_LFN_NONE` (padrão do ESP-IDF), o nome deve
 *   respeitar o formato 8.3 (ex.: `"261201.CSV"`).
 * - Se o arquivo for novo ou vazio, escreve `csv_header` (ou
 *   `MICROSD_CSV_HEADER` se `csv_header == NULL`; passe `""` para omitir o
 *   cabeçalho) e executa flush imediato para garantir a entrada na tabela FAT.
 *
 * @param sd         Contexto já montado.
 * @param filename   Nome relativo do arquivo ou NULL para sequencial automático.
 * @param csv_header Cabeçalho CSV, NULL para `MICROSD_CSV_HEADER`, ou `""`
 *                   para não escrever cabeçalho.
 * @return `ESP_OK` em caso de sucesso; `ESP_ERR_INVALID_ARG` para parâmetros
 *         inválidos; `ESP_ERR_INVALID_STATE` se o cartão não estiver montado ou
 *         já houver um arquivo aberto; `ESP_ERR_NO_MEM` se os 9999 índices
 *         sequenciais estiverem ocupados; ou `ESP_FAIL` em erro de E/S.
 */
esp_err_t microsd_log_open(microsd_t *sd, const char *filename,
                           const char *csv_header);

/**
 * @brief Escreve uma linha de texto/CSV no arquivo de log aberto.
 *
 * Adiciona `'\n'` ao final automaticamente caso `line` não termine com `'\n'`.
 * Os dados ficam no buffer de escrita até encher 4 KB ou até uma chamada a
 * `microsd_log_flush()` / `microsd_log_close()`.
 *
 * @param sd   Contexto com cartão montado e arquivo aberto.
 * @param line Linha terminada em NUL a gravar.
 * @return `ESP_OK` em caso de sucesso; `ESP_ERR_INVALID_ARG` se `sd` ou `line`
 *         forem NULL; `ESP_ERR_INVALID_STATE` se o cartão não estiver montado
 *         ou nenhum log estiver aberto; `ESP_FAIL` em erro de escrita.
 */
esp_err_t microsd_log_write_line(microsd_t *sd, const char *line);

/**
 * @brief Formata uma amostra `microsd_flight_sample_t` em CSV e grava no log.
 *
 * As colunas seguem estritamente a ordem de `MICROSD_CSV_HEADER`.
 *
 * @param sd     Contexto com cartão montado e arquivo aberto.
 * @param sample Ponteiro para os dados da amostra.
 * @return `ESP_OK`, `ESP_ERR_INVALID_ARG`, `ESP_ERR_INVALID_STATE`,
 *         `ESP_ERR_INVALID_SIZE` ou `ESP_FAIL`.
 */
esp_err_t microsd_log_write_sample(microsd_t *sd,
                                   const microsd_flight_sample_t *sample);

/**
 * @brief Força a gravação física dos dados e metadados FAT no cartão SD.
 *
 * Executa `fflush()` (esvazia o buffer stdio para o VFS/FatFs) seguido de
 * `fsync(fileno())` (invoca `f_sync` no FatFs para atualizar os setores e a
 * entrada de diretório no cartão). Chame periodicamente durante o voo (ex.: a
 * cada 1 segundo) para limitar a perda de dados em caso de desligamento brusco
 * ou impacto.
 *
 * @param sd Contexto com cartão montado e arquivo aberto.
 * @return `ESP_OK`, `ESP_ERR_INVALID_ARG`, `ESP_ERR_INVALID_STATE` ou
 *         `ESP_FAIL` se a sincronização com o cartão falhar.
 */
esp_err_t microsd_log_flush(microsd_t *sd);

/**
 * @brief Sincroniza, fecha o arquivo de log atual e libera o buffer de E/S.
 *
 * É idempotente: se nenhum arquivo estiver aberto (ou o cartão não estiver
 * montado), retorna `ESP_OK` sem erro. Mesmo que o flush final falhe (ex.:
 * cartão removido durante o voo), o descritor e o buffer são liberados.
 *
 * @param sd Contexto MicroSD.
 * @return `ESP_OK` em caso de sucesso ou se já estiver fechado;
 *         `ESP_ERR_INVALID_ARG` se `sd` for NULL; `ESP_FAIL` se o flush ou
 *         fechamento reportou erro de E/S.
 */
esp_err_t microsd_log_close(microsd_t *sd);

/**
 * @brief Desmonta o cartão MicroSD com segurança antes de cortar alimentação.
 *
 * Se houver um arquivo de log aberto, fecha-o e sincroniza-o automaticamente
 * antes de chamar `esp_vfs_fat_sdcard_unmount()`. Libera o barramento SPI
 * somente se ele tiver sido inicializado por `microsd_mount()`. É idempotente:
 * se o cartão não estiver montado, retorna `ESP_OK`.
 *
 * @param sd Contexto MicroSD.
 * @return `ESP_OK` em caso de sucesso ou se já estiver desmontado;
 *         `ESP_ERR_INVALID_ARG` se `sd` for NULL; ou o primeiro erro retornado
 *         durante o fechamento/desmontagem.
 */
esp_err_t microsd_unmount(microsd_t *sd);

/**
 * @brief Informa se o cartão MicroSD está montado e pronto para uso.
 */
bool microsd_is_mounted(const microsd_t *sd);

/**
 * @brief Informa se há um arquivo de log aberto no momento.
 */
bool microsd_is_log_open(const microsd_t *sd);

/**
 * @brief Retorna o caminho completo do arquivo de log aberto (ou `""`).
 */
const char *microsd_log_get_path(const microsd_t *sd);

#ifdef __cplusplus
}
#endif

#endif /* MICROSD_H */
