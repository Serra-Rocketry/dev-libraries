# Resumo de Datasheet – RFM95W (Telemetria de Foguetes)

**Fabricante:** Hope Microelectronics Co., Ltd. (HopeRF) / Semtech (núcleo interno SX1276)  
**Documento:** RFM95W/96W/98W Datasheet – Rev. 2.0 / Semtech SX1276 Datasheet Rev. 7  
**Categoria:** Módulo Transceptor RF / LoRa (868 MHz / 915 MHz)  
**Status:** Active  
**Documentos adicionais necessários:** Semtech SX1276 Datasheet (Reference Manual do CI interno para mapa detalhado de registradores e temporizações)

## 1. Visão geral
O RFM95W é um módulo transceptor RF ultracompacto (16 × 16 mm) operando nas faixas ISM de 868 MHz e 915 MHz, baseado no circuito integrado transceptor SX1276 da Semtech. Utiliza a tecnologia de modulação de espectro disperso LoRa® (além de FSK/GFSK/OOK), oferecendo sensibilidade de recepção extrema de até -148 dBm e potência de saída de RF programável de até +20 dBm (100 mW). É amplamente utilizado na aviônica de foguetes para o downlink de dados de telemetria de longo alcance.

## 2. Veredito rápido para o foguete
**Atende com ressalvas** – Excelente orçamento de enlace (*link budget* de 168 dB) e formato extremamente leve e compacto. As ressalvas para aplicação em foguetes são:
1. Exige regulador de tensão dedicado e desacoplamento local robusto (10 µF + 100 nF) para suportar surtos de corrente de pico de ~120 mA em transmissão (+20 dBm) sem causar *brown-out* no microcontrolador host.
2. Pinos de I/O operam no nível de 3,3 V e **não são tolerantes a 5 V**, exigindo conversores de nível lógico (*level shifters*) se o MCU host for 5 V.
3. Exige linha de transmissão microstrip casada em 50 Ω na PCB conectada a uma antena de RF adequada antes de efetuar qualquer transmissão.

---
# PARTE A – HARDWARE

## 3. Especificações-chave
| Parâmetro | Símbolo | Min | Typ | Max | Unid. | Condição | Pág. |
|---|---|---|---|---|---|---|---|
| Tensão de alimentação | VDD | 1.8 | 3.3 | 3.7 | V | Operação garantida | p. 10 |
| Corrente em TX (+20 dBm) | IDD_TX20 | — | 120 | 130 | mA | PA_BOOST habilitado | p. 11 |
| Corrente em TX (+14 dBm) | IDD_TX14 | — | 29 | — | mA | Pino RFO habilitado | p. 11 |
| Corrente em RX | IDD_RX | — | 10.3 | 11.5 | mA | Modo LoRa, BW=125 kHz | p. 11 |
| Corrente em Idle / Standby | IDD_STBY | — | 1.6 | 1.8 | mA | Clock cristal ativo, RF desativado | p. 11 |
| Corrente em Sleep | IDD_SLP | — | 0.2 | 1.0 | µA | Retenção de registradores | p. 11 |
| Faixa de Frequência | FRF | 862 | 868 / 915 | 1020 | MHz | Versão do módulo RFM95W | p. 9 |
| Sensibilidade RX (LoRa) | S_RX | -148 | -140 | — | dBm | SF=12, BW=62.5 kHz, BER=1% | p. 12 |
| Potência Máxima TX | P_TX | — | +20 | +20 | dBm | Medido no pino de antena (ANT) | p. 10 |
| Temperatura de operação | T_OP | -40 | +25 | +85 | °C | Grau industrial | p. 10 |

## 4. Limites absolutos (NÃO exceder)
| Parâmetro | Valor | Pág. |
|---|---|---|
| Tensão máxima em VDD | -0.5 V a +3.9 V | p. 10 |
| Tensão nos pinos digitais (VIN) | -0.5 V a VDD + 0.5 V (Máx 3.9 V) | p. 10 |
| Nível máximo de entrada RF (RF_IN) | +10 dBm | p. 10 |
| Temperatura de armazenamento (TSTG) | -55 °C a +125 °C | p. 10 |
| ESD (Modelo do Corpo Humano - HBM) | 2000 V | p. 10 |

