idf_component_register(SRCS "pn532_packet.c" "pn532_cmd.c" "pn532_i2c.c" "pn532_freertos.c"
                       INCLUDE_DIRS "include"
                       REQUIRES "driver"
                       PRIV_REQUIRES utils
                      )
