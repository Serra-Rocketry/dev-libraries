# Biblioteca KiCad da Serra Rocketry

Biblioteca de símbolos, footprints e modelos 3D próprios, organizada para ser
importada direto nas library tables do KiCad.

## Estrutura

```
kicad/
├── symbols/                    # bibliotecas de símbolo (.kicad_sym)
│   └── RFM95W.kicad_sym
├── footprints/                 # bibliotecas de footprint (.pretty)
│   └── RFM95W.pretty/
│       └── RFM95W.kicad_mod
└── packages3d/                 # modelos 3D (.step)
    └── RFM95W/
        └── RFM95W.step
```

## Nomenclatura

- Arquivos e bibliotecas nomeados pelo modelo do componente, sem espaços.
- O footprint tem o mesmo nome do modelo; variantes recebem sufixo.
- O caminho do modelo 3D dentro do footprint usa a variável de projeto
  `${SERRA_PACKAGES3D}`, definida em **Preferences > Configure Paths**.

## Configuração no KiCad

1. Crie a variável de ambiente do KiCad `SERRA_PACKAGES3D` apontando para o
   caminho absoluto desta pasta `packages3d/` (ex.:
   `C:/dev-libraries/kicad/packages3d`).
2. Registre as bibliotecas no projeto (`Preferences > Manage Symbol Libraries`
   e `Manage Footprint Libraries`):

   | Tipo      | Apelido  | Caminho                                             |
   |-----------|----------|-----------------------------------------------------|
   | Símbolo   | `RFM95W` | `${KIPRJMOD}/../kicad/symbols/RFM95W.kicad_sym`     |
   | Footprint | `RFM95W` | `${KIPRJMOD}/../kicad/footprints/RFM95W.pretty`     |

   Ajuste `${KIPRJMOD}` para o caminho relativo real até este repositório.

## Instalação pelo KiCad (Plugin and Content Manager)

Cada componente é um pacote próprio, com símbolo, footprint e modelo 3D. Ao
instalar, o KiCad registra as bibliotecas sozinho, sem editar as library tables.

1. No KiCad 10: `Plugin and Content Manager` → botão `Manage…` → `Add`.
2. Cole a URL do repositório:

   ```
   https://raw.githubusercontent.com/Serra-Rocketry/dev-libraries/main/kicad/pcm/repository.json
   ```

3. Na aba `Libraries`, instale os componentes desejados. Cada um vira as
   bibliotecas `PCM_<componente>` (símbolo e footprint).

Ao colocar o símbolo no esquemático, o campo `Footprint` já vem preenchido com o
footprint correto (`PCM_<componente>:<componente>`). O modelo 3D é instalado em
`${KICAD10_3RD_PARTY}/3dmodels/`, sem configurar variáveis.

> O prefixo `PCM_` é o padrão do KiCad. Se for alterado em `Preferences >
> Packages and Updates`, o link símbolo → footprint deixa de funcionar.

### Gerar os pacotes

Os pacotes ficam em `kicad/pcm/` e são gerados por `kicad/pcm/build.py`. Depois
de alterar qualquer componente, rode:

```
python3 kicad/pcm/build.py            # URLs na branch main
python3 kicad/pcm/build.py --ref <branch>   # para testar numa branch
```

O script adiciona o `Footprint` do símbolo e converte o caminho do modelo 3D
para o local de instalação do PCM. Os arquivos da pasta `symbols/`,
`footprints/` e `packages3d/` continuam usando `${SERRA_PACKAGES3D}` para uso
manual.

## Componentes

### RFM95W-915S2 (HopeRF)

Rádio LoRa 915 MHz, SPI, SMD-16 com pads castelados de 2 mm.

| Arquivo | Origem |
|---|---|
| `symbols/RFM95W.kicad_sym` | Símbolo da placa `placalora` (adaptador LoRa/SMA do flight computer), convertido do formato legado `.lib` |
| `footprints/RFM95W.pretty/RFM95W.kicad_mod` | Footprint oficial do KiCad `RF_Module:HOPERF_RFM9XW_SMD`, geometria preservada |
| `packages3d/RFM95W/RFM95W.step` | Modelo 3D do módulo RFM95W (origem de terceiros, ver nota) |

Validado contra a placa `placalora` (resp. `hardware/lora_breakout` no
repositório `flight-computer`).

