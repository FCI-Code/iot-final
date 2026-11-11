// =====================================================================
//  config.h — Configurações da Estação de Monitoramento de Cajueiros
//  Edite este arquivo antes de gravar na ESP32.
// =====================================================================
#pragma once

// ---------------------------------------------------------------------
//  Rede Wi-Fi
// ---------------------------------------------------------------------
#define WIFI_SSID      "SUA_REDE"
#define WIFI_SENHA     "SUA_SENHA"

// ---------------------------------------------------------------------
//  Broker MQTT
//  ATENÇÃO: brokers públicos (hivemq, mosquitto.org) servem só para
//  teste. Qualquer pessoa pode publicar no tópico de comando e ligar a
//  bomba. Em campo, use um broker próprio com usuário e senha.
// ---------------------------------------------------------------------
#define MQTT_HOST      "broker.hivemq.com"
#define MQTT_PORTA     1883
#define MQTT_USUARIO   ""          // vazio = sem autenticação
#define MQTT_SENHA     ""
#define MQTT_TOPICO_BASE "pid-iot/caju"   // tópicos: <base>/<id>/...

// ID do dispositivo. Vazio = gerado a partir do MAC (ex.: caju-a1b2c3)
#define DISPOSITIVO_ID ""

// ---------------------------------------------------------------------
//  Horário (NTP) — Ceará: UTC-3, sem horário de verão
// ---------------------------------------------------------------------
#define FUSO_SEGUNDOS  (-3 * 3600)
#define NTP_SERVIDOR_1 "a.st1.ntp.br"
#define NTP_SERVIDOR_2 "pool.ntp.org"

// ---------------------------------------------------------------------
//  Pinos (ESP32 DevKit V1)
//  Entradas analógicas só no ADC1 (GPIO 32–39): o ADC2 não funciona
//  com o Wi-Fi ligado.
// ---------------------------------------------------------------------
#define PINO_DHT          4    // DHT11 (dados)
#define TIPO_DHT          DHT11
#define PINO_I2C_SDA      21   // BMP180
#define PINO_I2C_SCL      22
#define PINO_MQ135        34   // MQ-135 AO (via divisor de tensão!)
#define PINO_SOLO         32   // Sensor capacitivo de umidade do solo
#define PINO_LDR          33   // LDR (luminosidade)
#define PINO_CHUVA        27   // Sensor de chuva DO (LOW = molhado)
#define PINO_LED_CHUVA    25   // LED de alerta de chuva
#define PINO_BUZZER       26   // Buzzer piezo
#define PINO_RELE         23   // Relé da bomba / válvula de irrigação
#define PINO_LED_STATUS   2    // LED azul da placa (aceso = MQTT ok)

#define RELE_ATIVO_EM_LOW true // maioria dos módulos de relé liga com LOW

// ---------------------------------------------------------------------
//  Sensores
// ---------------------------------------------------------------------
#define ALTITUDE_M 110.0       // altitude do local (m) p/ pressão ao nível do mar

// MQ-135 — mesmos parâmetros da estação original (recalibre o R0!)
#define MQ135_M      -0.3376f
#define MQ135_B       0.7165f
#define MQ135_R0      10.55f   // kΩ, medido em ar limpo
#define MQ135_RL      10.0f    // kΩ, resistor de carga do módulo
#define MQ135_VCC     5.0f     // o módulo é alimentado em 5 V
// O AO do módulo chega a 5 V. Use divisor (ex.: 10k em série + 20k p/ GND)
// e informe o fator: Vreal = Vlido * FATOR. Com 10k/20k → 1.5
#define MQ135_FATOR_DIVISOR 1.5f

// ---------------------------------------------------------------------
//  Valores padrão (podem ser alterados via MQTT e ficam salvos na flash)
// ---------------------------------------------------------------------
#define PADRAO_INTERVALO_TELEMETRIA_S   30
#define PADRAO_LIMIAR_SOLO_SECO         35.0f  // % — abaixo disso, irriga
#define PADRAO_LIMIAR_SOLO_ALVO         60.0f  // % — para a irrigação
#define PADRAO_DURACAO_MAX_IRRIGACAO_S  180    // trava de segurança
#define PADRAO_INTERVALO_MIN_IRRIGACAO_S 1800  // tempo mínimo entre regas
#define PADRAO_MODO_AUTO                true
// Calibração do sensor de solo: leia o valor bruto no ar (seco) e num
// copo d'água (úmido) e coloque aqui ou envie via MQTT.
#define PADRAO_SOLO_BRUTO_SECO   3200
#define PADRAO_SOLO_BRUTO_UMIDO  1300
