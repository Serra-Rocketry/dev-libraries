# Serra Rocketry libs

Biblioteca de drivers de sensores de telemetria para **ESP32**, organizada no
formato de **componentes do ESP-IDF** e com exemplos executáveis via
**PlatformIO**. O objetivo é isolar a lógica de cada sensor em um componente
reutilizável, deixando os exemplos responsáveis apenas por montar o barramento e
chamar a API do driver.

## Arquitetura

O projeto separa claramente **quem cria o barramento** de **quem conversa com o
sensor**:

```
┌──────────────────────────────────────────────┐
│ examples/test_lsm6ds3                         │  ← aplicação/exemplo
│  • configura pinos, clock e o barramento I2C  │
│  • registra o dispositivo no barramento       │
│  • chama a API do driver em loop              │
└───────────────────────┬───────────────────────┘
                        │ inclui lsm6ds3.h e passa o handle I2C
                        ▼
┌──────────────────────────────────────────────┐
│ components/sensor_lsm6ds3                     │  ← driver do sensor
│  • lsm6ds3_init()                             │
│  • lsm6ds3_read_accel_raw() / _gyro_raw()     │
│  • regras de negócio do sensor (WHO_AM_I,     │
│    registradores, escalas, little-endian)     │
└───────────────────────┬───────────────────────┘
                        │ usa i2c_master_transmit / _transmit_receive
                        ▼
┌──────────────────────────────────────────────┐
│ driver/i2c_master.h (ESP-IDF)                 │  ← barramento
│  i2c_new_master_bus / i2c_master_bus_add_device│
└───────────────────────┬───────────────────────┘
                        ▼
                    Sensor LSM6DS3
```

**Decisões de arquitetura**

- **O driver não cria o barramento.** O handle `i2c_master_dev_handle_t` é
  recebido como parâmetro. Isso torna o componente independente de porta I2C,
  pinos e velocidade, e fácil de testar com um barramento já existente.
- **Acesso direto ao `i2c_master` do ESP-IDF**, sem camada de abstração
  intermediária. Menos código, menos indireção e uso pleno dos recursos do
  driver oficial.
- **Um componente por sensor**, com prefixo no nome do diretório
  (`sensor_<modelo>`) e nos símbolos públicos (`lsm6ds3_*`), evitando colisão
  entre drivers.
- **Exemplos isolados**: cada exemplo é um projeto ESP-IDF completo, com seu
  próprio `CMakeLists.txt` e `platformio.ini`, e aponta para `components/` via
  `EXTRA_COMPONENT_DIRS`.

## Estrutura de diretórios

```
embedded/
├── components/                     # Componentes do ESP-IDF (bibliotecas)
│   ├── sensor_lsm6ds3/
│   │   ├── CMakeLists.txt          # idf_component_register(...)
│   │   ├── include/
│   │   │   └── lsm6ds3.h           # API pública, registradores e macros
│   │   └── lsm6ds3.c               # Implementação (I2C + regras do sensor)
│   └── microsd/
│       ├── CMakeLists.txt          # idf_component_register(...)
│       ├── include/
│       │   └── microsd.h           # API pública, formato CSV e contrato sem SD
│       └── microsd.c               # Wrapper de log de voo (SPI + FAT32)
│
├── examples/                       # Projetos de teste (validação em hardware)
│   ├── test_lsm6ds3/
│   │   ├── CMakeLists.txt          # Projeto ESP-IDF; expõe ../../components
│   │   ├── platformio.ini          # Ambiente de build/flash
│   │   └── main/
│   │       ├── CMakeLists.txt      # Registra main.c e REQUIRES o driver
│   │       └── main.c              # Monta o I2C e lê o sensor em loop
│   └── test_microsd/
│       ├── CMakeLists.txt          # Projeto ESP-IDF; expõe ../../components
│       ├── platformio.ini          # Ambiente de build/flash
│       └── main/
│           ├── CMakeLists.txt      # Registra main.c e REQUIRES microsd
│           └── main.c              # Benchmark 100 Hz, flush e teste sem SD
│
├── platformio.ini                  # Raiz reconhecida pelo PlatformIO
├── .gitignore
└── README.md
```

## Componente `sensor_lsm6ds3`

