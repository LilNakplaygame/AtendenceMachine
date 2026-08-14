idf_component_register(SRCS "fonts.c" "TFT.cpp" "TFT_spi.c" "TFT_gpio.c"
                    INCLUDE_DIRS "include"
                    REQUIRES "driver" SDcard W25Q bsp_data_spi_bus app spiffs_mgr AnimatedGIF)
                    
spiffs_create_partition_image(storage spiffs_image FLASH_IN_PROJECT)