// Supervisor: mide cuanto tiempo esta alto un GPIO y lee un ADC para calcular la energia.
// De momento todo es simulado: no hace falta conectar nada.
// La energia se calcula integrando la corriente en el tiempo durante el pulso.
 
#include "main.h"
 
#if ACTIVAR_CSV
#include <string.h>
#include "esp_spiffs.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include "esp_http_server.h"
#endif
 
// Supervisor TAG for logs
static const char *TAG = "Supervisor";
 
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
 
// Voltaje en el pin del ADC (mV, aproximado, sin calibrar)
static uint32_t ADC1_Ch0_Read_mV(void){
    int raw = 0;
 
    ESP_ERROR_CHECK(adc_oneshot_read(s_adc, ADC_CH, &raw));
    return ((uint32_t)raw * ADC_FULLSCALE_MV) / 4095;
}
 
#endif  // !SIMULAR_ADC
 
#if !SIMULAR_TIME
 
static void InitGPIO(void){
    // Entrada con pull-down: lee 0 si el dispositivo medido no esta transmitiendo.
    gpio_config_t config = {
        .pin_bit_mask = 1ULL << GPIO_TIME,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
 
    ESP_ERROR_CHECK(gpio_config(&config));
}
 
#endif  // !SIMULAR_TIME
 
// Lee el pin GPIO_TIME: 0 si no hay transmision, 1 si la hay.
static bool readTimeGPIO(void) {
    #if SIMULAR_TIME
        // Pulso falso: PULSE_MS en alto cada WAIT_MS.
        return (esp_timer_get_time() / 1000 % WAIT_MS) < PULSE_MS;
    #else
        return gpio_get_level(GPIO_TIME);
    #endif
}
 
// Devuelve la corriente en mA. Recibe el transmit ya leido para no leer el pin dos veces.
static float readADC(bool transmit) {
    #if SIMULAR_ADC
        return transmit ? CORRIENTE_MA : 0.0f;
    #else
        // El sensor de corriente entrega un voltaje al ADC; ADC_MV_POR_MA dice
        // cuantos mV equivalen a 1 mA (cambia segun el sensor que se use).
        return (float)ADC1_Ch0_Read_mV() / ADC_MV_POR_MA;
    #endif
}
 
// ------------------------------- CSV EN ARCHIVO -------------------------
// ACTIVAR_CSV = 1: los resultados se guardan en archivos CSV dentro de la flash (SPIFFS).
// ACTIVAR_CSV = 0: los resultados se imprimen por pantalla (puerto serie).
#if ACTIVAR_CSV
 
#define CSV_BASE         "/spiffs"
#define CSV_TIME_FILE    CSV_BASE "/time.csv"      // n, duracion del pulso en alto
#define CSV_ENERGIA_FILE CSV_BASE "/energia.csv"   // n, energia de esa transmision
 
// Monta SPIFFS y crea los dos archivos (nuevos en cada arranque) con su encabezado.
static void CSV_Ini(void){
    esp_vfs_spiffs_conf_t conf = {
        .base_path = CSV_BASE,
        .partition_label = NULL,
        .max_files = 4,
        .format_if_mount_failed = true,
    };
    ESP_ERROR_CHECK(esp_vfs_spiffs_register(&conf));
 
    FILE *f = fopen(CSV_TIME_FILE, "w");
    if (f) { fprintf(f, "n,duracion_us\n"); fclose(f); }
 
    f = fopen(CSV_ENERGIA_FILE, "w");
    if (f) { fprintf(f, "n,energia_j\n"); fclose(f); }
}
 
// Agrega una fila a cada archivo. Se abre y cierra cada vez para no perder datos si se reinicia.
static void CSV_Guardar(uint32_t n, int64_t duracion_us, double energia_j){
    FILE *f = fopen(CSV_TIME_FILE, "a");
    if (f) {
        fprintf(f, "%lu,%lld\n", (unsigned long)n, (long long)duracion_us);
        fclose(f);
    } else {
        ESP_LOGW(TAG, "No se pudo abrir %s", CSV_TIME_FILE);
    }
 
    f = fopen(CSV_ENERGIA_FILE, "a");
    if (f) {
        fprintf(f, "%lu,%.6f\n", (unsigned long)n, energia_j);
        fclose(f);
    } else {
        ESP_LOGW(TAG, "No se pudo abrir %s", CSV_ENERGIA_FILE);
    }
}
 
// ---- Descarga por Wi-Fi (servidor web) ----
// Con el ESP conectado a tu red, abre en el navegador:
//   http://<IP>/time.csv     y     http://<IP>/energia.csv
// La IP sale en el log al conectarse. Descarga los archivos DESPUES de medir:
// el trafico Wi-Fi puede afectar el muestreo y las pruebas del otro dispositivo.
 
// Pon tu red aqui, o define WIFI_SSID / WIFI_PASS en main.h
#ifndef WIFI_SSID
#define WIFI_SSID "ESP32-AP"
#endif
#ifndef WIFI_PASS
#define WIFI_PASS "ESP-Pyan"
#endif
 
static httpd_handle_t s_server = NULL;
 
// Manda al navegador el archivo CSV indicado en user_ctx, forzando la descarga.
static esp_err_t descargar_handler(httpd_req_t *req){
    const char *ruta = (const char *)req->user_ctx;
    char cabecera[64];
    char buf[512];
    size_t n;
 
    FILE *f = fopen(ruta, "r");
    if (!f) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Archivo no encontrado");
        return ESP_FAIL;
    }
 
    snprintf(cabecera, sizeof(cabecera), "attachment; filename=%s", strrchr(ruta, '/') + 1);
    httpd_resp_set_type(req, "text/csv");
    httpd_resp_set_hdr(req, "Content-Disposition", cabecera);
 
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        if (httpd_resp_send_chunk(req, buf, n) != ESP_OK) {
            fclose(f);
            return ESP_FAIL;
        }
    }
    fclose(f);
    return httpd_resp_send_chunk(req, NULL, 0);   // fin de la respuesta
}
 
