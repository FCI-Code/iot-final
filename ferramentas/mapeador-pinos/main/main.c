// Mapeador de pinos — descobre o que está ligado numa NodeMCU (ESP8266)
//
// 1. Teste passivo: lê cada GPIO sem pull e com pull (só entrada, nada é acionado)
// 2. Varredura I2C em D2/D1 (SDA/SCL) e identificação dos chips conhecidos
// 3. Leitura da entrada analógica A0
// 4. Sonda DHT11/DHT22 nos pinos que ficam em HIGH (puxa a linha para LOW por 20 ms)
// 5. Monitor contínuo: imprime sempre que um pino ou o A0 mudam
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c.h"
#include "driver/adc.h"
#include "driver/uart.h"
#include "esp_timer.h"
#include "rom/ets_sys.h"

#define SDA 4
#define SCL 5

typedef struct { int gpio; const char *nome; const char *obs; } pino_t;

// GPIO 1/3 são a serial e 6–11 a flash: ficam de fora
static const pino_t PINOS[] = {
  {16, "D0", ""},
  {5,  "D1", ""},
  {4,  "D2", ""},
  {0,  "D3", "pull-up de 10k na placa (boot)"},
  {2,  "D4", "pull-up de 10k na placa + LED azul do modulo"},
  {14, "D5", ""},
  {12, "D6", ""},
  {13, "D7", ""},
  {15, "D8", "pull-down de 10k na placa (boot)"},
};
#define N_PINOS (sizeof(PINOS) / sizeof(PINOS[0]))

static bool eh_i2c(int g) { return g == SDA || g == SCL; }

static void como_entrada(int g, bool puxar) {
  gpio_config(&(gpio_config_t){
    .pin_bit_mask = BIT(g),
    .mode = GPIO_MODE_INPUT,
    .pull_up_en = puxar && g != 16 ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
    .pull_down_en = puxar && g == 16 ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE,
  });
}

// 400 amostras em 400 ms: quantas em HIGH e quantas trocas de nível
static void amostrar(int g, int *altos, int *trocas) {
  *altos = *trocas = 0;
  int ant = gpio_get_level(g);
  for (int i = 0; i < 400; i++) {
    int v = gpio_get_level(g);
    *altos += v;
    *trocas += v != ant;
    ant = v;
    ets_delay_us(1000);
    if (i % 50 == 0) vTaskDelay(1);
  }
}

static const char *nivel(int altos) {
  return altos == 400 ? "HIGH" : altos == 0 ? "LOW" : "misto";
}

static bool idle_alto[17];

static void teste_passivo(void) {
  printf("\n=== 1. TESTE PASSIVO DOS PINOS ===\n");
  printf("Pino  GPIO  sem pull        com pull%s       diagnostico\n", "-up*");
  for (int i = 0; i < N_PINOS; i++) {
    const pino_t *p = &PINOS[i];
    int a1, t1, a2, t2;
    como_entrada(p->gpio, false);
    vTaskDelay(pdMS_TO_TICKS(5));
    amostrar(p->gpio, &a1, &t1);
    como_entrada(p->gpio, true);
    vTaskDelay(pdMS_TO_TICKS(5));
    amostrar(p->gpio, &a2, &t2);

    const char *diag;
    if (t1 > 2 || t2 > 2) diag = "SINAL VARIANDO (sensor ativo?)";
    else if (p->gpio == 16) {
      if (a1 == 400 && a2 == 400) diag = "forcado em HIGH por algo externo";
      else if (a1 == 0 && a2 == 0) diag = "LOW (nada ligado ou puxado ao GND)";
      else diag = "flutuante (nada ligado?)";
    } else if (a1 == 400 && a2 == 400) diag = "HIGH sem ajuda: resistor externo / saida de modulo";
    else if (a1 == 0 && a2 == 0) diag = "LOW mesmo com pull-up: algo puxa para o GND";
    else if (a2 == 400) diag = "flutuante: nada ligado ou entrada de alta impedancia";
    else diag = "indefinido";
    idle_alto[p->gpio] = a1 == 400;

    printf("%-4s  %4d  %-5s (%3d tr)   %-5s (%3d tr)   %s%s%s\n", p->nome, p->gpio, nivel(a1), t1,
           nivel(a2), t2, diag, *p->obs ? " | " : "", p->obs);
  }
  printf("* no D0 (GPIO16) o teste usa pull-down, pois ele nao tem pull-up\n");
}

