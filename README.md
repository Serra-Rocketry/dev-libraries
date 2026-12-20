## Our own library of development tools

### Biblioteca `microsd` (ESP-IDF)

O componente [`embedded/components/microsd`](embedded/components/microsd/) é um wrapper de registro de dados de voo em cartão MicroSD (SPI + FAT32), construído sobre o stack oficial `esp_vfs_fat_sdspi` do ESP-IDF. Ele abstrai a montagem/desmontagem do cartão, cria arquivos CSV sequenciais no formato 8.3 (`FLT_0001.CSV`..`FLT_9999.CSV`) alinhados à telemetria de voo, utiliza buffer de escrita de 4 KB com sincronização física periódica (`fflush` + `fsync`) e garante degradação graciosa caso o cartão esteja ausente ou com falha — permitindo que o restante da aviônica e a telemetria RF continuem operando normalmente.

Mais detalhes sobre a API, pinagem (módulo breakout ou conector SMD) e o projeto de exemplo [`embedded/examples/test_microsd`](embedded/examples/test_microsd/) estão documentados em [`embedded/README.md`](embedded/README.md).

### Biblioteca `bmp280` (ESP-IDF)

O componente [`embedded/components/bmp280`](embedded/components/bmp280/) implementa o driver I2C do barômetro Bosch BMP280 (atuando como barômetro secundário/backup do BMP390 na aviônica), recebendo `i2c_master_dev_handle_t` da aplicação no mesmo padrão do `sensor_lsm6ds3`. Inclui validação de Chip ID (`0x58`, rejeitando BME280 `0x60`), soft reset, leitura de calibração NVM, fórmulas de compensação do datasheet Bosch e cálculo de altitude relativa à pressão de referência do launchpad. O exemplo [`embedded/examples/test_bmp280`](embedded/examples/test_bmp280/) já inclui um self-test com o vetor oficial do datasheet.

### Biblioteca `rfm95w` / `PLACALORA` (ESP-IDF + KiCad)

O componente [`embedded/components/rfm95w`](embedded/components/rfm95w/) implementa o driver SPI do transceptor LoRa HopeRF RFM95W (SX1276, 915 MHz) compatível com a placa adaptadora [`PLACALORA`](kicad/footprints/PLACALORA.pretty/PLACALORA.kicad_mod). Recebe `spi_device_handle_t` da aplicação, valida `RegVersion = 0x12`, configura `PA_BOOST` (2–20 dBm), `LowDataRateOptimize` automático e TX/RX com cálculo de RSSI/SNR, acompanhado pelo exemplo [`embedded/examples/test_rfm95w`](embedded/examples/test_rfm95w/). A documentação de hardware, pinagem dos headers J1/J2, decisão dos 4 pads `18` (`SMA_GND`) e checklist de conferência com paquímetro da `PLACALORA` estão em [`kicad/README.md`](kicad/README.md).

 No monitor serial, confira [SELF-TEST] Datasheet Bosch ... -> OK, Niveis idle: SDA=1 SCL=1, Chip ID = 0x58 (BMP280), Alt AGL estabilizando próximo de 0,00m após a calibração e, para fechar o checklist, compare a leitura de pressão/altitude em dois dias diferentes no mesmo local (e levantando o sensor ~1m para verificar a resposta de Alt AGL).