O componente encapsula tudo que é específico do LSM6DS3:

- endereço I2C (0x6A/0x6B, conforme o pino `SA0`);
- verificação de identidade via `WHO_AM_I` (aceita `0x69` do LSM6DS3 e `0x6A`
  do LSM6DS3TR-C);
- configuração do acelerômetro (`CTRL1_XL`, ±8 g @ 104 Hz) e do giroscópio
  (`CTRL2_G`, ±500 dps @ 104 Hz);
- leitura de 6 bytes por eixo e montagem little-endian;
- constantes de sensibilidade para conversão das leituras cruas.

### Fundos de escala (`CTRL1_XL` / `CTRL2_G`)

Os valores aplicados pelo `lsm6ds3_init()` ficam nas macros de `lsm6ds3.h` e
devem ser combinados com a constante de sensibilidade correspondente:

| Sensor | Macro do registrador | Valor atual | Sensibilidade |
| ------ | -------------------- | ----------- | ------------- |
| Acelerômetro | `LSM6DS3_CTRL1_XL` | `0x4C` → ±8 g @ 104 Hz | `LSM6DS3_ACCEL_MG_PER_LSB = 0.244` |
| Giroscópio | `LSM6DS3_CTRL2_G` | `0x44` → ±500 dps @ 104 Hz | `LSM6DS3_GYRO_MDPS_PER_LSB = 17.50` |

Nos dois registradores os 4 bits superiores são a ODR (taxa de saída) e os bits
`[3:2]` são o fundo de escala (`FS_*`). Exemplos de fundo de escala:

- **Acelerômetro** (`FS_XL[1:0]`): `00` = ±2 g, `10` = ±4 g, `11` = ±8 g,
  `01` = ±16 g → sensibilidades `0.061`, `0.122`, `0.244`, `0.488` mg/LSB.
- **Giroscópio** (`FS_G[1:0]`): `00` = ±245 dps, `01` = ±500 dps,
  `10` = ±1000 dps, `11` = ±2000 dps → sensibilidades `8.75`, `17.50`, `35.0`,
  `70.0` mdps/LSB.

Ao trocar o fundo de escala, **atualize também** a macro de sensibilidade, senão
a conversão para g/dps fica errada. O `CTRL3_C` usa `0x44` (BDU = 1 e
IF_INC = 1), garantindo leitura coerente dos 6 bytes de cada eixo.

O `CMakeLists.txt` do componente resolve a dependência do driver de barramento:

```cmake
idf_component_register(
    SRCS "lsm6ds3.c"
    INCLUDE_DIRS "include"
    REQUIRES driver
)
```

### API pública

| Símbolo                            | Descrição                                                                                                                 |
| ---------------------------------- | ------------------------------------------------------------------------------------------------------------------------- |
| `lsm6ds3_init(dev)`                | Verifica o `WHO_AM_I` e configura os registradores. Retorna `ESP_OK`, `ESP_FAIL` (sensor não reconhecido) ou erro de I2C. |
| `lsm6ds3_read_accel_raw(dev, out)` | Lê aceleração crua nos eixos X/Y/Z.                                                                                       |
| `lsm6ds3_read_gyro_raw(dev, out)`  | Lê velocidade angular crua nos eixos X/Y/Z.                                                                               |
| `lsm6ds3_vec3_t`                   | Struct com `int16_t x, y, z`.                                                                                             |
| `LSM6DS3_ACCEL_MG_PER_LSB`         | 0.244 mg/LSB (±8 g).                                                                                                      |
| `LSM6DS3_GYRO_MDPS_PER_LSB`        | 17.50 mdps/LSB (±500 dps).                                                                                                |
| `LSM6DS3_I2C_ADDR_SA0_LOW/HIGH`    | Endereços I2C de 7 bits.                                                                                                  |

## Componente `microsd`

Wrapper de registro de dados de voo em cartão MicroSD formatado em **FAT32**,
construído sobre o stack oficial do ESP-IDF (`esp_vfs_fat_sdspi` + `sdmmc` +
`fatfs`). O componente não acessa registradores de hardware diretamente: ele
monta o cartão por SPI, cria arquivos CSV sequenciais compatíveis com nomes
8.3 (`FLT_0001.CSV`..`FLT_9999.CSV`), gerencia buffer de escrita de 4 KB e faz
sincronização física (`fflush` + `fsync`).