// ---------- I2C ----------
static bool i2c_ack(uint8_t end) {
  i2c_cmd_handle_t c = i2c_cmd_link_create();
  i2c_master_start(c);
  i2c_master_write_byte(c, end << 1 | I2C_MASTER_WRITE, true);
  i2c_master_stop(c);
  esp_err_t e = i2c_master_cmd_begin(I2C_NUM_0, c, pdMS_TO_TICKS(50));
  i2c_cmd_link_delete(c);
  return e == ESP_OK;
}

static int i2c_ler_reg(uint8_t end, uint8_t reg) {
  uint8_t v;
  i2c_cmd_handle_t c = i2c_cmd_link_create();
  i2c_master_start(c);
  i2c_master_write_byte(c, end << 1 | I2C_MASTER_WRITE, true);
  i2c_master_write_byte(c, reg, true);
  i2c_master_start(c);
  i2c_master_write_byte(c, end << 1 | I2C_MASTER_READ, true);
  i2c_master_read_byte(c, &v, I2C_MASTER_LAST_NACK);
  i2c_master_stop(c);
  esp_err_t e = i2c_master_cmd_begin(I2C_NUM_0, c, pdMS_TO_TICKS(50));
  i2c_cmd_link_delete(c);
  return e == ESP_OK ? v : -1;
}

static const char *palpite_i2c(uint8_t a) {
  if (a == 0x76 || a == 0x77) {
    int id = i2c_ler_reg(a, 0xD0);
    if (id == 0x55) return "BMP180 (chip id 0x55)";
    if (id == 0x58) return "BMP280 (chip id 0x58)";
    if (id == 0x60) return "BME280 (chip id 0x60)";
    return "BMP/BME (chip id desconhecido)";
  }
  if (a >= 0x48 && a <= 0x4B) return "ADC ADS1115/ADS1015 ou PCF8591";
  if (a == 0x3C || a == 0x3D) return "display OLED SSD1306";
  if ((a >= 0x20 && a <= 0x27) || (a >= 0x38 && a <= 0x3F)) return "PCF8574 (LCD I2C / expansor)";
  if (a == 0x23 || a == 0x5C) return "BH1750 (luz)";
  if (a == 0x40) return "INA219 / HTU21 / Si7021";
  if (a == 0x44 || a == 0x45) return "SHT3x";
  if (a == 0x68) return "DS3231 / DS1307 (RTC) ou MPU6050";
  if (a == 0x57) return "EEPROM do modulo RTC";
  return "desconhecido";
}

static void varredura_i2c(void) {
  printf("\n=== 2. VARREDURA I2C (SDA=D2, SCL=D1) ===\n");
  i2c_driver_install(I2C_NUM_0, I2C_MODE_MASTER);
  i2c_param_config(I2C_NUM_0, &(i2c_config_t){
    .mode = I2C_MODE_MASTER, .sda_io_num = SDA, .sda_pullup_en = GPIO_PULLUP_ENABLE,
    .scl_io_num = SCL, .scl_pullup_en = GPIO_PULLUP_ENABLE, .clk_stretch_tick = 300,
  });
  int n = 0;
  for (uint8_t a = 0x03; a <= 0x77; a++) {
    if (i2c_ack(a)) {
      printf("  0x%02X -> %s\n", a, palpite_i2c(a));
      n++;
    }
  }
  printf("  %d dispositivo(s) encontrado(s)\n", n);
}

// ---------- A0 ----------
static int ler_a0(int *min, int *max) {
  uint16_t v;
  long soma = 0;
  *min = 1024; *max = -1;
  for (int i = 0; i < 32; i++) {
    adc_read(&v);
    soma += v;
    if (v < *min) *min = v;
    if (v > *max) *max = v;
    ets_delay_us(500);
  }
  return soma / 32;
}

