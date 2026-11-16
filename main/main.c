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

#define INTERVALO_LEITURA_MS 5000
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
                a_antracnose = {.tipo = "risco_antracnose_alto"}, a_falha = {.tipo = "falha_sensor"};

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

static void ler_sensores(void) {
  ler_dht11(&temp_ar, &umid_ar);
  // DPV pela equação de Tetens
  dpv = isnan(temp_ar) || isnan(umid_ar) ? NAN
      : 0.6108f * expf(17.27f * temp_ar / (temp_ar + 237.3f)) * (1.0f - umid_ar / 100.0f);
  pressao_mar = ler_pressao_mar();
  ppm = ler_ppm(&mq135_mv, &mq135_rs);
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
  if (chovendo || umid_ar >= 90) molhamento_ms += INTERVALO_LEITURA_MS;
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
  bool bmp_falhou = isnan(pressao_mar), mq_falhou = isnan(ppm);
  verificar_alerta(&a_falha, !dht_ok || bmp_falhou || mq_falhou, "%s%s%s",
                   dht_ok ? "" : "DHT11 ", bmp_falhou ? "BMP180 " : "", mq_falhou ? "MQ-135" : "");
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

  int64_t ultima_leitura = -INTERVALO_LEITURA_MS;
  while (true) {
    atualizar_chuva();
    atualizar_buzzer();

    if (agora_ms() - ultima_leitura >= INTERVALO_LEITURA_MS) {
      ultima_leitura = agora_ms();
      ler_sensores();
      avaliar_cultura();
      printf("T=%.1fC UR=%.0f%% DPV=%.2fkPa P=%.1fhPa Ar=%.0fppm(%dmV Rs=%.1fk) Chuva=%s Antracnose=%s Oidio=%s\n",
             temp_ar, umid_ar, dpv, pressao_mar, ppm, mq135_mv, mq135_rs,
             chovendo ? "sim" : "nao", risco_antracnose, risco_oidio);
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
