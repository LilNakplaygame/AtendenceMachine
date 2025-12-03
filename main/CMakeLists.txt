idf_component_register(SRCS "main.c"
                    INCLUDE_DIRS "." 
                    REQUIRES TFT wifi_station SDcard PNG_converter http_cli audio W25Q esp_driver_dac)