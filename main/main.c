// Estação de monitoramento de cajueiros — ESP8266 (ESP8266_RTOS_SDK)
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "config.h"
#include "sensores.h"

// Intervalo de leitura e log de cada sensor (a chuva é logada só quando muda)
#define INTERVALO_CLIMA_MS   60000    // DHT11: temperatura, umidade, DPV e riscos — 1 min
#define INTERVALO_AR_MS      300000   // MQ-135: qualidade do ar — 5 min
#define INTERVALO_PRESSAO_MS 900000   // BMP180: pressão — 15 min
#define DEBOUNCE_CHUVA_MS    2000
#define COOLDOWN_ALERTA_MS   3600000LL

static float temp_ar, umid_ar, dpv, pressao_mar, ppm;
static int mq135_mv;
static float mq135_rs;
static bool bmp_ok, chovendo;

static int64_t molhamento_ms;
static const char *risco_antracnose = "baixo", *risco_oidio = "baixo";

static int bipes_restantes;
static bool buzzer_ligado;
static int64_t buzzer_marca;

typedef struct { const char *tipo; int64_t ultimo; bool ativo; } alerta_t;
static alerta_t a_calor = {.tipo = "estresse_calor"}, a_ar_seco = {.tipo = "ar_seco"},
                a_antracnose = {.tipo = "risco_antracnose_alto"}, a_falha_dht = {.tipo = "falha_sensor"},
                a_falha_bmp = {.tipo = "falha_sensor"}, a_falha_mq = {.tipo = "falha_sensor"};

static void avaliar_cultura(void);

static int64_t agora_ms(void) {
  return esp_timer_get_time() / 1000;
}

static void valerta(const char *tipo, const char *fmt, va_list args) {
  printf("[ALERTA] %s: ", tipo);
  vprintf(fmt, args);
  printf("\n");
}

static void alerta(const char *tipo, const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  valerta(tipo, fmt, args);
  va_end(args);
}

// Dispara ao entrar na condição e repete no máximo 1x/h enquanto ela persistir
static void verificar_alerta(alerta_t *a, bool condicao, const char *fmt, ...) {
  if (!condicao) { a->ativo = false; return; }
  if (!a->ativo || agora_ms() - a->ultimo >= COOLDOWN_ALERTA_MS) {
    va_list args;
    va_start(args, fmt);
    valerta(a->tipo, fmt, args);
    va_end(args);
    a->ultimo = agora_ms();
  }
  a->ativo = true;
}

// Buzzer ativo: basta ligar e desligar o pino
static void atualizar_buzzer(void) {
  if (bipes_restantes <= 0) return;
  int64_t agora = agora_ms();
  if (!buzzer_ligado && agora - buzzer_marca >= 200) {
    gpio_set_level(PINO_BUZZER, buzzer_ligado = true);
    buzzer_marca = agora;
  } else if (buzzer_ligado && agora - buzzer_marca >= 300) {
    gpio_set_level(PINO_BUZZER, buzzer_ligado = false);
    buzzer_marca = agora;
    bipes_restantes--;
  }
}

// true quando já passou o intervalo desde a última vez (e na primeira chamada)
static bool hora_de(int64_t *ultima, int64_t intervalo) {
  if (*ultima >= 0 && agora_ms() - *ultima < intervalo) return false;
  *ultima = agora_ms();
  return true;
}

static void ler_clima(void) {
  ler_dht11(&temp_ar, &umid_ar);
  // DPV pela equação de Tetens
  dpv = isnan(temp_ar) || isnan(umid_ar) ? NAN
      : 0.6108f * expf(17.27f * temp_ar / (temp_ar + 237.3f)) * (1.0f - umid_ar / 100.0f);
  avaliar_cultura();
  printf("[CLIMA] T=%.1fC UR=%.0f%% DPV=%.2fkPa Chuva=%s Antracnose=%s Oidio=%s\n",
         temp_ar, umid_ar, dpv, chovendo ? "sim" : "nao", risco_antracnose, risco_oidio);
}