### Decisão de arquitetura: barramento SPI

Ao contrário do I2C compartilhado do `sensor_lsm6ds3`, o cartão MicroSD costuma
usar um barramento SPI dedicado (e muitos módulos breakout baratos não colocam
MISO em alta impedância com CS alto). Por padrão
(`spi_bus_already_initialized = false`), `microsd_mount()` inicializa o
barramento SPI e `microsd_unmount()` (ou uma falha de montagem) o libera. Se a
PCB final compartilhar o SPI com outro periférico (ex.: rádio LoRa), basta
inicializar o barramento antes na aplicação e marcar
`spi_bus_already_initialized = true`.

### Comportamento sem cartão (degradação graciosa)

Em voo, a telemetria RF é o caminho principal — cartão ausente, sujo ou mal
encaixado **nunca** pode travar o firmware:

- `format_if_mount_failed` é fixado em `false` (o cartão deve ser formatado em
  FAT32 previamente, evitando perda acidental de logs antigos).
- Se `microsd_mount()` falhar, retorna o código de erro do ESP-IDF (ex.:
  `ESP_ERR_TIMEOUT` se ausente ou `ESP_FAIL` se não for FAT32), libera o SPI
  caso tenha sido criado por ele e mantém `mounted = false`.
- `microsd_log_open()`, `microsd_log_write_line()`,
  `microsd_log_write_sample()` e `microsd_log_flush()` retornam
  `ESP_ERR_INVALID_STATE` sem acessar o hardware quando não há cartão montado.
- `microsd_log_close()` e `microsd_unmount()` são idempotentes (`ESP_OK` mesmo
  sem cartão montado).

### Formato do CSV

O cabeçalho padrão (`MICROSD_CSV_HEADER`) documentado em
`components/microsd/include/microsd.h` possui 14 colunas na ordem fixa:

```text
timestamp_ms,ax_g,ay_g,az_g,gx_dps,gy_dps,gz_dps,pressure_pa,altitude_m,temp_c,gps_lat,gps_lon,gps_alt_m,gps_sats
```

### API pública (`microsd`)

| Símbolo | Descrição |
| ------- | --------- |
| `microsd_mount(sd, config)` | Monta o cartão FAT32 via SDSPI (inicializa o barramento SPI por padrão). |
| `microsd_log_open(sd, filename, csv_header)` | Abre o próximo `FLT_NNNN.CSV` (se `filename == NULL`) ou um arquivo nomeado e grava o cabeçalho CSV. |
| `microsd_log_write_line(sd, line)` | Escreve uma linha arbitrária de texto/CSV no log aberto. |
| `microsd_log_write_sample(sd, sample)` | Formata `microsd_flight_sample_t` na ordem de `MICROSD_CSV_HEADER` e grava no log. |
| `microsd_log_flush(sd)` | Executa `fflush()` + `fsync(fileno())` para persistir dados e metadados FAT no cartão. |
| `microsd_log_close(sd)` | Sincroniza, fecha o arquivo atual e libera o buffer de E/S (idempotente). |
| `microsd_unmount(sd)` | Fecha log aberto, desmonta com `esp_vfs_fat_sdcard_unmount()` e libera o SPI se gerenciado pelo componente. |
| `microsd_is_mounted(sd)` / `microsd_is_log_open(sd)` | Consultas de estado seguras mesmo com cartão ausente. |
| `microsd_log_get_path(sd)` | Retorna o caminho completo do log aberto (ou `""`). |

## Como compilar e gravar

Cada exemplo é compilado a partir da sua própria pasta (o PlatformIO baixa e
gerencia o toolchain e o ESP-IDF):

```bash
# Exemplo LSM6DS3
pio run -d examples/test_lsm6ds3
pio run -d examples/test_lsm6ds3 -t upload
pio device monitor -d examples/test_lsm6ds3

# Exemplo MicroSD (cartão formatado em FAT32)
pio run -d examples/test_microsd
pio run -d examples/test_microsd -t upload
pio device monitor -d examples/test_microsd
```

Antes de gravar, ajuste conforme o hardware:

