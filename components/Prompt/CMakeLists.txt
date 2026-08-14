idf_component_register(SRCS "Prompt.c"
                       INCLUDE_DIRS "." "include"
                       REQUIRES json esp_http_client fatfs http_client)