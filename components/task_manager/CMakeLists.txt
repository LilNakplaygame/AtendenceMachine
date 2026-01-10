idf_component_register(SRCS "task_manager.c"
                    INCLUDE_DIRS "include"
                    REQUIRES TFT wifi_station SDcard PNG_converter http_cli audio W25Q esp_driver_dac Prompt bsp_data_spi_bus)
