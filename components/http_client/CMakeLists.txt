idf_component_register(
    SRCS "http_client_.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_client nvs_flash log mbedtls json download_manager
)   