## 5. Condições recomendadas de operação
- **Tensão de Alimentação:** 2.4 V a 3.7 V (3.3 V recomendado para estabilidade de potência no PA).
- **Sequência de Power-Up:** VDD deve estabilizar em 1.8 V antes da liberação do pino RESET. Manter pino RESET em nível BAIXO por pelo menos 100 µs após a estabilização da alimentação.
- **Níveis Lógicos Digitais:** Entrada HIGH (V_IH) ≥ 0.8 × VDD; Entrada LOW (V_IL) ≤ 0.2 × VDD.

## 6. Pinagem
| Pino | Nome | Tipo | Função | Observações |
|---|---|---|---|---|
| 1 | GND | PWR | Terra elétrico | Conectar ao plano de terra contínuo |
| 2 | MISO | Output | SPI Data Output | Saída de dados SPI para o MCU host |
| 3 | MOSI | Input | SPI Data Input | Entrada de dados SPI do MCU host |
| 4 | SCK | Input | SPI Clock Input | Clock do barramento SPI (até 10 MHz) |
| 5 | NSS | Input | SPI Chip Select | Seleção de escravo SPI (Ativo em nível BAIXO) |
| 6 | RESET | Input | Hardware Reset | Reset do módulo (Ativo em nível BAIXO, pull-up interno) |
| 7 | DIO5 | I/O | Digital I/O 5 | Interrupção configurável (ModeReady / ClkOut) |
| 8 | GND | PWR | Terra elétrico | Conectar ao plano de terra contínuo |
| 9 | ANT (ANA)| RF | Saída/Entrada de RF | Conexão para antena (50 Ω microstrip / U.FL / SMA) |
| 10 | GND | PWR | Terra elétrico | Conectar ao plano de terra contínuo |
| 11 | DIO3 | I/O | Digital I/O 3 | Interrupção configurável (CADDone / ValidHeader) |
| 12 | DIO4 | I/O | Digital I/O 4 | Interrupção configurável (CadDetected / PllLock) |
| 13 | 3.3V (VCC)| PWR | Alimentação principal | 1.8 V a 3.7 V (exige desacoplamento local) |
| 14 | DIO0 | Output | Digital I/O 0 | Interrupção principal (RxDone / TxDone / CadDone) |
| 15 | DIO1 | I/O | Digital I/O 1 | Interrupção secundária (RxTimeout / FhssChangeChannel) |
| 16 | DIO2 | I/O | Digital I/O 2 | Interrupção secundária (FhssChangeChannel) |

## 7. Circuito de aplicação típico
- **Componentes externos obrigatórios:**
  - Capacitores de desacoplamento no pino 13 (VCC): 10 µF cerâmico (0805 ou 0603) em paralelo com 100 nF (0402) montados o mais próximo possível do pino.
  - Pulso de RESET controlado via pino GPIO do MCU host.
- **Trilha de Antena (RF):**
  - Trilha microstrip de 50 Ω conectando o pino 9 (ANT) a um conector U.FL / SMA ou antena monopolo helicoidal (comprimento ~8.2 cm para 915 MHz).
- **Proteção e Níveis Lógicos:**
  - Se o microcontrolador da aviônica for de 5 V (ex.: Arduino Uno/Mega), insira conversores de nível lógico bidirecionais nas linhas SCK, MOSI, MISO, NSS, RESET e DIO0.

## 8. Térmica e proteções
- **Dissipação Térmica:** Realizada pelos pinos de terra (1, 8, 10). Conectar todos os pinos de GND a um plano de terra amplo com vias térmicas na PCB.
- **Proteção OCP (Over Current Protection):** Proteção configurável no registrador `RegOcp` (`0x0B`) para limitar a corrente máxima de consumo no transmissor (evitando acionamento de proteções de bateria).

## 9. Encapsulamento, montagem e layout
- **Encapsulamento:** Módulo SMD de 16 pinos com bordas perfuradas (*castellated holes*).
- **Dimensões do Módulo:** 16,0 mm × 16,0 mm × 1,8 mm. Passo dos pinos (*pitch*): 2,0 mm.
- **MSL / Soldagem:** MSL 3. Soldagem manual viável com ferro de solda de ponta fina ou estação de ar quente.

---
# PARTE B – SOFTWARE / BIBLIOTECA EM C

## 10. Interface de comunicação
- **Tipo:** SPI (Serial Peripheral Interface).
- **Modo SPI:** Modo 0 (CPOL = 0, CPHA = 0).
- **Frequência Máxima de SCK:** 10 MHz.
- **Formato da Transação:** 
  - Byte de Comando: Bit 7 = `1` para Escrita, Bit 7 = `0` para Leitura. Bits [6:0] especificam o endereço do registrador.
  - Leitura: MCU envia `0x00 | reg_addr`, lê a resposta.
  - Escrita: MCU envia `0x80 | reg_addr`, seguido do byte de dado.
  - Leitura/Escrita em Burst: Mantendo NSS em nível BAIXO, o endereço do registrador avança automaticamente a cada byte transferido.