> **Nota sobre o modelo 3D:** o `RFM95W.step` veio de uma biblioteca de
> terceiros (`RFM95 LoRa v15.step`) e a licença de redistribuição não está
> documentada. Antes de tornar este repositório público, confirme a origem do
> arquivo ou substitua pelo STEP oficial do componente.

### PLACALORA (adaptador LoRa RFM95W com SMA)

Placa `placalora rev 1` (PR `flight-computer#42`): 39,14 × 38,29 mm, headers
J1/J2 1×8 em pitch 2,54 mm (furo Ø 1,0 mm, pinos 1–8 e 9–16) e conector SMA
(furo central Ø 2,0 mm no pino 17 `SMA_ANT` e 4 furos de fixação Ø 2,0 mm /
pads 3,81 mm em quadrado de 6,35 × 6,35 mm no pino 18 `SMA_GND`).

| Pino (J1) | Sinal | Pino (J2 / SMA) | Sinal |
|---|---|---|---|
| 1 | ANT* | 9 | GND |
| 2 | GND | 10 | DIO5 |
| 3 | DIO3 | 11 | RESET |
| 4 | DIO4 | 12 | NSS |
| 5 | VCC (3,3 V) | 13 | SCK |
| 6 | DIO0 | 14 | MOSI |
| 7 | DIO1 | 15 | MISO |
| 8 | DIO2 | 16 | GND |
| 17 (SMA) | SMA_ANT | 18 (SMA ×4) | SMA_GND |

| Arquivo | Origem |
|---|---|
| `symbols/PLACALORA.kicad_sym` | Símbolo gerado a partir dos nets dos headers J1/J2 da placa |
| `footprints/PLACALORA.pretty/PLACALORA.kicad_mod` | Footprint gerado a partir da PCB: pads dos headers e do SMA, contorno e courtyard |
| `packages3d/PLACALORA/PLACALORA.step` | Exportado da PCB com `kicad-cli pcb export step --user-origin 140.48x92.66mm`. **Contém só o corpo da placa**, sem headers, SMA e módulo RFM95W |

> **Decisão sobre os 4 pads `18` (`SMA_GND`):** os 4 pads de fixação do conector
> SMA compartilham intencionalmente o número `"18"` no footprint, seguindo o
> padrão oficial KLC do KiCad 10 para blindagens SMA (como em
> `Connector_Coaxial:SMA_*`). O netlist associa os 4 pads ao único pino `18`
> (`SMA_GND`) de `PLACALORA.kicad_sym` sem erro, e o DRC garante que os 4 furos
> fiquem conectados ao plano de `GND`. Caso futuramente algum fluxo exija números
> distintos (`18`–`21`), será necessário adicionar os pinos `19`–`21` (`SMA_GND`)
> em `PLACALORA.kicad_sym` e regerar o PCM (`python3 kicad/pcm/build.py`).

> **Atenção:** o pino `ANT` (J1.1) não tem trilha na PCB (known issue 1 da PR).
> O SMA aparece como `SMA_ANT`/`SMA_GND` e não está ligado ao `ANT` do header.
> O modelo 3D precisa ser reexportado em uma máquina com as bibliotecas 3D do
> KiCad instaladas para incluir os componentes.

**Checklist de conferência com paquímetro (antes de produção final):**

- **Módulo RFM95W (Eletrogate / HopeRF):**
  - Dimensões externas do módulo (referência HopeRF: `16 × 16 mm`);
  - Pitch e largura dos pads castelados (projeto em `RFM95W.kicad_mod`: pitch `2 mm`, pads `2,95 × 1,27 mm`);
  - Tipo e conector da antena fornecida com o módulo (confirmar compatibilidade com o SMA da `PLACALORA`, ex.: SMA vs. RP-SMA).
- **Placa adaptadora `PLACALORA` (ao receber fabricada):**
  - Diâmetro dos 4 furos de fixação do SMA (projeto: `2,0 mm`) contra o conector/parafuso usado;
  - Diâmetro do furo central do SMA (projeto: `2,0 mm`) contra o pino central do conector;
  - Espaçamento dos 4 furos de fixação do SMA (projeto: quadrado de `6,35 × 6,35 mm`).

### LSM6DS3 (IMU acelerômetro + giroscópio, breakout SparkFun SEN-13339)

