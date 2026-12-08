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

#define GPIO_TIME 10         // GPIO que pone en alto el otro ESP mientras transmite
#define ADC_CH ADC_CHANNEL_0  // ADC1 canal 0 = GPIO0 (GPIO10 no es pin de ADC)
#define PERIODO_MS 1         // cada cuanto se revisa el pin (ms)
#define VOLT_ESP_MV 3300     // tension del ESP que estamos midiendo (mV)

#define SIMULAR_TIME 1       // 1 = pulso falso, 0 = leer el GPIO de verdad
#define PULSE_MS 250         // duracion del pulso falso (ms)
#define WAIT_MS 2000         // cada cuanto se repite el pulso falso (ms)

#define SIMULAR_ADC 1        // 1 = corriente falsa, 0 = leer el ADC de verdad
#define CORRIENTE_MA 180.0f       // corriente falsa con el pin alto (mA)

// ------------------------------------------------------------------------

// Supervisor TAG for logs
static const char *TAG = "Supervisor";
