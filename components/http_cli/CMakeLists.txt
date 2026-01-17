idf_component_register(SRCS "http_cli.c"
                    INCLUDE_DIRS "include"
                    REQUIRES esp_http_client nvs_flash log mbedtls json SDcard)
