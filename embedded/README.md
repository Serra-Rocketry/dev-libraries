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
│ components/lsm6ds3                             │  ← driver do sensor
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
- **Um componente por sensor**, com diretório igual ao nome do chip
  (`lsm6ds3/`, `microsd/`, sem prefixo `sensor_`) e símbolos públicos
  prefixados pelo modelo (`lsm6ds3_*`), seguindo a decisão D10.
- **Exemplos isolados**: cada exemplo é um projeto ESP-IDF completo, com seu
  próprio `CMakeLists.txt` e `platformio.ini`, e aponta para `components/` via
  `EXTRA_COMPONENT_DIRS`.

## Estrutura de diretórios

```
embedded/
├── components/                     # Componentes do ESP-IDF (bibliotecas)
│   ├── lsm6ds3/
│   │   ├── CMakeLists.txt          # idf_component_register(...)
│   │   ├── include/
│   │   │   └── lsm6ds3.h           # API pública, registradores e macros
│   │   └── lsm6ds3.c               # Implementação (I2C + regras do sensor)
│   ├── bmp280/
│   │   ├── CMakeLists.txt          # idf_component_register(...)
│   │   ├── include/
│   │   │   └── bmp280.h            # API pública, registradores e BMP280 vs BMP390
│   │   └── bmp280.c                # Implementação (I2C, NVM, compensação Bosch)
│   ├── rfm95w/
│   │   ├── CMakeLists.txt          # idf_component_register(...)
│   │   ├── include/
│   │   │   └── rfm95w.h            # API pública LoRa, registradores e pinagem PLACALORA
│   │   └── rfm95w.c                # Implementação (SPI, SX1276 915 MHz TX/RX)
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
│   ├── test_bmp280/
│   │   ├── CMakeLists.txt          # Projeto ESP-IDF; expõe ../../components
│   │   ├── platformio.ini          # Ambiente de build/flash
│   │   └── main/
│   │       ├── CMakeLists.txt      # Registra main.c e REQUIRES bmp280
│   │       └── main.c              # Self-test Bosch, calibração e leitura I2C
│   ├── test_rfm95w/
│   │   ├── CMakeLists.txt          # Projeto ESP-IDF; expõe ../../components
│   │   ├── platformio.ini          # Ambiente de build/flash
│   │   └── main/
│   │       ├── CMakeLists.txt      # Registra main.c e REQUIRES rfm95w
│   │       └── main.c              # Teste TX/RX LoRa 915 MHz na PLACALORA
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

## Componente `lsm6ds3`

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

## Componente `bmp280`

Driver do barômetro **Bosch BMP280** (pressão barométrica e temperatura) sobre
`driver/i2c_master.h`, seguindo o mesmo modelo do `sensor_lsm6ds3`: o driver
não cria o barramento I2C e recebe `i2c_master_dev_handle_t` da aplicação.

### Papel na aviônica (BMP280 vs. BMP390)

- **BMP390 → sensor principal:** acurácia relativa de ±3 Pa (~±0,25 m), ruído
  RMS típico de 0,02–0,9 Pa, deriva térmica ±0,6 Pa/K e ODR de até 200 Hz com
  FIFO — ideal para altimetria de precisão e detecção de apogeu.
- **BMP280 → sensor secundário / backup:** acurácia relativa de ±12 Pa
  (~±1,0 m), ruído RMS ~0,5 Pa com filtro IIR 4 e ~26,3 Hz em ultra-alta
  resolução (`osrs_p = ×16`, 20 bits) — ideal para redundância em voo e testes
  de bancada.

### Configuração padrão (`bmp280_init`)

- Verifica Chip ID em `0xD0`: aceita `0x58` (BMP280) e rejeita explicitamente
  `0x60` (BME280, que possui sensor de umidade).
- Aplica soft reset (`0xE0 = 0xB6`), aguarda cópia da NVM (`status[0]`
  `im_update == 0`) e lê os 24 bytes de calibração de fábrica (`0x88..0x9F`).
- Configura `config` (`0xF5 = 0x08`: standby `0,5 ms`, filtro IIR = `4`) em
  Sleep Mode antes de escrever `ctrl_meas` (`0xF4 = 0x57`: `osrs_t = ×2`,
  `osrs_p = ×16`, modo Normal, ~26,3 Hz).
- Faz leitura burst de 6 bytes (`0xF7..0xFC`, shadowing interno) e aplica as
  fórmulas oficiais de compensação do datasheet Bosch (32/64 bits Q24.8).

### API pública (`bmp280`)

| Símbolo | Descrição |
| ------- | --------- |
| `bmp280_init(bmp, dev)` | Valida Chip ID (`0x58`), faz reset, lê calibração NVM e aplica o preset padrão. |
| `bmp280_read_raw(bmp, out)` | Burst read de 6 bytes (`0xF7..0xFC`) com ADC bruto de 20 bits de pressão e temperatura. |
| `bmp280_compensate(calib, raw, temp_c, pa)` | Aplica as fórmulas oficiais do datasheet Bosch (função pura para testes/validação). |
| `bmp280_read(bmp, out)` | Lê pressão [Pa], temperatura [°C] e altitude relativa [m] em um único burst I2C. |
| `bmp280_read_pa(bmp, out_pa)` / `bmp280_read_temp_c(bmp, out_temp_c)` | Leituras individuais já compensadas. |
| `bmp280_read_altitude_m(bmp, out_alt_m)` | Altitude relativa [m] usando a pressão de referência configurada. |
| `bmp280_set_reference_pressure(bmp, ref_pa)` | Define a pressão de referência do launchpad (`P0`, em Pa). |
| `bmp280_calibrate_reference_pressure(bmp, n, out_pa)` | Captura a média de `n` amostras no launchpad e zera a altitude AGL. |
| `BMP280_I2C_ADDR_SDO_LOW/HIGH` | Endereços I2C de 7 bits (`0x76` = SDO em GND, `0x77` = SDO em 3,3 V). |

## Componente `rfm95w` (LoRa / `PLACALORA`)

Driver do transceptor LoRa **HopeRF RFM95W (Semtech SX1276)** em 915 MHz para a
placa adaptadora **PLACALORA** (ver `kicad/README.md`). Assim como
`sensor_lsm6ds3` e `bmp280`, o driver **não cria o barramento SPI**: recebe
`spi_device_handle_t` (SPI modo 0) da aplicação.

- Valida `RegVersion (0x42) == 0x12`, executa reset por hardware opcional e
  configura o modo LoRa em 915 MHz (`LowFrequencyModeOn = 0`).
- Usa `PA_BOOST` (2–20 dBm), habilitando `RegPaDac = 0x87` e `RegOcp = 140 mA`
  automaticamente acima de 17 dBm.
- Ajusta `LowDataRateOptimize` automaticamente quando `Ts >= 16 ms` e devolve
  `RSSI` [dBm] e `SNR` [dB] corrigidos conforme a seção 5.5.5 do datasheet
  SX1276.

### API pública (`rfm95w`)

| Símbolo | Descrição |
| ------- | --------- |
| `rfm95w_init(radio, config)` | Faz reset opcional, valida `RegVersion = 0x12`, entra em LoRa e aplica a config RF. |
| `rfm95w_set_frequency(radio, freq_hz)` | Configura portadora em Hz (padrão `915000000`). |
| `rfm95w_set_tx_power(radio, power_dbm)` | Define potência TX `2..20 dBm` em `PA_BOOST`. |
| `rfm95w_set_modem_config(radio, bw, sf, cr, crc)` | Configura BW, SF (`6..12`), CR (`4/5..4/8`), CRC e `LowDataRateOptimize`. |
| `rfm95w_set_sync_word(radio, sw)` / `rfm95w_set_preamble_length(radio, n)` | Configura Sync Word (`0x12` privado, `0x34` LoRaWAN) e preâmbulo. |
| `rfm95w_send(radio, data, len, timeout_ms)` | Envia pacote de 1..255 bytes e aguarda `TxDone`. |
| `rfm95w_receive(radio, out, timeout_ms)` | Recebe pacote em `RXCONTINUOUS` (ou non-blocking com `timeout_ms = 0`) com RSSI e SNR. |
| `rfm95w_set_mode_sleep/standby/rx_continuous(radio)` | Troca direta de modo de operação. |

## Componente `microsd`

Wrapper de registro de dados de voo em cartão MicroSD formatado em **FAT32**,
construído sobre o stack oficial do ESP-IDF (`esp_vfs_fat_sdspi` + `sdmmc` +
`fatfs`). O componente não acessa registradores de hardware diretamente: ele
monta o cartão por SPI, cria arquivos CSV sequenciais compatíveis com nomes
8.3 (`FLT_0001.CSV`..`FLT_9999.CSV`), gerencia buffer de escrita de 4 KB e faz
sincronização física (`fflush` + `fsync`).

### Decisão de arquitetura: barramento SPI

Ao contrário do I2C compartilhado do `lsm6ds3`, o cartão MicroSD costuma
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

# Exemplo BMP280
pio run -d examples/test_bmp280
pio run -d examples/test_bmp280 -t upload
pio device monitor -d examples/test_bmp280

# Exemplo RFM95W / PLACALORA (conectar antena 915 MHz antes de transmitir!)
pio run -d examples/test_rfm95w
pio run -d examples/test_rfm95w -t upload
pio device monitor -d examples/test_rfm95w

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

### BMP280 (módulo GY-BMP280)

Compartilha o mesmo barramento I2C do LSM6DS3 (`SDA = GPIO8`, `SCL = GPIO9`) e
os mesmos **pull-ups externos de 4,7 kΩ** para 3,3 V (se não houver no módulo):

| GY-BMP280 | ESP32-S3 (padrão de `test_bmp280`) |
| --------- | ---------------------------------- |
| VCC | 3,3 V *(conferir se o módulo tem regulador LDO antes de usar 5 V)* |
| GND | GND (comum ao ESP32) |
| SDA | GPIO8 |
| SCL | GPIO9 |
| CSB | 3,3 V *(obrigatório em nível alto para modo I2C)* |
| SDO | define o endereço (`0x76` = GND, `0x77` = 3,3 V) |

### RFM95W / PLACALORA (LoRa 915 MHz)

Ligações padrão no ESP32-S3 (`SPI3_HOST` — sem conflito com I2C em GPIO8/9 nem
com o MicroSD em `SPI2_HOST` GPIO10..13):

| PLACALORA (header) | Sinal | ESP32-S3 (padrão de `test_rfm95w`) |
| ------------------ | ----- | ---------------------------------- |
| J1.5 | VCC | 3,3 V *(não tolera 5 V; pico ~120 mA em +20 dBm)* |
| J1.2 / J2.9 / J2.16 | GND | GND (comum ao ESP32) |
| J2.12 | NSS | GPIO4 |
| J2.13 | SCK | GPIO5 |
| J2.14 | MOSI | GPIO6 |
| J2.15 | MISO | GPIO7 |
| J2.11 | RESET | GPIO15 |
| J1.6 | DIO0 | GPIO16 *(opcional; acelera detecção de `TxDone`/`RxDone`)* |

> **Aviso de RF:** conecte sempre uma antena de 915 MHz ao conector SMA da
> `PLACALORA` antes de executar transmissões (`RFM95W_ROLE_TX = 1`), para não
> danificar o estágio `PA_BOOST`.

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

1. Crie `components/<modelo>/` com `include/<modelo>.h`,
   `<modelo>.c` e `CMakeLists.txt`.
2. Exponha uma API pública com prefixo do modelo (ex.: `bme280_init`).
3. No `idf_component_register`, liste `REQUIRES driver`.
4. Crie `examples/test_<modelo>/` copiando a estrutura de um exemplo existente e
   ajustando `REQUIRES` no `main/CMakeLists.txt`.
5. Documente os registradores, escalas e o endereço I2C no cabeçalho.

## Convenções

- Diretórios de componente em minúsculas e iguais ao nome do chip: `lsm6ds3`,
  não `sensor_lsm6ds3` nem `LSM6DS3`.
- Símbolos públicos prefixados com o nome do sensor (`lsm6ds3_*`).
- Um único cabeçalho público por componente, em `include/`.
- Funções retornam `esp_err_t`; a aplicação decide como tratar o erro.
- Artefatos de build (`.pio/`, `build/`, `sdkconfig.*`) não são versionados.