Breakout de 22,86 × 22,86 mm com o chip LGA-14 do LSM6DS3, headers 2,54 mm
(JP1 1x6, JP3 1x5, JP2 3,3V e JP11 GND) e 4 furos de fixação de 3,302 mm.

| Pino | Nome | Pino | Nome |
|---|---|---|---|
| 1 | CS | 7 | INT2 |
| 2 | SDO/SA0 | 8 | INT1 |
| 3 | SCL | 9 | OCS |
| 4 | SDA | 10 | SCX |
| 5 | 3.3V | 11 | SDX |
| 6 | GND | 12 | 3.3V (JP2) |
| | | 13 | GND (JP11) |

| Arquivo | Origem |
|---|---|
| `symbols/LSM6DS3.kicad_sym` | Pinout e netlist do `LSM6DS3_Breakout.brd` do repositório oficial `sparkfun/LSM6DS3_Breakout` |
| `footprints/LSM6DS3.pretty/LSM6DS3.kicad_mod` | Geometria dos headers e contorno lidos do mesmo `.brd` (pads PTH de 1,88 mm, furo de 1,016 mm) |
| `packages3d/LSM6DS3/LSM6DS3.step` | Exportado de uma PCB com o footprint e o contorno. **Contém só o corpo da placa**, sem headers e sem o chip |

> **Atenção:** o pino 1 usa pad redondo, não quadrado. Os pads de 1,88 mm
> seguem o `.brd` de origem, não foram medidos. Conferir com o breakout físico.

### MICROSD (módulo de cartão MicroSD)

Módulo genérico de cartão MicroSD (registro de voo), SPI, header TH de 6 pinos
(VCC, CS, MOSI, SCK, MISO, GND), placa de 18 × 24 mm, pitch de 2,72 mm.

| Arquivo | Origem |
|---|---|
| `symbols/MICROSD.kicad_sym` | Símbolo `SD_Card_mini_module` do flight computer (resp. `hardware/electronics` no repositório `flight-computer`), pinos renomeados conforme o padrão (`CLK` → `SCK`) |
| `footprints/MICROSD.pretty/MICROSD.kicad_mod` | Footprint `SD Card mini module` do flight computer (resp. `hardware/electronics.pretty`), geometria preservada e recentrada |
| `packages3d/MICROSD/MICROSD.step` | Modelo 3D do módulo gerado em casa (PCB 18 × 24 × 1,6 mm + header de 6 pinos + slot do cartão), sem restrição de licença |

Validado contra o schematic `Telemetria Foguete` (resp. `hardware/Telemetria
Foguete` no repositório `flight-computer`).

> **Atenção:** dimensões nominais herdadas do projeto original, **não medidas
> com paquímetro**. Antes de usar o footprint em produção, conferir pitch dos
> pinos (2,72 mm no arquivo de origem), largura da placa e posição do slot com
> o módulo físico.

### GY-NEO-M8N (u-blox NEO-M8N)

Módulo GNSS/GPS UART, no módulo **GY-GPSV3-NEO-M8N**: placa de 36 × 25,8 mm,
antena cerâmica de 25 × 25 mm, header TH de 4 pinos em pitch 2,54 mm
(GND, TXD, RXD, VCC) e 4 furos de fixação Ø3 mm nos cantos. Segue a pinagem do
schematic `Telemetria Foguete` (resp. `hardware/Telemetria Foguete` no
repositório `flight-computer`), com pinos renomeados conforme a u-blox
(`TX` → `TXD`, `RX` → `RXD`).

| Arquivo | Origem |
|---|---|
| `symbols/GY-NEO-M8N.kicad_sym` | Símbolo `My_Library:GPS` embutido no schematic `Telemetria Foguete`, renomeado para o padrão |
| `footprints/GY-NEO-M8N.pretty/GY-NEO-M8N.kicad_mod` | Redesenhado a partir dos dados do módulo (placa 36 × 25,8 mm, pitch 2,54 mm, furos Ø3 mm) — footprint original `Library m1:GPS` não encontrado |
| `packages3d/GY-NEO-M8N/GY-NEO-M8N.step` | Modelo 3D do módulo gerado em casa (PCB + header + antena + furos), sem restrição de licença |

