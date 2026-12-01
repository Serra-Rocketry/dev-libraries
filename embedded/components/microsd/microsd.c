#include "microsd.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"

#define MICROSD_SPI_MAX_TRANSFER_SZ 4096
#define MICROSD_MAX_OPEN_FILES 4
#define MICROSD_SEQ_MAX_INDEX 9999U
#define MICROSD_SAMPLE_LINE_BUF_SIZE 256

static const char *TAG = "microsd";

/** Verifica se @p name segue o padrão 8.3 `FLT_NNNN.CSV` (case-insensitive). */
static bool microsd_parse_seq_filename(const char *name, uint32_t *out_num) {
  const size_t prefix_len = sizeof(MICROSD_LOG_PREFIX) - 1;
  const size_t ext_len = sizeof(MICROSD_LOG_EXT) - 1;
  const size_t expected_len = prefix_len + 4 + ext_len;

  if (name == NULL || strlen(name) != expected_len) {
    return false;
  }

  for (size_t i = 0; i < prefix_len; ++i) {
    if (toupper((unsigned char)name[i]) !=
        toupper((unsigned char)MICROSD_LOG_PREFIX[i])) {
      return false;
    }
  }

  uint32_t num = 0;
  for (size_t i = 0; i < 4; ++i) {
    unsigned char ch = (unsigned char)name[prefix_len + i];
    if (!isdigit(ch)) {
      return false;
    }
    num = (num * 10U) + (uint32_t)(ch - '0');
  }

  for (size_t i = 0; i < ext_len; ++i) {
    if (toupper((unsigned char)name[prefix_len + 4 + i]) !=
        toupper((unsigned char)MICROSD_LOG_EXT[i])) {
      return false;
    }
  }

  if (num == 0 || num > MICROSD_SEQ_MAX_INDEX) {
    return false;
  }

  *out_num = num;
  return true;
}

/**
 * Encontra o próximo caminho sequencial livre (`<mount>/FLT_NNNN.CSV`).
 * Varre o diretório em uma única passagem para continuar após o maior índice
 * existente e confirma com `stat()` que o destino não existe.
 */
static esp_err_t microsd_find_next_log_path(const char *mount_point,
                                            char *out_path, size_t out_size) {
  uint32_t max_num = 0;
  DIR *dir = opendir(mount_point);
  if (dir != NULL) {
    struct dirent *ent = NULL;
    while ((ent = readdir(dir)) != NULL) {
      uint32_t n = 0;
      if (microsd_parse_seq_filename(ent->d_name, &n) && n > max_num) {
        max_num = n;
      }
    }
    closedir(dir);
  } else {
    ESP_LOGW(TAG, "Nao foi possivel listar %s (%s); sondando por stat()",
             mount_point, strerror(errno));
  }

  for (uint32_t next = max_num + 1; next <= MICROSD_SEQ_MAX_INDEX; ++next) {
    int written = snprintf(out_path, out_size, "%s/%s%04" PRIu32 "%s",
                           mount_point, MICROSD_LOG_PREFIX, next,
                           MICROSD_LOG_EXT);
    if (written < 0 || (size_t)written >= out_size) {
      return ESP_ERR_INVALID_SIZE;
    }

    struct stat st;
    if (stat(out_path, &st) != 0) {
      if (errno == ENOENT) {
        return ESP_OK;
      }
      ESP_LOGE(TAG, "Erro ao verificar %s: %s", out_path, strerror(errno));
      return ESP_FAIL;
    }
  }

  ESP_LOGE(TAG, "Limite de %u arquivos sequenciais atingido em %s",
           MICROSD_SEQ_MAX_INDEX, mount_point);
  return ESP_ERR_NO_MEM;
}

/** Escreve @p len bytes no arquivo de log, acrescentando '\n' se necessário. */
static esp_err_t microsd_write_raw_line(FILE *file, const char *data,
                                        size_t len) {
  if (len > 0 && fwrite(data, 1, len, file) != len) {
    ESP_LOGE(TAG, "Falha ao gravar no arquivo de log (%s)", strerror(errno));
    return ESP_FAIL;
  }

  if (len == 0 || data[len - 1] != '\n') {
    if (fputc('\n', file) == EOF) {
      ESP_LOGE(TAG, "Falha ao gravar quebra de linha (%s)", strerror(errno));
      return ESP_FAIL;
    }
  }

  if (ferror(file)) {
    ESP_LOGE(TAG, "Erro de fluxo detectado durante escrita no log");
    return ESP_FAIL;
  }

  return ESP_OK;
}

