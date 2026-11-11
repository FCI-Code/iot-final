#pragma once
#include <stdbool.h>

// Retorna false se o BMP180 não responder
bool sensores_iniciar(void);

// Leituras com falha retornam NAN
void ler_dht11(float *temp, float *umid);
float ler_pressao_mar(void);
float ler_ppm(void);
float ler_solo(int *bruto);
float ler_luz(void);