static void Web_Servidor_Ini(void){
    if (s_server != NULL) {
        return;
    }
 
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    if (httpd_start(&s_server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "No se pudo iniciar el servidor web");
        return;
    }
 
    httpd_uri_t uri_time = {
        .uri = "/time.csv", .method = HTTP_GET,
        .handler = descargar_handler, .user_ctx = (void *)CSV_TIME_FILE,
    };
    httpd_uri_t uri_energia = {
        .uri = "/energia.csv", .method = HTTP_GET,
        .handler = descargar_handler, .user_ctx = (void *)CSV_ENERGIA_FILE,
    };
    httpd_register_uri_handler(s_server, &uri_time);
    httpd_register_uri_handler(s_server, &uri_energia);
}
 
// Eventos de Wi-Fi: conecta, reconecta si se cae, y levanta el servidor al obtener IP.
static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data){
    (void)arg;
 
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "Conectado! IP: " IPSTR, IP2STR(&ev->ip_info.ip));
        Web_Servidor_Ini();
    }
}
 
// Inicia el Wi-Fi sin bloquear: la conexion ocurre en segundo plano.
static void Web_Ini(void){
    esp_err_t r = nvs_flash_init();
    if (r == ESP_ERR_NVS_NO_FREE_PAGES || r == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        r = nvs_flash_init();
    }
    ESP_ERROR_CHECK(r);
 
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
 
    wifi_init_config_t wifi_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifi_cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL));
 
    wifi_config_t wifi_conf = { 0 };
    strlcpy((char *)wifi_conf.sta.ssid, WIFI_SSID, sizeof(wifi_conf.sta.ssid));
    strlcpy((char *)wifi_conf.sta.password, WIFI_PASS, sizeof(wifi_conf.sta.password));
 
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_conf));
    ESP_ERROR_CHECK(esp_wifi_start());
}
 
