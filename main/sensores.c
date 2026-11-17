#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c.h"
#include "driver/adc.h"
#include "esp_timer.h"
#include "rom/ets_sys.h"
#include "config.h"
#include "sensores.h"

#define BMP180_ENDERECO 0x77
#define BMP180_OSS 3
#define I2C_TIMEOUT pdMS_TO_TICKS(100)

static bool bmp_ok;
static int16_t ac1, ac2, ac3, b1, b2, mc, md;
static uint16_t ac4, ac5, ac6;

static esp_err_t i2c_ler(uint8_t end, uint8_t reg, uint8_t *buf, size_t n) {
  i2c_cmd_handle_t cmd = i2c_cmd_link_create();
  i2c_master_start(cmd);
  i2c_master_write_byte(cmd, end << 1 | I2C_MASTER_WRITE, true);
  i2c_master_write_byte(cmd, reg, true);
  i2c_master_start(cmd);
  i2c_master_write_byte(cmd, end << 1 | I2C_MASTER_READ, true);
  i2c_master_read(cmd, buf, n, I2C_MASTER_LAST_NACK);
  i2c_master_stop(cmd);
  esp_err_t err = i2c_master_cmd_begin(I2C_NUM_0, cmd, I2C_TIMEOUT);
  i2c_cmd_link_delete(cmd);
  return err;
}

static esp_err_t i2c_escrever(uint8_t end, uint8_t *buf, size_t n) {
  i2c_cmd_handle_t cmd = i2c_cmd_link_create();
  i2c_master_start(cmd);
  i2c_master_write_byte(cmd, end << 1 | I2C_MASTER_WRITE, true);
  i2c_master_write(cmd, buf, n, true);
  i2c_master_stop(cmd);
  esp_err_t err = i2c_master_cmd_begin(I2C_NUM_0, cmd, I2C_TIMEOUT);
  i2c_cmd_link_delete(cmd);
  return err;
}

static esp_err_t bmp_escrever(uint8_t reg, uint8_t valor) {
  uint8_t buf[] = {reg, valor};
  return i2c_escrever(BMP180_ENDERECO, buf, sizeof(buf));
}

static bool bmp180_iniciar(void) {
  uint8_t c[22];
  if (i2c_ler(BMP180_ENDERECO, 0xAA, c, sizeof(c)) != ESP_OK) return false;
#define PALAVRA(i) (c[i] << 8 | c[i + 1])
  ac1 = PALAVRA(0);  ac2 = PALAVRA(2);  ac3 = PALAVRA(4);
  ac4 = PALAVRA(6);  ac5 = PALAVRA(8);  ac6 = PALAVRA(10);
  b1 = PALAVRA(12);  b2 = PALAVRA(14);  mc = PALAVRA(18);  md = PALAVRA(20);
  return true;
}

bool sensores_iniciar(void) {
  gpio_config(&(gpio_config_t){
    .pin_bit_mask = BIT(PINO_DHT),
    .mode = GPIO_MODE_OUTPUT_OD,
    .pull_up_en = GPIO_PULLUP_ENABLE,
  });
  gpio_set_level(PINO_DHT, 1);

  adc_init(&(adc_config_t){.mode = ADC_READ_TOUT_MODE, .clk_div = 8});

  i2c_driver_install(I2C_NUM_0, I2C_MODE_MASTER);
  i2c_param_config(I2C_NUM_0, &(i2c_config_t){
    .mode = I2C_MODE_MASTER,
    .sda_io_num = PINO_I2C_SDA,
    .sda_pullup_en = GPIO_PULLUP_ENABLE,
    .scl_io_num = PINO_I2C_SCL,
    .scl_pullup_en = GPIO_PULLUP_ENABLE,
    .clk_stretch_tick = 300,
  });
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
  vTaskDelay(pdMS_TO_TICKS(20) + 1);  // ≥ 18 ms com tick de 10 ms
  portENTER_CRITICAL();
  gpio_set_level(PINO_DHT, 1);
  bool ok = esperar(1, 100) >= 0 && esperar(0, 100) >= 0 && esperar(1, 100) >= 0;
  // Cada bit: ~50 µs em LOW, depois HIGH de ~27 µs (0) ou ~70 µs (1)
  for (int i = 0; ok && i < 40; i++) {
    int alto = esperar(0, 100) >= 0 ? esperar(1, 100) : -1;
    ok = alto >= 0;
    d[i / 8] = d[i / 8] << 1 | (alto > 40);
  }
  portEXIT_CRITICAL();

  if (!ok || d[4] != (uint8_t)(d[0] + d[1] + d[2] + d[3])) return;
  *umid = d[0] + d[1] * 0.1f;
  *temp = d[2] + (d[3] & 0x7F) * 0.1f;
}

float ler_pressao_mar(void) {
  uint8_t d[3];
  if (!bmp_ok || bmp_escrever(0xF4, 0x2E) != ESP_OK) return NAN;
  vTaskDelay(pdMS_TO_TICKS(20));
  if (i2c_ler(BMP180_ENDERECO, 0xF6, d, 2) != ESP_OK) return NAN;
  int32_t ut = d[0] << 8 | d[1];

  if (bmp_escrever(0xF4, 0x34 | BMP180_OSS << 6) != ESP_OK) return NAN;
  vTaskDelay(pdMS_TO_TICKS(40));
  if (i2c_ler(BMP180_ENDERECO, 0xF6, d, 3) != ESP_OK) return NAN;
  int32_t up = ((int32_t)d[0] << 16 | d[1] << 8 | d[2]) >> (8 - BMP180_OSS);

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

// Média de 16 leituras do A0, em mV no pino
static float ler_a0_mv(void) {
  uint32_t soma = 0;
  uint16_t v;
  for (int i = 0; i < 16; i++) {
    if (adc_read(&v) != ESP_OK) return NAN;
    soma += v;
  }
  return soma / 16.0f * A0_MV_FUNDO_ESCALA / 1023.0f;
}

float ler_ppm(int *mv, float *rs_kohm) {
  float v = ler_a0_mv();
  *mv = isnan(v) ? -1 : (int)v;
  float vout = v / 1000.0f * MQ135_FATOR_DIVISOR;
  *rs_kohm = NAN;
  if (isnan(vout) || vout < 0.05f) return NAN;
  float rs = *rs_kohm = MQ135_RL * (MQ135_VCC - vout) / vout;
  return powf(10, (log10f(rs / MQ135_R0) - MQ135_B) / MQ135_M);
}
