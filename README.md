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

## Próximos passos

- **Integração via Wi-Fi + MQTT/JSON**: publicar telemetria e alertas, receber comandos remotos (irrigar, parar, alterar configuração salva na flash), status online/offline com Last Will e horário via NTP. Usar broker próprio com autenticação, já que o tópico de comando aciona a bomba.
