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
