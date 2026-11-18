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
  apresentar.bat    compila, grava na placa e abre o monitor (dois cliques)
  ver-estacao.bat   abre o monitor serial (COM11) com dois cliques
  ver-estacao.py    monitor que coloca data e hora do PC em cada linha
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

## Apresentar (placa compartilhada)

Como todos usam a mesma placa, ela pode estar com outro firmware gravado. Nesse caso o monitor mostra caracteres estranhos, porque o outro programa fala em outra velocidade serial. Para não depender do que estava lá, dê dois cliques em `ferramentas/apresentar.bat`: ele compila, grava o firmware da estação e abre o monitor, reiniciando a placa para mostrar as primeiras leituras. Para outra porta: `apresentar.bat COM5`. Os caminhos do Python e do SDK ficam no início do arquivo.

O `ver-estacao.py` também avisa quando os dados chegam ilegíveis e explica o erro quando a porta está ocupada ou não existe.

## Ver as leituras

Dê dois cliques em `ferramentas/ver-estacao.bat` ou, no PowerShell, com o pyserial instalado:

```sh
python ferramentas/ver-estacao.py COM11
```

Para sair, `Ctrl + C`. A ESP não tem relógio, então o horário de cada linha vem do PC:

```
17/11/2026 14:02:10 [CLIMA] T=26.2C UR=42% DPV=1.97kPa Chuva=nao Antracnose=baixo Oidio=baixo
17/11/2026 14:02:10 [AR] 89ppm (358mV Rs=129.4k)
17/11/2026 14:02:10 [PRESSAO] 997.4hPa
```

Cada grupo tem o próprio intervalo, definido no início de `main/main.c`. Todos são lidos logo ao ligar.

| Log | Sensor | Intervalo | Campos |
|---|---|---|---|
| `[CLIMA]` | DHT11 | 1 min (`INTERVALO_CLIMA_MS`) | `T` (°C), `UR` (%), `DPV` (kPa), `Chuva`, riscos de `Antracnose` e `Oidio` |
| `[AR]` | MQ-135 | 5 min (`INTERVALO_AR_MS`) | ppm; entre parênteses, tensão no A0 e Rs para calibração |
| `[PRESSAO]` | BMP180 | 15 min (`INTERVALO_PRESSAO_MS`) | pressão ao nível do mar (hPa) |
| `[ALERTA] chuva_inicio` / `chuva_fim` | sensor de chuva | na hora em que muda | — |

`nan` indica sensor sem leitura, acompanhado de `[ALERTA] falha_sensor: <sensor>`.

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