esp_err_t microsd_mount(microsd_t *sd, const microsd_config_t *config) {
  if (sd == NULL || config == NULL) {
    return ESP_ERR_INVALID_ARG;
  }

  if (config->pin_cs == GPIO_NUM_NC || (int)config->pin_cs < 0) {
    ESP_LOGE(TAG, "Pino CS invalido");
    return ESP_ERR_INVALID_ARG;
  }

  if (!config->spi_bus_already_initialized) {
    if (config->pin_mosi == GPIO_NUM_NC || (int)config->pin_mosi < 0 ||
        config->pin_miso == GPIO_NUM_NC || (int)config->pin_miso < 0 ||
        config->pin_clk == GPIO_NUM_NC || (int)config->pin_clk < 0) {
      ESP_LOGE(TAG, "Pinos SPI (MOSI/MISO/CLK) invalidos");
      return ESP_ERR_INVALID_ARG;
    }
  }

  const char *mount_src =
      (config->mount_point != NULL && config->mount_point[0] != '\0')
          ? config->mount_point
          : MICROSD_DEFAULT_MOUNT_POINT;

  size_t mount_len = strlen(mount_src);
  while (mount_len > 1 && mount_src[mount_len - 1] == '/') {
    mount_len--;
  }
  if (mount_src[0] != '/' || mount_len < 2 ||
      mount_len >= MICROSD_MOUNT_POINT_MAX_LEN) {
    ESP_LOGE(TAG, "Ponto de montagem invalido: '%s'", mount_src);
    return ESP_ERR_INVALID_ARG;
  }

  /* Garante estado limpo em qualquer caminho de erro (sem cartão montado). */
  memset(sd, 0, sizeof(*sd));
  memcpy(sd->mount_point, mount_src, mount_len);
  sd->mount_point[mount_len] = '\0';

  bool bus_initialized_here = false;
  if (!config->spi_bus_already_initialized) {
    spi_bus_config_t bus_cfg = {
        .mosi_io_num = config->pin_mosi,
        .miso_io_num = config->pin_miso,
        .sclk_io_num = config->pin_clk,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = MICROSD_SPI_MAX_TRANSFER_SZ,
    };

    esp_err_t bus_err =
        spi_bus_initialize(config->spi_host, &bus_cfg, SPI_DMA_CH_AUTO);
    if (bus_err != ESP_OK) {
      ESP_LOGE(TAG, "Falha ao inicializar barramento SPI (%s)",
               esp_err_to_name(bus_err));
      memset(sd, 0, sizeof(*sd));
      return bus_err;
    }
    bus_initialized_here = true;
  }

  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  host.slot = config->spi_host;
  if (config->max_freq_khz > 0) {
    host.max_freq_khz = config->max_freq_khz;
  }

  /* Sem CD/WP: funciona de forma idêntica em módulo breakout e conector SMD. */
  sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
  slot_config.gpio_cs = config->pin_cs;
  slot_config.host_id = config->spi_host;

  /* Nunca formata automaticamente para proteger logs de voos anteriores. */
  esp_vfs_fat_sdmmc_mount_config_t mount_config = {
      .format_if_mount_failed = false,
      .max_files = MICROSD_MAX_OPEN_FILES,
      .allocation_unit_size = 16 * 1024,
  };

  sdmmc_card_t *card = NULL;
  esp_err_t err = esp_vfs_fat_sdspi_mount(sd->mount_point, &host, &slot_config,
                                          &mount_config, &card);
  if (err != ESP_OK) {
    if (err == ESP_FAIL) {
      ESP_LOGW(TAG,
               "Falha ao montar FAT em %s: verifique se o cartao esta "
               "formatado em FAT32.",
               sd->mount_point);
    } else {
      ESP_LOGW(TAG,
               "Cartao MicroSD nao respondeu (%s): cartao ausente, mau "
               "contato, fiacao SPI ou falta de pull-ups de 10 kOhm.",
               esp_err_to_name(err));
    }

    if (bus_initialized_here) {
      spi_bus_free(config->spi_host);
    }
    memset(sd, 0, sizeof(*sd));
    return err;
  }

  sd->mounted = true;
  sd->bus_owned = bus_initialized_here;
  sd->spi_host = config->spi_host;
  sd->card = card;

  uint64_t total_mb =
      ((uint64_t)card->csd.capacity * (uint64_t)card->csd.sector_size) /
      (1024ULL * 1024ULL);
  ESP_LOGI(TAG,
           "Cartao montado em %s | nome: %.5s | capacidade: %" PRIu64
           " MB | clock max: %" PRIu32 " kHz",
           sd->mount_point, card->cid.name, total_mb,
           (uint32_t)card->max_freq_khz);

  return ESP_OK;
}