static void teste_a0(void) {
  printf("\n=== 3. ENTRADA ANALOGICA A0 ===\n");
  adc_init(&(adc_config_t){.mode = ADC_READ_TOUT_MODE, .clk_div = 8});
  int mn, mx, med = ler_a0(&mn, &mx);
  // A NodeMCU tem divisor 220k/100k no A0: 1023 ~ 3,2 V no pino
  printf("  media=%d min=%d max=%d (0..1023) ~ %.2f V no pino A0\n", med, mn, mx, med * 3.2f / 1023);
  if (mx - mn > 40) printf("  -> oscila bastante: provavelmente flutuante (nada ligado)\n");
  else if (med < 15) printf("  -> perto de 0: ligado ao GND ou sensor em nivel baixo\n");
  else if (med > 1010) printf("  -> no maximo: ligado ao 3V3 ou sensor saturado\n");
  else printf("  -> valor estavel intermediario: tem um sensor analogico ligado\n");
}

// ---------- DHT ----------
static int esperar(int g, int nivel, int lim) {
  int64_t t0 = esp_timer_get_time();
  while (gpio_get_level(g) == nivel)
    if (esp_timer_get_time() - t0 > lim) return -1;
  return esp_timer_get_time() - t0;
}

// 1 = DHT respondeu com checksum ok, 0 = respondeu mas dados ruins, -1 = sem resposta
static int sonda_dht(int g, uint8_t d[5]) {
  memset(d, 0, 5);
  gpio_config(&(gpio_config_t){.pin_bit_mask = BIT(g), .mode = GPIO_MODE_OUTPUT_OD,
                               .pull_up_en = g != 16 ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE});
  gpio_set_level(g, 0);
  vTaskDelay(pdMS_TO_TICKS(20) + 1);
  portENTER_CRITICAL();
  gpio_set_level(g, 1);
  bool resp = esperar(g, 1, 100) >= 0 && esperar(g, 0, 100) >= 0 && esperar(g, 1, 100) >= 0;
  bool ok = resp;
  for (int i = 0; ok && i < 40; i++) {
    int alto = esperar(g, 0, 100) >= 0 ? esperar(g, 1, 100) : -1;
    ok = alto >= 0;
    d[i / 8] = d[i / 8] << 1 | (alto > 40);
  }
  portEXIT_CRITICAL();
  como_entrada(g, true);
  if (!resp) return -1;
  return ok && d[4] == (uint8_t)(d[0] + d[1] + d[2] + d[3]) ? 1 : 0;
}

static int pino_dht = -1;

static void teste_dht(void) {
  printf("\n=== 4. SONDA DHT11/DHT22 (pinos que ficam em HIGH) ===\n");
  for (int i = 0; i < N_PINOS; i++) {
    int g = PINOS[i].gpio;
    if (eh_i2c(g)) continue;  // sonda todos os pinos fora do I2C
    uint8_t d[5];
    int r = -1;
    for (int t = 0; t < 2 && r != 1; t++) {
      vTaskDelay(pdMS_TO_TICKS(1200));
      r = sonda_dht(g, d);
    }
    printf("  %s (GPIO%d): ", PINOS[i].nome, g);
    if (r < 0) { printf("sem resposta\n"); continue; }
    if (r == 0) { printf("RESPONDEU, mas checksum falhou (bytes %02X %02X %02X %02X %02X)\n",
                         d[0], d[1], d[2], d[3], d[4]); pino_dht = g; continue; }
    pino_dht = g;
    if (d[1] == 0 && d[3] < 10 && d[0] <= 100)
      printf("DHT11 -> T=%d.%dC UR=%d%%\n", d[2], d[3], d[0]);
    else
      printf("DHT22 -> T=%.1fC UR=%.1f%%\n", (((d[2] & 0x7F) << 8 | d[3]) / 10.0f) * (d[2] & 0x80 ? -1 : 1),
             (d[0] << 8 | d[1]) / 10.0f);
  }
}

