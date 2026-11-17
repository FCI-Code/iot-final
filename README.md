# Estação de Monitoramento de Cajueiros — ESP8266

Mede temperatura, umidade, pressão, qualidade do ar e chuva, avisa com LED e buzzer e estima o risco de antracnose e oídio. Leituras e alertas saem no monitor serial (`idf.py monitor`).

## Ligações (NodeMCU)

Pinagem do protoboard, levantada com o firmware de diagnóstico em 16/11/2026:

| Componente | Pino ESP8266 | Observação |
|---|---|---|
| BMP180 — SDA / SCL | D2 (GPIO 4) / D1 (GPIO 5) | I2C, endereço 0x77 |
| DHT11 — DATA | D4 (GPIO 2) | |
| MQ-135 — AO | A0 | única entrada analógica da ESP8266 |
| Sensor de chuva — DO | D5 (GPIO 14) | LOW = molhado |
| LED de chuva | D6 (GPIO 12) | |
| Buzzer ativo | D7 (GPIO 13) | apita com o pino em HIGH |

O D0 só tem o LED da própria placa; D3 e D8 estão livres. Não há relé, sensor de solo nem LDR, então a irrigação automática da versão original foi retirada.

## Estrutura

```
CMakeLists.txt
sdkconfig.defaults  printf com float, console a 115200, flash de 4 MB
main/
  config.h     pinos, limiares e calibração
  sensores.c   DHT11, BMP180 (I2C) e MQ-135 (A0)
  main.c       chuva, LED, buzzer, riscos e alertas
ferramentas/
  ver-estacao.bat   abre o monitor serial (COM11, 115200) com dois cliques
  mapeador-pinos/   firmware de diagnóstico que descobre o que está ligado em cada pino
```

Feito em C puro com o [ESP8266_RTOS_SDK](https://github.com/espressif/ESP8266_RTOS_SDK) v3.4, sem bibliotecas externas. A versão original para ESP32 (ESP-IDF) está no commit `f75a21a`.

## Compilar e gravar

Requer o ESP8266_RTOS_SDK v3.4, o toolchain `xtensa-lx106-elf` (gcc 8.4.0, esp-2020r3), CMake, Ninja e, no Windows, o `mconf-idf`. Com `IDF_PATH` apontando para o SDK e as ferramentas no `PATH`:

```sh
python $IDF_PATH/tools/idf.py build
python $IDF_PATH/tools/idf.py -p COM11 flash monitor
```

No Windows, se a pasta do projeto tiver um caminho longo, use um diretório de build curto com `-B`, por exemplo `-B C:\b8266`.

## Ver as leituras

Dê dois cliques em `ferramentas/ver-estacao.bat` ou, no PowerShell, com o pyserial instalado:

```sh
python -m serial.tools.miniterm --raw --eol LF COM11 115200
```

Para sair, `Ctrl + ]`. A cada 5 s sai uma linha como:

```
T=26.2C UR=42% DPV=1.97kPa P=997.4hPa Ar=89ppm(358mV Rs=129.4k) Chuva=nao Antracnose=baixo Oidio=baixo
```

| Campo | Origem | Significado |
|---|---|---|
| `T`, `UR` | DHT11 | temperatura (°C) e umidade relativa (%) |
| `DPV` | calculado | déficit de pressão de vapor (kPa) |
| `P` | BMP180 | pressão ao nível do mar (hPa) |
| `Ar` | MQ-135 | qualidade do ar (ppm); entre parênteses, tensão no A0 e Rs para calibração |
| `Chuva` | sensor de chuva | `sim` / `nao` |
| `Antracnose`, `Oidio` | calculado | risco: `baixo`, `moderado` ou `alto` |

`nan` indica sensor sem leitura, acompanhado de `[ALERTA] falha_sensor: ...`.

## Mapeador de pinos

`ferramentas/mapeador-pinos` testa cada GPIO, varre o I2C, lê o A0 e procura um DHT11/DHT22. Depois fica em modo monitor e aceita comandos pela serial (`D6=1`, `D6=0`, `D7=t` para tom, `D6=i` para voltar a entrada), útil para descobrir onde estão LEDs, buzzer e relé. Compila e grava como o projeto principal.

## Primeiros passos

1. Ajuste `ALTITUDE_M` e os limiares em `main/config.h`.
2. Calibre o MQ-135: deixe-o ligado ~24 h em ar limpo, anote o `Rs=..k` do monitor e use `MQ135_R0 = Rs / 0,69`. O valor atual (113 k) é provisório.
3. Se o AO do MQ-135 passar por um divisor antes do A0, ajuste `MQ135_FATOR_DIVISOR`.

## Indicadores agronômicos

Valores indicativos, a ajustar com um agrônomo:

- **DPV**: "sede" do ar; alto indica estresse hídrico.
- **Molhamento foliar**: tempo contínuo com chuva ou UR ≥ 90 %.
- **Antracnose**: risco alto com folhas molhadas por 6 h ou mais entre 22 e 32 °C.
- **Oídio**: UR elevada sem chuva entre 18 e 28 °C.

Alertas (`estresse_calor` ≥ 38 °C, `ar_seco` UR < 30 %, `risco_antracnose_alto`, `falha_sensor`) repetem no máximo uma vez por hora.

## Próximos passos

- **Integração via Wi-Fi + MQTT/JSON**: publicar telemetria e alertas, receber comandos remotos (alterar configuração salva na flash), status online/offline com Last Will e horário via NTP. Usar broker próprio com autenticação.
- **Irrigação**: com um relé e um sensor de solo, reativar a irrigação automática da versão ESP32 (commit `f75a21a`).
