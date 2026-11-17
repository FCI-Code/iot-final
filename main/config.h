#pragma once

// Pinos da NodeMCU (ESP8266), conforme o protoboard montado
#define PINO_I2C_SDA    4    // D2 — BMP180
#define PINO_I2C_SCL    5    // D1
#define PINO_DHT        2    // D4 — DHT11
#define PINO_CHUVA      14   // D5 — saída digital do sensor de chuva, LOW = molhado
#define PINO_LED_CHUVA  12   // D6
#define PINO_BUZZER     13   // D7 — buzzer ativo, apita em HIGH
// MQ-135 no A0 (única entrada analógica)

#define ALTITUDE_M 110.0f

// A0 da NodeMCU: divisor 220k/100k na placa, 1023 ≈ 3,2 V no pino
#define A0_MV_FUNDO_ESCALA 3200.0f

// MQ-135: recalibre o R0 em ar limpo, após ~24 h ligado:
// R0 = Rs mostrado no monitor / 0,69 (equivale a ~400 ppm de CO2 com esta curva)
#define MQ135_M      -0.3376f
#define MQ135_B       0.7165f
#define MQ135_R0      113.0f   // kΩ — provisório (medido em 16/11/2026 sem pré-aquecimento)
#define MQ135_RL      10.0f    // kΩ
#define MQ135_VCC     5.0f
// AO ligado direto no A0; use 1.5 se houver divisor 10k/20k entre eles
#define MQ135_FATOR_DIVISOR 1.0f
