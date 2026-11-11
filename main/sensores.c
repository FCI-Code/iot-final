#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "config.h"
#include "sensores.h"

#define BMP180_OSS 3

static adc_oneshot_unit_handle_t adc;
static adc_cali_handle_t cali;
static i2c_master_dev_handle_t bmp;
static bool bmp_ok;
static int16_t ac1, ac2, ac3, b1, b2, mc, md;
static uint16_t ac4, ac5, ac6;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

static esp_err_t bmp_ler(uint8_t reg, uint8_t *buf, size_t n) {
  return i2c_master_transmit_receive(bmp, &reg, 1, buf, n, 100);
}

static esp_err_t bmp_escrever(uint8_t reg, uint8_t valor) {
  uint8_t buf[] = {reg, valor};
  return i2c_master_transmit(bmp, buf, sizeof(buf), 100);
}

static bool bmp180_iniciar(void) {
  i2c_master_bus_config_t bus_cfg = {
    .i2c_port = I2C_NUM_0,
    .sda_io_num = PINO_I2C_SDA,
    .scl_io_num = PINO_I2C_SCL,
    .clk_source = I2C_CLK_SRC_DEFAULT,
    .glitch_ignore_cnt = 7,
    .flags.enable_internal_pullup = true,
  };
  i2c_device_config_t dev_cfg = {
    .dev_addr_length = I2C_ADDR_BIT_LEN_7,
    .device_address = 0x77,
    .scl_speed_hz = 100000,
  };
  i2c_master_bus_handle_t bus;
  uint8_t c[22];
  if (i2c_new_master_bus(&bus_cfg, &bus) != ESP_OK ||
      i2c_master_bus_add_device(bus, &dev_cfg, &bmp) != ESP_OK ||
      bmp_ler(0xAA, c, sizeof(c)) != ESP_OK) return false;

#define PALAVRA(i) (c[i] << 8 | c[i + 1])
  ac1 = PALAVRA(0);  ac2 = PALAVRA(2);  ac3 = PALAVRA(4);
  ac4 = PALAVRA(6);  ac5 = PALAVRA(8);  ac6 = PALAVRA(10);
  b1 = PALAVRA(12);  b2 = PALAVRA(14);  mc = PALAVRA(18);  md = PALAVRA(20);
  return true;
}

bool sensores_iniciar(void) {
  gpio_config(&(gpio_config_t){
    .pin_bit_mask = BIT64(PINO_DHT),
    .mode = GPIO_MODE_INPUT_OUTPUT_OD,
    .pull_up_en = GPIO_PULLUP_ENABLE,
  });
  gpio_set_level(PINO_DHT, 1);

  adc_oneshot_new_unit(&(adc_oneshot_unit_init_cfg_t){.unit_id = ADC_UNIT_1}, &adc);
  adc_oneshot_chan_cfg_t canal = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
  adc_oneshot_config_channel(adc, CANAL_MQ135, &canal);
  adc_oneshot_config_channel(adc, CANAL_SOLO, &canal);
  adc_oneshot_config_channel(adc, CANAL_LDR, &canal);
  adc_cali_create_scheme_line_fitting(&(adc_cali_line_fitting_config_t){
    .unit_id = ADC_UNIT_1, .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12, .default_vref = 1100,
  }, &cali);

  return bmp_ok = bmp180_iniciar();
}

// Tempo (µs) em que a linha ficou no nível dado, ou -1 se passar do limite
static int esperar(int nivel, int limite_us) {
  int64_t inicio = esp_timer_get_time();
  while (gpio_get_level(PINO_DHT) == nivel)
    if (esp_timer_get_time() - inicio > limite_us) return -1;
  return esp_timer_get_time() - inicio;
}