esp_err_t microsd_log_open(microsd_t *sd, const char *filename,
                           const char *csv_header) {
  if (sd == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!sd->mounted) {
    return ESP_ERR_INVALID_STATE;
  }
  if (sd->log_file != NULL) {
    ESP_LOGW(TAG, "Ja existe um arquivo de log aberto (%s)", sd->log_path);
    return ESP_ERR_INVALID_STATE;
  }

  char path[MICROSD_PATH_MAX_LEN] = {0};
  const char *open_mode = "w";
  bool need_header = true;

  if (filename == NULL || filename[0] == '\0') {
    esp_err_t err =
        microsd_find_next_log_path(sd->mount_point, path, sizeof(path));
    if (err != ESP_OK) {
      return err;
    }
    open_mode = "w";
    need_header = true;
  } else {
    const char *rel = filename;
    if (rel[0] == '/') {
      rel++;
    }
    size_t rel_len = strlen(rel);
    if (rel_len == 0 || rel[rel_len - 1] == '/' || strstr(rel, "..") != NULL) {
      ESP_LOGE(TAG, "Nome de arquivo invalido: '%s'", filename);
      return ESP_ERR_INVALID_ARG;
    }

    int written = snprintf(path, sizeof(path), "%s/%s", sd->mount_point, rel);
    if (written < 0 || (size_t)written >= sizeof(path)) {
      return ESP_ERR_INVALID_SIZE;
    }

    struct stat st;
    need_header = (stat(path, &st) != 0 || st.st_size == 0);
    open_mode = "a";
  }

  FILE *f = fopen(path, open_mode);
  if (f == NULL) {
    ESP_LOGE(TAG,
             "Falha ao abrir '%s' (%s). Com CONFIG_FATFS_LFN_NONE (padrao), "
             "use nomes no formato 8.3 (ex.: FLT_0001.CSV).",
             path, strerror(errno));
    return ESP_FAIL;
  }

  /* Buffer de 4 KB no heap (evita estourar a stack da task chamadora).
   * Se a alocação falhar, segue com o buffer padrão do stdio sem abortar. */
  char *buf = (char *)malloc(MICROSD_WRITE_BUF_SIZE);
  if (buf != NULL) {
    if (setvbuf(f, buf, _IOFBF, MICROSD_WRITE_BUF_SIZE) != 0) {
      free(buf);
      buf = NULL;
    }
  }

  sd->log_file = f;
  sd->io_buf = buf;
  sd->lines_written = 0;
  strncpy(sd->log_path, path, sizeof(sd->log_path) - 1);
  sd->log_path[sizeof(sd->log_path) - 1] = '\0';

  if (need_header) {
    const char *hdr = (csv_header != NULL) ? csv_header : MICROSD_CSV_HEADER;
    if (hdr[0] != '\0') {
      esp_err_t err = microsd_write_raw_line(sd->log_file, hdr, strlen(hdr));
      if (err == ESP_OK) {
        err = microsd_log_flush(sd);
      }
      if (err != ESP_OK) {
        ESP_LOGE(TAG, "Falha ao gravar cabecalho CSV em %s", sd->log_path);
        (void)microsd_log_close(sd);
        return err;
      }
    }
  }

  ESP_LOGI(TAG, "Arquivo de log aberto: %s", sd->log_path);
  return ESP_OK;
}

esp_err_t microsd_log_write_line(microsd_t *sd, const char *line) {
  if (sd == NULL || line == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!sd->mounted || sd->log_file == NULL) {
    return ESP_ERR_INVALID_STATE;
  }

  esp_err_t err = microsd_write_raw_line(sd->log_file, line, strlen(line));
  if (err != ESP_OK) {
    return err;
  }

  sd->lines_written++;
  return ESP_OK;
}