#endif  // ACTIVAR_CSV
 
// Entry point: mide duracion y energia de cada transmision.
void app_main(void)
{
    ESP_LOGI(TAG, "Supervisor simple (SIMULAR_TIME=%d, SIMULAR_ADC=%d)", SIMULAR_TIME, SIMULAR_ADC);
 
    #if !SIMULAR_TIME
        InitGPIO();
    #endif
    #if !SIMULAR_ADC
        ADC1_Ch0_Ini();
    #endif
 
    bool midiendo = false;
    bool transmit = false;
    bool transmit_prev = readTimeGPIO();     // si arranca en alto, ese pulso parcial se ignora
    int64_t inicio_us = 0;
    int64_t ahora_us = 0;
    int64_t duracion_us = 0;
    int64_t ultima_muestra_us = 0;
    float corriente_ma = 0.0f;
    float corriente_anterior_ma = 0.0f;
    double carga_nc = 0.0;                  // mA * us = nC
    double energia_j = 0.0;
    uint32_t num = 0;
 
    #if ACTIVAR_CSV
        CSV_Ini();
        Web_Ini();
    #else
        // CSV_TIME: cuanto dura en alto el pulso de transmit
        // CSV_ENERGIA: energia gastada en esa misma transmision
        printf("CSV_TIME,n,duracion_us\n");
        printf("CSV_ENERGIA,n,energia_j\n");
    #endif
 
    while (true) {
        ahora_us = esp_timer_get_time();
        transmit = readTimeGPIO();              // el pin se lee una sola vez por iteracion
        corriente_ma = readADC(transmit);       // la corriente se lee en cada iteracion
 
        if (!midiendo && transmit && !transmit_prev) {
            // Flanco de subida: empieza la medida.
            midiendo = true;
            inicio_us = ahora_us;
            ultima_muestra_us = ahora_us;
            carga_nc = 0.0;
        } else if (midiendo) {
            // Integra la corriente por tiempo (no por numero de muestras).
            carga_nc += (double)corriente_anterior_ma
                      * (double)(ahora_us - ultima_muestra_us);
            ultima_muestra_us = ahora_us;
 
            if (!transmit) {
                // Flanco de bajada: termina la medida.
                midiendo = false;
 
                duracion_us = ahora_us - inicio_us;
 
                // ---- Como se calcula la energia ----
                //   Energia = potencia * tiempo
                //   Potencia = voltaje * corriente
                //   Energia = voltaje * corriente * tiempo
                //   E = V * I * t
                //
                // Aqui se usa E = V * I * t porque:
                //   - V es la alimentacion del dispositivo medido (VOLT_ESP_MV, constante).
                //   - I la mide el ADC (via el sensor de corriente) y cambia durante el pulso,
                //     por eso se acumula la carga: carga = suma(I * dt)  ->  E = V * carga.
                //
                // Unidades: carga_nc esta en nC (mA * us), por eso el 1e-9 lo pasa a C
                // y el 1e-3 pasa mV a V.  Ej: 0.18 A * 3.3 V * 0.25 s = 0.1485 J
                energia_j = (double)VOLT_ESP_MV * 1e-3 * carga_nc * 1e-9;
 
                // uint32_t es "unsigned long" en ESP-IDF -> %lu; int64_t -> %lld
                #if ACTIVAR_CSV
                    CSV_Guardar(num, duracion_us, energia_j);
                #else
                    printf("CSV_TIME,%lu,%lld\n", (unsigned long)num, (long long)duracion_us);
                    printf("CSV_ENERGIA,%lu,%.6f\n", (unsigned long)num, energia_j);
                    fflush(stdout);
                #endif
                num++;
            }
        }
 
        corriente_anterior_ma = corriente_ma;
        transmit_prev = transmit;
 
        vTaskDelay(pdMS_TO_TICKS(PERIODO_MS));
    }
}
 