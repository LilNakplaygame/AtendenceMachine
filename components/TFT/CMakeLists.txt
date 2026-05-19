idf_component_register(SRCS "fonts.c" "TFT.c" "TFT_spi.c" "TFT_gpio.c"
                    INCLUDE_DIRS "include"
                    REQUIRES "driver" SDcard W25Q bsp_data_spi_bus task_manager app)
