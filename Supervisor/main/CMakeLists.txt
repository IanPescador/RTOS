idf_component_register(SRCS "main.c"
                       INCLUDE_DIRS "."
                       REQUIRES driver esp_adc esp_timer
                                spiffs esp_wifi esp_http_server
                                nvs_flash esp_netif esp_event
                                esp_driver_gpio)