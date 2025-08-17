idf_component_register(
                    SRCS "main.c"
                    INCLUDE_DIRS "."
                    REQUIRES uart as608 gpio wifi_station http_client json
)