## 11. Mapa de registradores

### 11.1 Tabela-resumo
| Endereço | Nome | Acesso | Reset | Descrição | Pág. |
|---|---|---|---|---|---|
| 0x00 | `RegFifo` | R/W | 0x00 | Buffer FIFO de entrada/saída de dados (256 bytes) | p. 88 |
| 0x01 | `RegOpMode` | R/W | 0x01 | Seleção de modo de operação e LoRa/FSK | p. 88 |
| 0x06 | `RegFrfMsb` | R/W | 0x6C | MSB da Frequência Portadora RF | p. 89 |
| 0x07 | `RegFrfMid` | R/W | 0x80 | MID da Frequência Portadora RF | p. 89 |
| 0x08 | `RegFrfLsb` | R/W | 0x00 | LSB da Frequência Portadora RF | p. 89 |
| 0x09 | `RegPaConfig` | R/W | 0x4F | Configuração do Amplificador de Potência (PA) | p. 89 |
| 0x0B | `RegOcp` | R/W | 0x0B | Proteção contra Sobrecarga de Corrente (OCP) | p. 89 |
| 0x0D | `RegFifoAddrPtr` | R/W | 0x00 | Ponteiro de acesso SPI ao FIFO | p. 90 |
| 0x0E | `RegFifoTxBaseAddr` | R/W | 0x80 | Endereço base no FIFO para transmissão | p. 90 |
| 0x0F | `RegFifoRxBaseAddr` | R/W | 0x00 | Endereço base no FIFO para recepção | p. 90 |
| 0x10 | `RegFifoRxCurrentAddr` | R | 0x00 | Endereço inicial no FIFO do último pacote recebido | p. 90 |
| 0x12 | `RegIrqFlags` | R/W1C| 0x00 | Flags de Interrupção LoRa (Escrita com 1 limpa a flag) | p. 90 |
| 0x13 | `RegRxNbBytes` | R | 0x00 | Número de bytes recebidos na última mensagem | p. 90 |
| 0x19 | `RegPktSnrValue` | R | 0x00 | Estimativa de SNR do último pacote recebido (signed int8, 0,25 dB/LSB) | p. 91 |
| 0x1A | `RegPktRssiValue` | R | 0x00 | Valor de RSSI do último pacote recebido (dBm) | p. 91 |
| 0x1D | `RegModemConfig1` | R/W | 0x72 | Configuração do Modem 1 (BW, CR, Implicit Header) | p. 91 |
| 0x1E | `RegModemConfig2` | R/W | 0x70 | Configuração do Modem 2 (Spreading Factor, CRC) | p. 91 |
| 0x22 | `RegPayloadLength` | R/W | 0x01 | Tamanho do payload do pacote LoRa | p. 92 |
| 0x40 | `RegDioMapping1` | R/W | 0x00 | Mapeamento de interrupções nos pinos DIO0-DIO3 | p. 95 |
| 0x42 | `RegVersion` | R | 0x12 | Identificação do Chip (WHO_AM_I) - Valor fixo: **0x12** | p. 96 |
| 0x4D | `RegPaDac` | R/W | 0x84 | Modo de alta potência PA_BOOST (`0x84` = padrão até +17 dBm; `0x87` = boost +20 dBm) | p. 97 |

### 11.2 Detalhe dos registradores críticos
#### `RegOpMode` – Endereço 0x01 – Reset 0x01 – Acesso R/W
| Bits | Campo | Acesso | Reset | Descrição e valores possíveis |
|---|---|---|---|---|
| [7] | `LongRangeMode` | R/W | 0 | **0** = Modo FSK/GFSK; **1** = Modo LoRa (só pode ser alterado em Sleep) |
| [6:5] | `ModulationType` | R/W | 00 | Tipo de modulação em modo FSK |
| [3] | `LowFrequencyModeOn` | R/W | 0 | **0** = Banda alta (868/915 MHz); **1** = Banda baixa (433 MHz) |
| [2:0] | `Mode` | R/W | 001 | **000** = Sleep; **001** = Standby; **011** = TX; **101** = RX Continuous; **110** = RX Single; **111** = CAD |

