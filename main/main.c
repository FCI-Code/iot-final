// Estação de monitoramento de cajueiros — ESP32
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_timer.h"
#include "config.h"
#include "sensores.h"

#define INTERVALO_LEITURA_MS 5000
#define DEBOUNCE_CHUVA_MS    2000
#define COOLDOWN_ALERTA_MS   3600000LL

static float temp_ar, umid_ar, dpv, pressao_mar, ppm, solo_pct, luz_pct;
static int solo_bruto;
static bool bmp_ok, chovendo;

static bool irrigando, ja_irrigou;
static int64_t inicio_irrigacao, fim_ultima_irrigacao;

static int64_t molhamento_ms;
static const char *risco_antracnose = "baixo", *risco_oidio = "baixo";

static int bipes_restantes;
static bool buzzer_ligado;
static int64_t buzzer_marca;

typedef struct { const char *tipo; int64_t ultimo; bool ativo; } alerta_t;
static alerta_t a_solo_seco = {.tipo = "solo_seco"}, a_calor = {.tipo = "estresse_calor"},
                a_ar_seco = {.tipo = "ar_seco"}, a_antracnose = {.tipo = "risco_antracnose_alto"},
                a_falha = {.tipo = "falha_sensor"};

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

static void definir_rele(bool ligar) {
  gpio_set_level(PINO_RELE, ligar != RELE_ATIVO_EM_LOW);
}

static void definir_buzzer(bool ligar) {
  ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, ligar ? 512 : 0);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

static void atualizar_buzzer(void) {
  if (bipes_restantes <= 0) return;
  int64_t agora = agora_ms();
  if (!buzzer_ligado && agora - buzzer_marca >= 200) {
    definir_buzzer(buzzer_ligado = true);
    buzzer_marca = agora;
  } else if (buzzer_ligado && agora - buzzer_marca >= 300) {
    definir_buzzer(buzzer_ligado = false);
    buzzer_marca = agora;
    bipes_restantes--;
  }
}

static void ler_sensores(void) {
  ler_dht11(&temp_ar, &umid_ar);
  // DPV pela equação de Tetens
  dpv = 0.6108f * expf(17.27f * temp_ar / (temp_ar + 237.3f)) * (1.0f - umid_ar / 100.0f);
  pressao_mar = ler_pressao_mar();
  ppm = ler_ppm();
  solo_pct = ler_solo(&solo_bruto);
  luz_pct = ler_luz();
}

static void iniciar_irrigacao(void) {
  irrigando = true;
  inicio_irrigacao = agora_ms();
  definir_rele(true);
  alerta("irrigacao_inicio", "solo em %.0f%%", solo_pct);
}

static void parar_irrigacao(const char *motivo) {
  if (!irrigando) return;
  definir_rele(false);
  irrigando = false;
  ja_irrigou = true;
  fim_ultima_irrigacao = agora_ms();
  alerta("irrigacao_fim", "%s apos %lld s", motivo, (fim_ultima_irrigacao - inicio_irrigacao) / 1000);
}

static void controlar_irrigacao(void) {
  int64_t agora = agora_ms();
  if (irrigando) {
    if (agora - inicio_irrigacao >= DURACAO_MAX_IRRIGACAO_S * 1000LL) parar_irrigacao("tempo");
    else if (isnan(solo_pct)) parar_irrigacao("falha_sensor_solo");
    else if (solo_pct >= LIMIAR_SOLO_ALVO) parar_irrigacao("solo_umido");
    return;
  }
  bool descansou = !ja_irrigou || agora - fim_ultima_irrigacao >= INTERVALO_MIN_IRRIGACAO_S * 1000LL;
  if (!chovendo && solo_pct < LIMIAR_SOLO_SECO && descansou) iniciar_irrigacao();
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
    parar_irrigacao("chuva");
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
  verificar_alerta(&a_solo_seco, solo_pct < LIMIAR_SOLO_SECO, "umidade do solo em %.0f%%", solo_pct);
  verificar_alerta(&a_falha, !dht_ok || isnan(solo_pct) || !bmp_ok, "%s%s%s",
                   dht_ok ? "" : "DHT11 ", isnan(solo_pct) ? "solo " : "", bmp_ok ? "" : "BMP180");
}

static void iniciar_atuadores(void) {
  definir_rele(false);
  gpio_config(&(gpio_config_t){
    .pin_bit_mask = BIT64(PINO_RELE) | BIT64(PINO_LED_CHUVA),
    .mode = GPIO_MODE_OUTPUT,
  });
  gpio_config(&(gpio_config_t){.pin_bit_mask = BIT64(PINO_CHUVA), .mode = GPIO_MODE_INPUT});

  ledc_timer_config(&(ledc_timer_config_t){
    .speed_mode = LEDC_LOW_SPEED_MODE,
    .timer_num = LEDC_TIMER_0,
    .duty_resolution = LEDC_TIMER_10_BIT,
    .freq_hz = 1500,
    .clk_cfg = LEDC_AUTO_CLK,
  });
  ledc_channel_config(&(ledc_channel_config_t){
    .gpio_num = PINO_BUZZER,
    .speed_mode = LEDC_LOW_SPEED_MODE,
    .channel = LEDC_CHANNEL_0,
    .timer_sel = LEDC_TIMER_0,
  });
}

void app_main(void) {
  iniciar_atuadores();
  bmp_ok = sensores_iniciar();
  printf(bmp_ok ? "BMP180 ok\n" : "Falha ao iniciar o BMP180\n");

  int64_t ultima_leitura = -INTERVALO_LEITURA_MS;
  while (true) {
    atualizar_chuva();
    atualizar_buzzer();

    if (agora_ms() - ultima_leitura >= INTERVALO_LEITURA_MS) {
      ultima_leitura = agora_ms();
      ler_sensores();
      avaliar_cultura();
      controlar_irrigacao();
      printf("T=%.1fC UR=%.0f%% DPV=%.2fkPa P=%.1fhPa Ar=%.0fppm Solo=%.0f%%(%d) Luz=%.0f%% "
             "Chuva=%s Irrig=%s Antracnose=%s Oidio=%s\n",
             temp_ar, umid_ar, dpv, pressao_mar, ppm, solo_pct, solo_bruto, luz_pct,
             chovendo ? "sim" : "nao", irrigando ? "on" : "off", risco_antracnose, risco_oidio);
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