// ---------- Comandos pela serial ----------
// "D7=1" / "D7=0" saida, "D7=t" tom de 2 kHz por 1,5 s, "D7=i" volta a ser entrada
static bool eh_saida[17];

static void tom(int g) {
  gpio_config(&(gpio_config_t){.pin_bit_mask = BIT(g), .mode = GPIO_MODE_OUTPUT});
  for (int i = 0; i < 6; i++) {
    for (int k = 0; k < 500; k++) {  // 250 ms
      gpio_set_level(g, k & 1);
      ets_delay_us(250);
    }
    vTaskDelay(1);
  }
  gpio_set_level(g, 0);
}

static void executar(char *cmd) {
  char nome[4]; char acao;
  if (sscanf(cmd, " %3[Dd0-9]=%c", nome, &acao) != 2) { printf("? comando invalido: %s\n", cmd); return; }
  int g = -1;
  for (int i = 0; i < N_PINOS; i++)
    if (strcasecmp(PINOS[i].nome, nome) == 0) g = PINOS[i].gpio;
  if (g < 0 || eh_i2c(g)) { printf("? pino nao permitido: %s\n", nome); return; }
  if (acao == '1' || acao == '0') {
    gpio_set_level(g, acao == '1');
    gpio_config(&(gpio_config_t){.pin_bit_mask = BIT(g), .mode = GPIO_MODE_OUTPUT});
    gpio_set_level(g, acao == '1');
    eh_saida[g] = true;
  } else if (acao == 't') {
    tom(g);
    eh_saida[g] = true;
  } else {
    como_entrada(g, true);
    eh_saida[g] = false;
  }
  printf(">> %s (GPIO%d) = %c\n", nome, g, acao);
}

static void ler_comandos(void) {
  static char buf[32];
  static int n;
  uint8_t c;
  while (uart_read_bytes(UART_NUM_0, &c, 1, 0) == 1) {
    if (c == '\n' || c == '\r') {
      buf[n] = 0;
      if (n) executar(buf);
      n = 0;
    } else if (n < sizeof(buf) - 1) {
      buf[n++] = c;
    }
  }
}

// ---------- Monitor ----------
static void monitor(void) {
  uart_driver_install(UART_NUM_0, 256, 0, 0, NULL, 0);
  printf("\n=== 5. MONITOR (mostra mudancas; pinos com pull) ===\n");
  printf("Mexa nos sensores (molhe o sensor de chuva, cubra o LDR...) e veja o que muda.\n");
  int ultimo[N_PINOS], ultimo_a0 = -100;
  for (int i = 0; i < N_PINOS; i++) {
    ultimo[i] = -1;
    if (!eh_i2c(PINOS[i].gpio) && PINOS[i].gpio != pino_dht) como_entrada(PINOS[i].gpio, true);
  }
  while (true) {
    char linha[200] = "";
    bool mudou = false;
    for (int i = 0; i < N_PINOS; i++) {
      int g = PINOS[i].gpio;
      if (eh_i2c(g) || g == pino_dht || eh_saida[g]) continue;
      int v = gpio_get_level(g);
      if (v != ultimo[i]) mudou = true;
      ultimo[i] = v;
      char s[16];
      snprintf(s, sizeof(s), "%s=%d ", PINOS[i].nome, v);
      strcat(linha, s);
    }
    int mn, mx, a0 = ler_a0(&mn, &mx);
    if (a0 - ultimo_a0 > 25 || ultimo_a0 - a0 > 25) { mudou = true; ultimo_a0 = a0; }
    if (mudou) printf("[%6lld s] %sA0=%d\n", esp_timer_get_time() / 1000000, linha, a0);
    ler_comandos();
    vTaskDelay(pdMS_TO_TICKS(250));
  }
}

void app_main(void) {
  vTaskDelay(pdMS_TO_TICKS(500));
  printf("\n##### MAPEADOR DE PINOS — NodeMCU ESP8266 #####\n");
  teste_passivo();
  varredura_i2c();
  teste_a0();
  teste_dht();
  printf("\n##### FIM DO MAPEAMENTO AUTOMATICO #####\n");
  monitor();
}