#### `RegModemConfig1` – Endereço 0x1D – Reset 0x72 – Acesso R/W
| Bits | Campo | Acesso | Reset | Descrição e valores possíveis |
|---|---|---|---|---|
| [7:4] | `Bw` | R/W | 0111 | Bandwidth: **0111** = 125 kHz; **1000** = 250 kHz; **1001** = 500 kHz |
| [3:1] | `CodingRate` | R/W | 001 | Coding Rate: **001** = 4/5; **010** = 4/6; **011** = 4/7; **100** = 4/8 |
| [0] | `ImplicitHeaderModeOn`| R/W | 0 | **0** = Header explícito (padrão); **1** = Header implícito |

#### `RegModemConfig2` – Endereço 0x1E – Reset 0x70 – Acesso R/W
| Bits | Campo | Acesso | Reset | Descrição e valores possíveis |
|---|---|---|---|---|
| [7:4] | `SpreadingFactor` | R/W | 0111 | Spreading Factor: **0110** = SF6; **0111** = SF7; ...; **1100** = SF12 |
| [3] | `TxContinuousMode` | R/W | 0 | **0** = Transmissão única; **1** = Transmissão contínua |
| [2] | `RxPayloadCrcOn` | R/W | 0 | **0** = CRC desabilitado; **1** = CRC habilitado no payload |

### 11.3 Registradores de dados
- **FIFO (0x00):** Buffer de 256 bytes compartilhado entre TX e RX.
- **Coerência:** O registrador `RegFifoAddrPtr` (`0x0D`) define o ponteiro de acesso SPI ao FIFO. Em transmissão, configura-se para `RegFifoTxBaseAddr` (`0x0E`); em recepção, ajusta-se para `RegFifoRxCurrentAddr` (`0x10`, início do último pacote recebido a partir da região `RegFifoRxBaseAddr`, `0x0F`).

## 12. Sequência de inicialização
1. **Power-On:** Aguardar 10 ms após VDD atuar (> 1.8 V).
2. **Hardware Reset:** Manter o pino `RESET` em nível LOW por 100 µs; aguardar 5 ms.
3. **Verificação de Identidade (WHO_AM_I):** Ler registrador `RegVersion` (`0x42`). O valor retornado **deve ser `0x12`**.
4. **Entrar em Modo Sleep:** Escrever `RegOpMode` (`0x01`) = `0x00` (Sleep) para permitir alteração do bit `LongRangeMode`.
5. **Habilitar Modo LoRa:** Escrever `RegOpMode` (`0x01`) = `0x80` (`LongRangeMode = 1`).
6. **Entrar em Standby:** Escrever `RegOpMode` (`0x01`) = `0x81` (Modo Standby).
7. **Configurar Frequência (ex.: 915.0 MHz):**
   - $F_{RF} = \frac{915000000 \times 2^{19}}{32000000} = 14991360 = \text{0xE4C000}$
   - Escrever `RegFrfMsb` (`0x06`) = `0xE4`, `RegFrfMid` (`0x07`) = `0xC0`, `RegFrfLsb` (`0x08`) = `0x00`.
8. **Configurar Potência TX (+20 dBm no pino PA_BOOST):**
   - Escrever `RegPaDac` (`0x4D`) = `0x87` (habilita boost de +20 dBm; `0x84` limita a +17 dBm).
   - Escrever `RegOcp` (`0x0B`) = `0x31` (OCP em 140 mA; o padrão 100 mA limita o pico de 120–130 mA).
   - Escrever `RegPaConfig` (`0x09`) = `0xFF` (`PaSelect = 1`, `MaxPower = 7`, `OutputPower = 15`).
9. **Configurar Modem LoRa (BW=125kHz, SF=7, CRC On):**
   - Escrever `RegModemConfig1` (`0x1D`) = `0x72`.
   - Escrever `RegModemConfig2` (`0x1E`) = `0x74`.
10. **Mapear Interrupção DIO0 (`RegDioMapping1`, `0x40`):**
    - Escrever `0x00` (`bits [7:6] = 00`) para mapear `DIO0` → `RxDone` (recepção).
    - Escrever `0x40` (`bits [7:6] = 01`) para mapear `DIO0` → `TxDone` (transmissão).

## 13. Conversão de dados e temporização
- **Fórmulas de Conversão de RSSI:**
  - $RSSI_{dBm} = -157 + \text{RegPktRssiValue}$ (para a faixa de 868/915 MHz).
