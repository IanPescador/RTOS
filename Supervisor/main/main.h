#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
 
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
 
#include "esp_adc/adc_oneshot.h"
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
 
// ----------------------- DEFINES DEL SUPERVISOR -----------------------
 
#define GPIO_TIME 10          // GPIO que el dispositivo medido pone en alto mientras transmite
#define ADC_CH ADC_CHANNEL_0  // ADC1 canal 0 = GPIO0 (GPIO10 no es pin de ADC)
#define PERIODO_MS 10         // cada cuanto se revisa el pin (ms)
#define VOLT_ESP_MV 3300      // tension de alimentacion del dispositivo medido (mV), solo para la energia
 
#define ADC_FULLSCALE_MV 3100 // fondo de escala aproximado del ADC con 12 dB (mV)
#define ADC_MV_POR_MA 1.0f    // mV que llegan al ADC por cada mA (depende del sensor de corriente)
 
#define SIMULAR_TIME 1        // 1 = pulso falso, 0 = leer el GPIO de verdad
#define PULSE_MS 250          // duracion del pulso falso (ms)
#define WAIT_MS 2000          // cada cuanto se repite el pulso falso (ms)
 
#define SIMULAR_ADC 1         // 1 = corriente falsa, 0 = leer el ADC de verdad
#define CORRIENTE_MA 180.0f   // corriente falsa con el pin alto (mA)
 
#define ACTIVAR_CSV 0         // 1 = imprime CSV, 0 = no imprime CSV

// ------------------------------------------------------------------------

// END CODE