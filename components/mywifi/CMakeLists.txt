idf_component_register(
    SRCS "mywifi.c"
    INCLUDE_DIRS "include"
    REQUIRES nvs_flash esp_wifi esp_event json mdns_helper esp_http_client freertos
)