esp_err_t microsd_log_write_sample(microsd_t *sd,
                                   const microsd_flight_sample_t *sample) {
  if (sd == NULL || sample == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!sd->mounted || sd->log_file == NULL) {
    return ESP_ERR_INVALID_STATE;
  }

  char buf[MICROSD_SAMPLE_LINE_BUF_SIZE];
  int n = snprintf(buf, sizeof(buf),
                   "%" PRIu64
                   ",%.4f,%.4f,%.4f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.6f,%.6f,"
                   "%.2f,%u\n",
                   sample->timestamp_ms, (double)sample->ax_g,
                   (double)sample->ay_g, (double)sample->az_g,
                   (double)sample->gx_dps, (double)sample->gy_dps,
                   (double)sample->gz_dps, (double)sample->pressure_pa,
                   (double)sample->altitude_m, (double)sample->temp_c,
                   sample->gps_lat, sample->gps_lon, (double)sample->gps_alt_m,
                   (unsigned)sample->gps_sats);
  if (n < 0 || (size_t)n >= sizeof(buf)) {
    return ESP_ERR_INVALID_SIZE;
  }

  esp_err_t err = microsd_write_raw_line(sd->log_file, buf, (size_t)n);
  if (err != ESP_OK) {
    return err;
  }

  sd->lines_written++;
  return ESP_OK;
}

esp_err_t microsd_log_flush(microsd_t *sd) {
  if (sd == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!sd->mounted || sd->log_file == NULL) {
    return ESP_ERR_INVALID_STATE;
  }

  if (fflush(sd->log_file) != 0) {
    ESP_LOGE(TAG, "fflush falhou em %s (%s)", sd->log_path, strerror(errno));
    return ESP_FAIL;
  }

  int fd = fileno(sd->log_file);
  if (fd < 0 || fsync(fd) != 0) {
    ESP_LOGE(TAG, "fsync falhou em %s (%s)", sd->log_path, strerror(errno));
    return ESP_FAIL;
  }

  return ESP_OK;
}

esp_err_t microsd_log_close(microsd_t *sd) {
  if (sd == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (sd->log_file == NULL) {
    return ESP_OK;
  }

  esp_err_t result = ESP_OK;
  if (sd->mounted) {
    result = microsd_log_flush(sd);
  }

  if (fclose(sd->log_file) != 0 && result == ESP_OK) {
    ESP_LOGE(TAG, "fclose falhou em %s (%s)", sd->log_path, strerror(errno));
    result = ESP_FAIL;
  }

  /* O buffer do setvbuf só pode ser liberado depois de fclose(). */
  if (sd->io_buf != NULL) {
    free(sd->io_buf);
    sd->io_buf = NULL;
  }

  ESP_LOGI(TAG, "Arquivo de log fechado: %s (%" PRIu32 " amostras gravadas)",
           sd->log_path, sd->lines_written);

  sd->log_file = NULL;
  sd->log_path[0] = '\0';
  return result;
}

esp_err_t microsd_unmount(microsd_t *sd) {
  if (sd == NULL) {
    return ESP_ERR_INVALID_ARG;
  }
  if (!sd->mounted) {
    return ESP_OK;
  }

  esp_err_t first_err = ESP_OK;

  if (sd->log_file != NULL) {
    esp_err_t close_err = microsd_log_close(sd);
    if (close_err != ESP_OK && first_err == ESP_OK) {
      first_err = close_err;
    }
  }

  esp_err_t unmount_err = esp_vfs_fat_sdcard_unmount(sd->mount_point, sd->card);
  if (unmount_err != ESP_OK) {
    ESP_LOGE(TAG, "Falha ao desmontar %s (%s)", sd->mount_point,
             esp_err_to_name(unmount_err));
    if (first_err == ESP_OK) {
      first_err = unmount_err;
    }
  }

  if (sd->bus_owned) {
    esp_err_t bus_err = spi_bus_free(sd->spi_host);
    if (bus_err != ESP_OK) {
      ESP_LOGE(TAG, "Falha ao liberar barramento SPI (%s)",
               esp_err_to_name(bus_err));
      if (first_err == ESP_OK) {
        first_err = bus_err;
      }
    }
  }

  ESP_LOGI(TAG, "Cartao desmontado de %s", sd->mount_point);

  sd->mounted = false;
  sd->bus_owned = false;
  sd->card = NULL;
  sd->mount_point[0] = '\0';
  sd->lines_written = 0;

  return first_err;
}

bool microsd_is_mounted(const microsd_t *sd) {
  return (sd != NULL) && sd->mounted;
}

bool microsd_is_log_open(const microsd_t *sd) {
  return (sd != NULL) && sd->mounted && (sd->log_file != NULL);
}

const char *microsd_log_get_path(const microsd_t *sd) {
  if (sd == NULL || sd->log_file == NULL) {
    return "";
  }
  return sd->log_path;
}