void ler_dht11(float *temp, float *umid) {
  uint8_t d[5] = {0};
  *temp = *umid = NAN;

  gpio_set_level(PINO_DHT, 0);
  esp_rom_delay_us(20000);
  portENTER_CRITICAL(&mux);
  gpio_set_level(PINO_DHT, 1);
  bool ok = esperar(1, 100) >= 0 && esperar(0, 100) >= 0 && esperar(1, 100) >= 0;
  // Cada bit: ~50 µs em LOW, depois HIGH de ~27 µs (0) ou ~70 µs (1)
  for (int i = 0; ok && i < 40; i++) {
    int alto = esperar(0, 100) >= 0 ? esperar(1, 100) : -1;
    ok = alto >= 0;
    d[i / 8] = d[i / 8] << 1 | (alto > 40);
  }
  portEXIT_CRITICAL(&mux);

  if (!ok || d[4] != (uint8_t)(d[0] + d[1] + d[2] + d[3])) return;
  *umid = d[0] + d[1] * 0.1f;
  *temp = d[2] + (d[3] & 0x7F) * 0.1f;
}

float ler_pressao_mar(void) {
  uint8_t d[3];
  if (!bmp_ok || bmp_escrever(0xF4, 0x2E) != ESP_OK) return NAN;
  vTaskDelay(pdMS_TO_TICKS(20));
  if (bmp_ler(0xF6, d, 2) != ESP_OK) return NAN;
  int32_t ut = d[0] << 8 | d[1];

  if (bmp_escrever(0xF4, 0x34 | BMP180_OSS << 6) != ESP_OK) return NAN;
  vTaskDelay(pdMS_TO_TICKS(40));
  if (bmp_ler(0xF6, d, 3) != ESP_OK) return NAN;
  int32_t up = (d[0] << 16 | d[1] << 8 | d[2]) >> (8 - BMP180_OSS);

  // Compensação conforme o datasheet do BMP180
  int32_t x1 = (ut - ac6) * ac5 >> 15;
  int32_t x2 = mc * 2048 / (x1 + md);
  int32_t b6 = x1 + x2 - 4000;
  x1 = b2 * (b6 * b6 >> 12) >> 11;
  x2 = ac2 * b6 >> 11;
  int32_t b3 = (((ac1 * 4 + x1 + x2) << BMP180_OSS) + 2) / 4;
  x1 = ac3 * b6 >> 13;
  x2 = b1 * (b6 * b6 >> 12) >> 16;
  uint32_t b4 = ac4 * (uint32_t)(((x1 + x2 + 2) >> 2) + 32768) >> 15;
  uint32_t b7 = ((uint32_t)up - b3) * (50000 >> BMP180_OSS);
  int32_t p = b7 < 0x80000000 ? b7 * 2 / b4 : b7 / b4 * 2;
  x1 = (p >> 8) * (p >> 8) * 3038 >> 16;
  x2 = -7357 * p >> 16;
  p += (x1 + x2 + 3791) >> 4;

  return p / 100.0f / powf(1 - ALTITUDE_M / 44330.0f, 5.255f);
}

static int media_bruta(int canal) {
  int soma = 0, v;
  for (int i = 0; i < 10; i++) {
    adc_oneshot_read(adc, canal, &v);
    soma += v;
  }
  return soma / 10;
}

float ler_ppm(void) {
  int mv;
  if (adc_cali_raw_to_voltage(cali, media_bruta(CANAL_MQ135), &mv) != ESP_OK) return NAN;
  float vout = mv / 1000.0f * MQ135_FATOR_DIVISOR;
  if (vout < 0.05f) return NAN;
  float rs = MQ135_RL * (MQ135_VCC - vout) / vout;
  return powf(10, (log10f(rs / MQ135_R0) - MQ135_B) / MQ135_M);
}

float ler_solo(int *bruto) {
  *bruto = media_bruta(CANAL_SOLO);
  // Extremos indicam sensor desconectado ou em curto
  if (*bruto <= 10 || *bruto >= 4090) return NAN;
  // Capacitivo: mais úmido = leitura menor
  float pct = 100.0f * (SOLO_BRUTO_SECO - *bruto) / (SOLO_BRUTO_SECO - SOLO_BRUTO_UMIDO);
  return fminf(fmaxf(pct, 0), 100);
}

float ler_luz(void) {
  return 100.0f * media_bruta(CANAL_LDR) / 4095.0f;
}