- **SNR:** $SNR_{dB} = \frac{\text{RegPktSnrValue (signed int8)}}{4}$.
- **Tempo no Ar (*Time on Air*):** Para 10 bytes de payload em SF7, BW=125kHz, CR=4/5, o tempo de transmissão é de aproximadamente 36 ms.

---
# PARTE D – FOGUETE

## 15. Adequação ao ambiente de voo
| Item | Veredito | Justificativa e página |
| ------ | ------ | ------ |
| **Aceleração / Vibração** | **ATENDE** | Módulo de estado sólido sem componentes móveis; suporte garantido a vibrações de voo. (p. 10) |
| **Choque Mecânico** | **ATENDE** | Suporta impactos mecânicos da ignição do motor e acionamento dos paraquedas. (p. 10) |
| **Temperatura** | **ATENDE** | Faixa de operação de -40 °C a +85 °C suporta o frio de alta altitude e o aquecimento da aviônica. (p. 10) |
| **Pressão / Altitude** | **ATENDE** | Totalmente insensível à variação de pressão atmosférica e despressurização rápida. (p. 10) |
| **Rádio / RF / Alcance** | **ATENDE** | Sensibilidade de -148 dBm e potência de +20 dBm oferecem alcance >10 km em linha de visada. (p. 12) |
| **Alimentação** | **ATENDE COM RESSALVAS** | Exige regulador 3.3 V capaz de fornecer surtos de ~130 mA em TX com desacoplamento local. (p. 11) |
| **Níveis Lógicos** | **ATENDE COM RESSALVAS** | Pinos não toleram 5 V. Requer conversor de nível se o MCU host operar em 5 V. (p. 10) |
| **Massa e Tamanho** | **ATENDE** | Dimensões ultracompactas (16 × 16 mm) e massa ~2 g, impacto irrisório no foguete. (p. 16) |

---
# PARTE E – FOOTPRINT E SÍMBOLO (KiCad)

## 16. Dados para o footprint
### 16.1 Encapsulamento
- **Nome:** Module_SMD_16x16mm_P2.0mm_Castellated
- **Tipo / Nº de Pinos:** Módulo SMD com 16 *castellated pads* (borda de placa).
- **Dimensões Mecânicas:** Corpo 16.0 mm × 16.0 mm, Pitch 2.0 mm.
- **Pino 1:** Canto superior esquerdo (TOP VIEW).

### 16.2 Tabela de pads para o KiCad
| Pad nº | Sinal | Tipo | Forma | X (mm) | Y (mm) | Tam. X | Tam. Y | Camadas | Origem |
| ------ | ------ | ------ | ------ | ------ | ------ | ------ | ------ | ------ | ------ |
| 1 | GND | SMD | Rect | -8.00 | -7.00 | 2.50 | 1.20 | F.Cu, F.Mask, F.Paste | Extraído |
| 2 | MISO | SMD | Rect | -8.00 | -5.00 | 2.50 | 1.20 | F.Cu, F.Mask, F.Paste | Extraído |
| 3 | MOSI | SMD | Rect | -8.00 | -3.00 | 2.50 | 1.20 | F.Cu, F.Mask, F.Paste | Extraído |
| 4 | SCK | SMD | Rect | -8.00 | -1.00 | 2.50 | 1.20 | F.Cu, F.Mask, F.Paste | Extraído |
| 5 | NSS | SMD | Rect | -8.00 | 1.00 | 2.50 | 1.20 | F.Cu, F.Mask, F.Paste | Extraído |
| 6 | RESET | SMD | Rect | -8.00 | 3.00 | 2.50 | 1.20 | F.Cu, F.Mask, F.Paste | Extraído |
| 7 | DIO5 | SMD | Rect | -8.00 | 5.00 | 2.50 | 1.20 | F.Cu, F.Mask, F.Paste | Extraído |
| 8 | GND | SMD | Rect | -8.00 | 7.00 | 2.50 | 1.20 | F.Cu, F.Mask, F.Paste | Extraído |
| 9 | ANT | SMD | Rect | 8.00 | 7.00 | 2.50 | 1.20 | F.Cu, F.Mask, F.Paste | Extraído |
| 10 | GND | SMD | Rect | 8.00 | 5.00 | 2.50 | 1.20 | F.Cu, F.Mask, F.Paste | Extraído |
| 11 | DIO3 | SMD | Rect | 8.00 | 3.00 | 2.50 | 1.20 | F.Cu, F.Mask, F.Paste | Extraído |
| 12 | DIO4 | SMD | Rect | 8.00 | 1.00 | 2.50 | 1.20 | F.Cu, F.Mask, F.Paste | Extraído |
| 13 | 3.3V | SMD | Rect | 8.00 | -1.00 | 2.50 | 1.20 | F.Cu, F.Mask, F.Paste | Extraído |
| 14 | DIO0 | SMD | Rect | 8.00 | -3.00 | 2.50 | 1.20 | F.Cu, F.Mask, F.Paste | Extraído |
| 15 | DIO1 | SMD | Rect | 8.00 | -5.00 | 2.50 | 1.20 | F.Cu, F.Mask, F.Paste | Extraído |
| 16 | DIO2 | SMD | Rect | 8.00 | -7.00 | 2.50 | 1.20 | F.Cu, F.Mask, F.Paste | Extraído |