> **Atenção:** dimensões da placa (36 × 25,8 mm), posição do header e dos furos
> de fixação são **valores nominais de páginas de fornecedores (javanelec,
> TinyTronics), não medidos com paquímetro**. Antes de usar o footprint em
> produção, medir com paquímetro e ajustar a posição dos pads/furos.
### BMP280 (Bosch, módulo breakout)

Barômetro de pressão e temperatura, no **módulo breakout GY-BMP280**: placa de
11,5 × 15 mm com header TH de 6 pinos em pitch 2,54 mm (VCC, GND, SCL, SDA,
CSB, SDO). Em I²C (endereço 0x76 por padrão, 0x77 com SDO em VCC); o CSB
selectiona I²C (pull-up onboard) ou SPI. A decisão chip vs. módulo seguiu o
precedente do ICM20602: os assets do flight computer codificam módulos.

| Arquivo | Origem |
|---|---|
| `symbols/BMP280.kicad_sym` | Redesenhado com pinos conferidos no datasheet da Bosch (nomes do módulo: SCL/SDA/CSB/SDO) |
| `footprints/BMP280.pretty/BMP280.kicad_mod` | Redesenhado a partir dos dados do módulo (placa 11,5 × 15 mm, pitch 2,54 mm) |
| `packages3d/BMP280/BMP280.step` | Modelo 3D do módulo gerado em casa (PCB + header + chip), sem restrição de licença |

> **Atenção:** dimensões da placa (11,5 × 15 mm) são **valores nominais de
> páginas de fornecedores (GY-BMP280-3.3), não medidas com paquímetro**. O
> header de 6 pinos é mais largo que a placa no módulo real — conferir com
> paquímetro antes de usar o footprint em produção.
### BMP390 (Bosch, módulo breakout)

Barômetro de pressão e temperatura (sucessor do BMP280), no **módulo breakout
CJMCU-390**: placa de 19 × 19 mm com header TH de 6 pinos em pitch 2,54 mm
(VCC, GND, SCL, SDA, CSB, SDO). Em I²C (endereço 0x77 por padrão, 0x76 com SDO
em GND). Atenção à diferença de pinagem em relação ao BMP280 do chip (LGA-10
2,0 × 2,0 mm): o símbolo aqui é do módulo, não do chip.

| Arquivo | Origem |
|---|---|
| `symbols/BMP390.kicad_sym` | Redesenhado com pinos conferidos no datasheet da Bosch (nomes do módulo: SCL/SDA/CSB/SDO) |
| `footprints/BMP390.pretty/BMP390.kicad_mod` | Redesenhado a partir dos dados do módulo (placa 19 × 19 mm, pitch 2,54 mm) |
| `packages3d/BMP390/BMP390.step` | Modelo 3D do módulo gerado em casa (PCB + header + chip), sem restrição de licença |

> **Atenção:** dimensões da placa (19 × 19 mm) são **valores nominais de página
> de fornecedor (Usinainfo), não medidos com paquímetro** — e há variantes de
> módulo BMP390 com tamanhos diferentes. Antes de usar o footprint em produção,
> medir com paquímetro e ajustar.
### ICM20602 (TDK InvenSense)

IMU de 6 eixos (acelerômetro + giroscópio), no **módulo breakout GY-ICM20602**:
placa de 25.4 × 16 mm com header TH de 8 pinos em pitch 2.54 mm
(VCC, GND, SCL, SDA, AD0, CS, INT, FSYNC). Funciona em I2C (AD0 define o
endereço) ou SPI (via CS).

| Arquivo | Origem |
|---|---|
| `symbols/ICM20602.kicad_sym` | Símbolo do módulo extraído da `custom_lib.kicad_sym` do flight computer; pinos renomeados para a nomenclatura do datasheet (`SAO` → `AD0`, `FSY` → `FSYNC`) |
| `footprints/ICM20602.pretty/ICM20602.kicad_mod` | Footprint redesenhado a partir do flight-computer, com pitch normalizado para 2.54 mm (o original tinha furos fora do pitch nominal) |
| `packages3d/ICM20602/ICM20602.step` | Modelo 3D gerado (caixa da PCB + header), origem própria, sem restrição de licença |

> **Pendências de verificação (issue #6):** as dimensões da placa e a
> posição da fileira de pinos são valores nominais de módulo GY — conferir
> com paquímetro no módulo físico antes de produzir. O passo seguinte do
> símbolo (I2C vs SPI na API do driver) é tratado na issue #12 do
> flight-computer.
