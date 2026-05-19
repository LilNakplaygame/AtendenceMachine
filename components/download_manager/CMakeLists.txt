idf_component_register(SRCS "download_manager.c"
                    INCLUDE_DIRS "include"
                    REQUIRES esp_http_client http_client SDcard)