## 17. Dados para o símbolo (KiCad)
| Pino nº | Nome | Tipo elétrico (KiCad) | Grupo/lado | Observações |
| ------ | ------ | ------ | ------ | ------ |
| 1 | GND | Power input | Esquerda (Alimentação) | Conectar ao GND da PCB |
| 2 | MISO | Output | Direita (SPI) | Saída de dados SPI |
| 3 | MOSI | Input | Esquerda (SPI) | Entrada de dados SPI |
| 4 | SCK | Input | Esquerda (SPI) | Clock do barramento SPI |
| 5 | NSS | Input | Esquerda (SPI) | Chip select ativo em nível baixo |
| 6 | RESET | Input | Esquerda (Controle) | Reset ativo em nível baixo |
| 7 | DIO5 | Bidirectional | Direita (Interrupções) | Interrupção genérica / ClkOut |
| 8 | GND | Power input | Esquerda (Alimentação) | Conectar ao GND da PCB |
| 9 | ANT | Passive | Direita (RF) | Conexão de antena 50 Ω |
| 10 | GND | Power input | Esquerda (Alimentação) | Conectar ao GND da PCB |
| 11 | DIO3 | Bidirectional | Direita (Interrupções) | Interrupção de CAD / ValidHeader |
| 12 | DIO4 | Bidirectional | Direita (Interrupções) | Interrupção de CadDetected / PllLock |
| 13 | 3.3V | Power input | Cima (Alimentação) | Alimentação 1.8 V a 3.7 V |
| 14 | DIO0 | Output | Direita (Interrupções) | Interrupção principal (RxDone/TxDone) |
| 15 | DIO1 | Bidirectional | Direita (Interrupções) | Interrupção de RxTimeout |
| 16 | DIO2 | Bidirectional | Direita (Interrupções) | Interrupção de FHSS |

---
# PARTE F – BIBLIOTECA BARE-METAL

## 18. Requisitos da biblioteca bare-metal
### 18.1 Camada de portabilidade
- `rfm95_spi_transfer(uint8_t tx, uint8_t *rx)`: Transferência SPI full-duplex de 1 byte.
- `rfm95_cs_write(uint8_t level)`: Controle do pino NSS (0 = selecionado, 1 = deselecionado).
- `rfm95_reset_write(uint8_t level)`: Controle do pino RESET (0 = ativo, 1 = inativo).
- `rfm95_delay_ms(uint32_t ms)`: Atraso em milissegundos.

### 18.2 API Mínima sugerida
```c
int rfm95_init(void);
int rfm95_set_frequency(uint32_t freq_hz);
int rfm95_set_tx_power(int8_t power_dbm);
int rfm95_send_packet(const uint8_t *payload, uint8_t len);
int rfm95_receive_packet(uint8_t *buffer, uint8_t *len, int16_t *rssi, int8_t *snr);
```

## 19. Alertas e pontos de atenção
- ⚠️ **Níveis Lógicos:** Os pinos de I/O do RFM95W suportam no máximo VDD (3,7 V). Nunca conecte diretamente a microcontroladores de 5 V sem conversor de nível lógico.
- ⚠️ **Antena Obrigatória:** NUNCA transmita sem uma antena casada em 50 Ω conectada ao pino 9 (ANT). Transmitir sem antena pode danificar permanentemente o PA interno.
- ⚠️ **Surtos de Corrente:** O pulso de corrente durante a transmissão em +20 dBm atinge 120–130 mA. Certifique-se de que a linha de 3,3 V suporta essa transição.

## 20. Informações não encontradas
- Registradores avançados dos modos FSK e OOK foram omitidos por foco na modulação LoRa usada na telemetria.
