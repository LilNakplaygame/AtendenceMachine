idf_component_register(
                        SRCS "nvs_storage.c"
                        INCLUDE_DIRS "include"
                        REQUIRES esp_log nvs_flash
)