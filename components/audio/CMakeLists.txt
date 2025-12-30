idf_component_register(SRCS "audio.c"
                    INCLUDE_DIRS "include"
                    REQUIRES driver SDcard esp_driver_dac W25Q)
