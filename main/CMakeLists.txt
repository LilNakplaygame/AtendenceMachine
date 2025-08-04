idf_component_register(SRCS "main.c" "inc/as608.h" "inc/uart.h" "src/as608.c" "src/uart.c"
                    INCLUDE_DIRS "."
                    REQUIRES driver esp_timer
                    PRIV_REQUIRES utils)
