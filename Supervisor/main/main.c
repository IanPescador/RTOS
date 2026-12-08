// Supervisor: mide cuanto tiempo esta alto un GPIO y lee un ADC para calcular la energia.
// De momento todo es simulado: no hace falta conectar nada.
// La energia se calcula con la corriente media durante el pulso.

#include "main.h"

// El ADC solo se compila cuando se lee de verdad (SIMULAR_ADC = 0); asi el
// build en modo simulado no avisa de funciones sin usar.
#if !SIMULAR_ADC

// Handle del ADC, se crea en ADC1_Ch0_Ini
static adc_oneshot_unit_handle_t s_adc = NULL;

// Inititilization of ADC1 Channel 0 (GPIO0 on ESP32-C6)
static void ADC1_Ch0_Ini(void){
    // ADC1_0 config
    adc_oneshot_unit_init_cfg_t unidad = {
        .unit_id = ADC_UNIT_1,
    };
    adc_oneshot_chan_cfg_t canal = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };

    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unidad, &s_adc));
    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adc, ADC_CH, &canal));
}

// Reading from ADC1 Channel 0 (GPIO0 on ESP32-C6)
static uint16_t ADC1_Ch0_Read(void){
    int raw = 0;

    ESP_ERROR_CHECK(adc_oneshot_read(s_adc, ADC_CH, &raw));
    return (uint16_t)raw;
}

// Uses ADC1_Ch0_Read to convert to mV (aproximado, sin calibrar)
static uint16_t ADC1_Ch0_Read_mV(void){
    // Make the appropiate convertion of the RAW ADC value to mV by calling ADC1_Ch0_Read()
    return (ADC1_Ch0_Read() * VOLT_ESP_MV) / 4095;
}

#endif  // !SIMULAR_ADC

// El GPIO hay que configurarlo si se lee el pin de verdad (SIMULAR_TIME = 0)
// o si se lee el ADC (que necesita init). Si todo esta simulado, no se usa.
#if !SIMULAR_TIME || !SIMULAR_ADC

//Init GPIOs and ADC
static void InitIO(void){
    // Config del pin del marcador: entrada con pull-down, asi lee 0 si el otro
    // ESP no esta conduciendo.
    gpio_config_t config = {
        .pin_bit_mask = 1ULL << GPIO_TIME,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    // Init resources
    ESP_LOGI(TAG, "Init resources!");

    // GPIO
    ESP_ERROR_CHECK(gpio_config(&config));

    // ADC
    #if !SIMULAR_ADC
        ADC1_Ch0_Ini();
    #endif
}

#endif  // !SIMULAR_TIME || !SIMULAR_ADC

// Lee el pin GPIO_TIME 
// Si no inicio la comunicacion lee un 0 si no un 1.
static bool readTimeGPIO(void) {
    #if SIMULAR_TIME
        // Pulso falso: PULSE_MS en alto cada WAIT_MS.
        return (esp_timer_get_time() / 1000 % WAIT_MS) < PULSE_MS;
    #else
        return gpio_get_level(GPIO_TIME);
    #endif
}

// Devuelve la corriente en mA.
static float readADC(void) {
    #if SIMULAR_ADC
        // Corriente falsa: CORRIENTE_MA mientras el pin esta alto.
        if (readTimeGPIO()) {
            return CORRIENTE_MA;
        }
        return 0.0f;
    #else
        // TODO: convertir mV a mA con la resistencia shunt.
        return ADC1_Ch0_Read_mV();
    #endif
}

// Measure GPIO high time and calculate energy using the same GPIO edges.
static void taskMeasure(void *arg)
{
    bool midiendo = false;
    bool nivel = false;
    int64_t ahora_us = 0;
    int64_t init_us = 0;
    int64_t duracion_us = 0;

    float corriente_ma = 0.0f;
    float suma_ma = 0.0f;
    float corriente_media_ma = 0.0f;

    double carga_uc = 0.0;
    double energia_mj = 0.0;

    uint32_t measures = 0;
    uint32_t num = 0;

    (void)arg;

    printf("CSV_TIME,n,time_us\n");
    printf("CSV_ENERGIA,n,duracion_us,energia_mj\n");
    fflush(stdout);

    while (true) {
        ahora_us = esp_timer_get_time();
        nivel = readTimeGPIO();
        corriente_ma = readADC();

        if (nivel) {
            if (!midiendo) {
                // Flanco de subida: empieza la medida.
                midiendo = true;
                init_us = ahora_us;
                suma_ma = corriente_ma;
                measures = 1;
            } else {
                suma_ma += corriente_ma;
                measures++;
            }
        } else if (midiendo) {
            // Flanco de bajada: termina la medida.
            midiendo = false;

            duracion_us = ahora_us - init_us;
            corriente_media_ma = suma_ma / (float)measures;

            carga_uc = (double)corriente_media_ma * (double)duracion_us * 1e-3;
            energia_mj = carga_uc * (double)VOLT_ESP_MV * 1e-6;

            printf("CSV_TIME,%u,%lld\n", (unsigned)num, (long long)init_us);
            printf("CSV_ENERGIA,%u,%lld,%.6f\n",
                     (unsigned)num++, (long long)duracion_us, energia_mj);
            fflush(stdout);
        }

        vTaskDelay(pdMS_TO_TICKS(PERIODO_MS));
    }
}

// Entry point
void app_main(void)
{
    ESP_LOGI(TAG, "Supervisor simple (modo simulado)");

    #if !SIMULAR_TIME || !SIMULAR_ADC
        InitIO();
    #endif

    // Measure time and energy together so both use the same GPIO edges.
    xTaskCreate(taskMeasure, "Task Measure", 4096, NULL, 5, NULL);
}
