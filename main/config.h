#pragma once

#define PINO_DHT        4
#define PINO_I2C_SDA    21
#define PINO_I2C_SCL    22
#define PINO_CHUVA      27   // LOW = molhado
#define PINO_LED_CHUVA  25
#define PINO_BUZZER     26
#define PINO_RELE       23

// Canais do ADC1
#define CANAL_MQ135     6    // GPIO34
#define CANAL_SOLO      4    // GPIO32
#define CANAL_LDR       5    // GPIO33

#define RELE_ATIVO_EM_LOW true

#define ALTITUDE_M 110.0f

// MQ-135: recalibre o R0 em ar limpo
#define MQ135_M      -0.3376f
#define MQ135_B       0.7165f
#define MQ135_R0      10.55f   // kΩ
#define MQ135_RL      10.0f    // kΩ
#define MQ135_VCC     5.0f
// AO chega a 5 V: divisor 10k/20k → Vreal = Vlido * 1.5
#define MQ135_FATOR_DIVISOR 1.5f

#define LIMIAR_SOLO_SECO          35.0f  // % — liga a irrigação
#define LIMIAR_SOLO_ALVO          60.0f  // % — desliga
#define DURACAO_MAX_IRRIGACAO_S   180
#define INTERVALO_MIN_IRRIGACAO_S 1800

// Calibração do solo: leitura bruta no ar (seco) e na água (úmido)
#define SOLO_BRUTO_SECO   3200
#define SOLO_BRUTO_UMIDO  1300
