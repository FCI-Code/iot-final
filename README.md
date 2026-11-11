# Estação de Monitoramento — ESP32

## Ligações

| Componente                         | Pino ESP32 | Observação |
|------------------------------------|-----------|------------|
| DHT11 — DATA                       | GPIO 4    | 3V3, resistor de 10k de pull-up |
| BMP180 — SDA / SCL                 | GPIO 21 / 22 | 3V3 |
| MQ-135 — AO                        | GPIO 34   | Módulo em 5 V. **Divisor:** AO → 10k → GPIO34 → 20k → GND |
| Sensor de umidade do solo (capacitivo) — AO | GPIO 32 | 3V3 |
| LDR                                | GPIO 33   | LDR do 3V3 ao GPIO33 + 10k do GPIO33 ao GND |
| Sensor de chuva — DO               | GPIO 27   | LOW = molhado (igual à estação original) |
| LED de chuva                       | GPIO 25   | com resistor de 220 Ω |
| Buzzer piezo                       | GPIO 26   | |
| Relé da bomba / solenoide          | GPIO 23   | Ativo em LOW por padrão (`RELE_ATIVO_EM_LOW`) |
| LED de status                      | GPIO 2    | LED da própria placa; aceso = MQTT conectado |

## Bibliotecas

Instalar pelo Gerenciador de Bibliotecas da Arduino IDE:

- **DHT sensor library** (Adafruit) e **Adafruit Unified Sensor**
- **SFE_BMP180** (zip, como indicado no README do repositório)
- **PubSubClient** (Nick O'Leary)
- **ArduinoJson** (Benoit Blanchon), versão 7

Placa: pacote **esp32** da Espressif → "ESP32 Dev Module".

## Primeiros passos

1. Edite `config.h`: Wi-Fi, broker MQTT e `ALTITUDE_M`.
2. **Calibre o solo:** grave o firmware, deixe o sensor no ar e anote o
   valor `Solo=..%(XXXX)` no Monitor Serial (seco); depois mergulhe-o em
   água até a linha e anote de novo (úmido). Coloque os valores em
   `PADRAO_SOLO_BRUTO_SECO/UMIDO` ou envie pelo comando `config`.
3. **Recalibre o R0 do MQ-135** em ar limpo após ~24 h de aquecimento.
4. Abra o Monitor Serial a 115200 baud.

A estação continua funcionando sem Wi-Fi: leituras, alarme de chuva e
irrigação automática não dependem da rede.

## Contrato MQTT (integração com outros sistemas)

Base dos tópicos: `pid-iot/caju/<id>` — o `<id>` vem de `DISPOSITIVO_ID`
ou é gerado pelo MAC (ex.: `caju-a1b2c3`, aparece no Serial ao ligar).

| Tópico                       | Direção    | Retido | Conteúdo |
|------------------------------|-----------|--------|----------|
| `.../telemetria`             | ESP → sistemas | não | Leituras completas a cada `intervalo_telemetria_s` |
| `.../alertas`                | ESP → sistemas | não | Eventos (chuva, solo seco, irrigação, calor, doenças, falha de sensor) |
| `.../status`                 | ESP → sistemas | sim | `{"online":true,...}`; o broker publica `{"online":false}` se a ESP cair (Last Will) |
| `.../config`                 | ESP → sistemas | sim | Configuração em uso |
| `.../comando`                | sistemas → ESP | — | Comandos JSON (abaixo) |
| `.../comando/resposta`       | ESP → sistemas | não | Confirmação de cada comando |

### Telemetria (futuro)

```json
{
  "dispositivo": "caju-a1b2c3",
  "ts": "2026-11-10T17:40:00-03:00",
  "uptime_s": 3600,
  "ar": { "temperatura_c": 31.2, "umidade_pct": 62, "dpv_kpa": 1.71, "qualidade_ppm": 412.5 },
  "pressao": { "absoluta_hpa": 1000.4, "nivel_mar_hpa": 1013.5, "temperatura_bmp_c": 31.0 },
  "solo": { "umidade_pct": 42.0, "bruto": 2402 },
  "luz_pct": 88,
  "chuva": false,
  "irrigacao": { "ativa": false, "modo": "auto" },
  "fitossanidade": { "molhamento_h": 0.0, "risco_antracnose": "baixo", "risco_oidio": "baixo" },
  "rssi": -61
}
```

Leituras com falha vêm como `null`. Durante a irrigação, `irrigacao`
também traz `origem` (`auto`/`comando`) e `restante_s`.

### Alertas

```json
{ "dispositivo": "caju-a1b2c3", "ts": "...", "tipo": "solo_seco", "nivel": "aviso", "mensagem": "Umidade do solo em 28%" }
```

Tipos: `chuva_inicio`, `chuva_fim`, `irrigacao_inicio`, `irrigacao_fim`,
`solo_seco`, `estresse_calor` (≥ 38 °C), `ar_seco` (UR < 30 %),
`risco_antracnose_alto`, `falha_sensor`. Alertas de condição contínua
repetem no máximo uma vez por hora.

### Comandos

```json
{ "acao": "irrigar", "duracao_s": 120 }
{ "acao": "parar_irrigacao" }
{ "acao": "publicar_agora" }
{ "acao": "reiniciar" }
{ "acao": "config",
  "intervalo_telemetria_s": 60,
  "limiar_solo_seco": 30, "limiar_solo_alvo": 55,
  "duracao_max_irrigacao_s": 180, "intervalo_min_irrigacao_s": 3600,
  "modo_auto": true,
  "solo_bruto_seco": 3250, "solo_bruto_umido": 1280 }
```

No `config`, envie só os campos que quiser mudar; eles ficam salvos na
flash e sobrevivem a reinícios.

## Lógica de irrigação

- **Liga** (modo auto) quando o solo fica abaixo de `limiar_solo_seco`,
  não está chovendo e já passou `intervalo_min_irrigacao_s` desde a última rega.
- **Desliga** quando o solo atinge `limiar_solo_alvo`, quando o tempo
  máximo acaba, quando começa a chover ou se o sensor de solo falhar.
- Comandos manuais respeitam a duração máxima e são recusados com chuva.
- O relé é desligado antes de qualquer outra inicialização.

## Indicadores agronômicos

Os valores são **indicativos** e devem ser ajustados com um agrônomo:

- **DPV** (déficit de pressão de vapor): mede a "sede" do ar. Valores
  altos com solo seco indicam estresse hídrico.
- **Molhamento foliar**: tempo contínuo com chuva ou UR ≥ 90 %.
- **Antracnose**: risco alto com folhas molhadas por 6 h ou mais entre
  22 e 32 °C; é a doença mais preocupante na floração e frutificação do caju.
- **Oídio**: favorecido por UR elevada sem chuva e temperaturas amenas (18–28 °C).