static void ler_ar(void) {
  ppm = ler_ppm(&mq135_mv, &mq135_rs);
  verificar_alerta(&a_falha_mq, isnan(ppm), "MQ-135");
  printf("[AR] %.0fppm (%dmV Rs=%.1fk)\n", ppm, mq135_mv, mq135_rs);
}

static void ler_pressao(void) {
  pressao_mar = ler_pressao_mar();
  verificar_alerta(&a_falha_bmp, isnan(pressao_mar), "BMP180");
  printf("[PRESSAO] %.1fhPa\n", pressao_mar);
}

static void atualizar_chuva(void) {
  static bool ultimo;
  static int64_t desde;
  bool molhado = gpio_get_level(PINO_CHUVA) == 0;
  if (molhado != ultimo) { ultimo = molhado; desde = agora_ms(); }
  if (molhado == chovendo || agora_ms() - desde < DEBOUNCE_CHUVA_MS) return;

  chovendo = molhado;
  gpio_set_level(PINO_LED_CHUVA, chovendo);
  if (chovendo) {
    bipes_restantes = 3;
    alerta("chuva_inicio", "chuva detectada");
  } else {
    alerta("chuva_fim", "chuva cessou");
  }
}

// Limiares indicativos — ajustar com agrônomo
static void avaliar_cultura(void) {
  if (chovendo || umid_ar >= 90) molhamento_ms += INTERVALO_CLIMA_MS;
  else molhamento_ms = 0;

  float t = temp_ar, ur = umid_ar;
  bool dht_ok = !isnan(t) && !isnan(ur);

  risco_antracnose = "baixo";
  if (dht_ok && t >= 22 && t <= 32) {
    if (molhamento_ms >= 6 * 3600000LL) risco_antracnose = "alto";
    else if (ur >= 85 || chovendo) risco_antracnose = "moderado";
  }

  risco_oidio = "baixo";
  if (dht_ok && !chovendo && ur >= 70 && t >= 18 && t <= 28) risco_oidio = ur >= 80 ? "alto" : "moderado";

  verificar_alerta(&a_antracnose, strcmp(risco_antracnose, "alto") == 0, "folhas molhadas por mais de 6 h");
  verificar_alerta(&a_calor, dht_ok && t >= 38, "temperatura em %.1f C", t);
  verificar_alerta(&a_ar_seco, dht_ok && ur < 30, "umidade relativa em %.0f%%", ur);
  verificar_alerta(&a_falha_dht, !dht_ok, "DHT11");
}

static void iniciar_atuadores(void) {
  gpio_set_level(PINO_LED_CHUVA, 0);
  gpio_set_level(PINO_BUZZER, 0);
  gpio_config(&(gpio_config_t){.pin_bit_mask = BIT(PINO_LED_CHUVA) | BIT(PINO_BUZZER), .mode = GPIO_MODE_OUTPUT});
  gpio_set_level(PINO_LED_CHUVA, 0);
  gpio_set_level(PINO_BUZZER, 0);
  // O módulo de chuva tem pull-up próprio; o interno evita leitura flutuante sem ele
  gpio_config(&(gpio_config_t){
    .pin_bit_mask = BIT(PINO_CHUVA),
    .mode = GPIO_MODE_INPUT,
    .pull_up_en = GPIO_PULLUP_ENABLE,
  });
}

void app_main(void) {
  iniciar_atuadores();
  bmp_ok = sensores_iniciar();
  printf(bmp_ok ? "BMP180 ok\n" : "Falha ao iniciar o BMP180\n");
  vTaskDelay(pdMS_TO_TICKS(1500));  // o DHT11 precisa de ~1 s após ligar antes da primeira leitura

  int64_t ultimo_clima = -1, ultimo_ar = -1, ultima_pressao = -1;
  while (true) {
    atualizar_chuva();
    atualizar_buzzer();

    if (hora_de(&ultimo_clima, INTERVALO_CLIMA_MS)) ler_clima();
    if (hora_de(&ultimo_ar, INTERVALO_AR_MS)) ler_ar();
    if (hora_de(&ultima_pressao, INTERVALO_PRESSAO_MS)) ler_pressao();
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
