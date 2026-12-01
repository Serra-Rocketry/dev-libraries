## Our own library of development tools

### Biblioteca `microsd` (ESP-IDF)

O componente [`embedded/components/microsd`](embedded/components/microsd/) é um wrapper de registro de dados de voo em cartão MicroSD (SPI + FAT32), construído sobre o stack oficial `esp_vfs_fat_sdspi` do ESP-IDF. Ele abstrai a montagem/desmontagem do cartão, cria arquivos CSV sequenciais no formato 8.3 (`FLT_0001.CSV`..`FLT_9999.CSV`) alinhados à telemetria de voo, utiliza buffer de escrita de 4 KB com sincronização física periódica (`fflush` + `fsync`) e garante degradação graciosa caso o cartão esteja ausente ou com falha — permitindo que o restante da aviônica e a telemetria RF continuem operando normalmente.

Mais detalhes sobre a API, pinagem (módulo breakout ou conector SMD) e o projeto de exemplo [`embedded/examples/test_microsd`](embedded/examples/test_microsd/) estão documentados em [`embedded/README.md`](embedded/README.md).