- **`main/main.c`**: `I2C_MASTER_SCL_IO`, `I2C_MASTER_SDA_IO` e a frequência;
- **`platformio.ini`**: `board` (placa) e `upload_port`, se necessário;
- **endereço I2C**: use `LSM6DS3_I2C_ADDR_SA0_LOW` caso o `SA0` do sensor esteja
  ligado ao GND.

## Montagem (hardware)

Ligações mínimas do LSM6DS3 ao ESP32:

| Sensor | ESP32 (padrão do exemplo) |
| ------ | ------------------------- |
| VCC | 3,3 V |
| GND | GND (comum ao ESP32) |
| SDA | GPIO8 |
| SCL | GPIO9 |
| SA0 | define o endereço (`0x6A` = GND, `0x6B` = VCC) |

**Importante — pull-ups externos:** instale resistores de **4,7 kΩ** de SDA→3,3 V
e de SCL→3,3 V. O pull-up interno do ESP32 (~45 kΩ) é fraco e, dependendo do
módulo e do comprimento dos fios, deixa as bordas lentas e causa `I2C
transaction timeout` ou NACKs intermitentes. Muitos módulos já trazem pull-ups a
bordo (tipicamente 4,7–10 kΩ); nesse caso os externos podem ser omitidos.

Sintoma clássico de montagem: se **SDA ou SCL não ficarem em ~3,3 V em repouso**
(por exemplo uma delas em 0 V), nenhuma transação completa e a varredura não
acha nenhum endereço. O exemplo mede o nível idle das linhas no boot
(`Niveis idle: SDA=.. SCL=..`) e tem uma varredura I2C opcional
(`I2C_SCAN_ENABLED`, desligada por padrão) para ajudar nesse diagnóstico.

### MicroSD (módulo breakout ou conector SMD)

Ligações padrão no ESP32-S3 (`SPI2_HOST` / FSPI — não conflitam com o I2C em
GPIO8/GPIO9):

| MicroSD (modo SPI) | ESP32-S3 (padrão de `test_microsd`) |
| ------------------ | ----------------------------------- |
| VCC | 3,3 V *(módulos com regulador/level shifter 5 V exigem 5 V no VCC)* |
| GND | GND (comum ao ESP32) |
| CS (DAT3) | GPIO10 |
| MOSI (CMD) | GPIO11 |
| CLK (SCLK) | GPIO12 |
| MISO (DAT0) | GPIO13 |

**Módulo vs. conector SMD na PCB final:** o componente não utiliza pinos de
detecção mecânica (`CD`) nem proteção contra escrita (`WP`), operando de forma
idêntica nos dois casos. Em conectores SMD soldados direto na PCB (sem circuito
de módulo), coloque **pull-ups externos de 10 kΩ para 3,3 V** em `CS` (DAT3),
`MOSI` (CMD) e `MISO` (DAT0) e um capacitor de desacoplamento (ex.: 100 nF +
10 µF) próximo ao VCC do conector para absorver picos de corrente durante
escritas na flash do cartão. Em protoboard com jumpers longos, reduzir
`SD_MAX_FREQ_KHZ` (ex.: `4000` ou `10000` kHz) evita erros de CRC/timeout.

## Como adicionar um novo sensor

1. Crie `components/sensor_<modelo>/` com `include/<modelo>.h`,
   `<modelo>.c` e `CMakeLists.txt`.
2. Exponha uma API pública com prefixo do modelo (ex.: `bme280_init`).
3. No `idf_component_register`, liste `REQUIRES driver`.
4. Crie `examples/test_<modelo>/` copiando a estrutura de um exemplo existente e
   ajustando `REQUIRES` no `main/CMakeLists.txt`.
5. Documente os registradores, escalas e o endereço I2C no cabeçalho.

## Convenções

- Diretórios de componente em minúsculas: `sensor_lsm6ds3`, não
  `sensor_LSM6DS3`.
- Símbolos públicos prefixados com o nome do sensor (`lsm6ds3_*`).
- Um único cabeçalho público por componente, em `include/`.
- Funções retornam `esp_err_t`; a aplicação decide como tratar o erro.
- Artefatos de build (`.pio/`, `build/`, `sdkconfig.*`) não são versionados.
