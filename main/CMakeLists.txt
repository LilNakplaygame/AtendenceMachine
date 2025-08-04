idf_component_register(SRCS "main.c" "src/as608.c" "src/uart.c"
                    INCLUDE_DIRS "include"
                    REQUIRES driver esp_timer
                    PRIV_REQUIRES utils)
