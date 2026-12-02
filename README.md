# Estação de Monitoramento de Cajueiros — ESP32

Mede clima, solo e luz, irriga automaticamente (bloqueado durante chuva) e estima o risco de antracnose e oídio. Leituras e alertas saem no monitor serial (`idf.py monitor`).

## Ligações

| Componente | Pino ESP32 | Observação |
|---|---|---|
| DHT11 — DATA | GPIO 4 | 3V3, pull-up de 10k |
| BMP180 — SDA / SCL | GPIO 21 / 22 | 3V3 |
| MQ-135 — AO | GPIO 34 | Módulo em 5 V. Divisor: AO → 10k → GPIO34 → 20k → GND |
| Umidade do solo (capacitivo) — AO | GPIO 32 | 3V3 |
| LDR | GPIO 33 | LDR do 3V3 ao GPIO33 + 10k ao GND |
| Sensor de chuva — DO | GPIO 27 | LOW = molhado |
| LED de chuva | GPIO 25 | resistor de 220 Ω |
| Buzzer piezo | GPIO 26 | |
| Relé da bomba | GPIO 23 | ativo em LOW (`RELE_ATIVO_EM_LOW`) |

## Estrutura

```
CMakeLists.txt
main/
  config.h     pinos, limiares e calibração
  sensores.c   DHT11, BMP180 (I2C) e leituras do ADC
  main.c       chuva, buzzer, irrigação, riscos e alertas
```

Feito em C puro com ESP-IDF v5.2+, sem bibliotecas externas.

## Compilar e gravar

```sh
idf.py set-target esp32
idf.py build flash monitor
```

## Primeiros passos

1. Ajuste `ALTITUDE_M` e os limiares em `main/config.h`.
2. Calibre o solo: anote o valor bruto `Solo=..%(XXXX)` no monitor com o sensor no ar e depois na água, e preencha `SOLO_BRUTO_SECO/UMIDO`.
3. Recalibre o `MQ135_R0` em ar limpo após ~24 h de aquecimento.

## Irrigação

- Liga quando o solo fica abaixo de `LIMIAR_SOLO_SECO`, sem chuva e após `INTERVALO_MIN_IRRIGACAO_S` desde a última rega.
- Desliga ao atingir `LIMIAR_SOLO_ALVO`, ao fim de `DURACAO_MAX_IRRIGACAO_S`, com chuva ou falha do sensor de solo.
- O relé é desligado antes de qualquer outra inicialização.

## Indicadores agronômicos

Valores indicativos, a ajustar com um agrônomo:

- **DPV**: "sede" do ar; alto com solo seco indica estresse hídrico.
- **Molhamento foliar**: tempo contínuo com chuva ou UR ≥ 90 %.
- **Antracnose**: risco alto com folhas molhadas por 6 h ou mais entre 22 e 32 °C.
- **Oídio**: UR elevada sem chuva entre 18 e 28 °C.

Alertas (`solo_seco`, `estresse_calor` ≥ 38 °C, `ar_seco` UR < 30 %, `risco_antracnose_alto`, `falha_sensor`) repetem no máximo uma vez por hora.

## Referências

- https://repositorio.ufrn.br/server/api/core/bitstreams/c1e4c3e1-ee7a-4008-be95-ccc207d6618a/content
- https://congressos.ifsp.edu.br/conict/article/view/994
- https://repositorio.ufrn.br/server/api/core/bitstreams/0efd4c2d-651d-43fa-8bba-5feb63a92951/content
- https://repositorio.ufrn.br/server/api/core/bitstreams/3414a0d3-34e7-41a6-ad04-0a174984087f/content
- https://recital.almenara.ifnmg.edu.br/recital/article/view/310
- https://repositorio.ufrn.br/server/api/core/bitstreams/a116ade2-231c-4cb0-a761-60890ce006fb/content
- https://www.researchgate.net/profile/Camillo-Delfino/publication/384097470_OBTENCAO_DE_POLIURETANOS_RIGIDOS_EXPANDIDOS_A_PARTIR_DO_LIQUIDO_DA_CASTANHA-DE-CAJU_HIDROXILADO/links/66ea76b201cba963bf265d9f/OBTENCAO-DE-POLIURETANOS-RIGIDOS-EXPANDIDOS-A-PARTIR-DO-LIQUIDO-DA-CASTANHA-DE-CAJU-HIDROXILADO.pdf
