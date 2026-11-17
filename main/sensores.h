#pragma once
#include <stdbool.h>

// Inicia DHT11, I2C/BMP180 e o ADC; retorna false se o BMP180 não responder
bool sensores_iniciar(void);

// Leituras com falha retornam NAN
void ler_dht11(float *temp, float *umid);
float ler_pressao_mar(void);
// mv: tensão no A0; rs_kohm: resistência do sensor (para calibrar o R0)
float ler_ppm(int *mv, float *rs_kohm);
