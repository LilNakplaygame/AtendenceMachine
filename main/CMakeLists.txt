idf_component_register(
                    SRCS "main.c"
                    INCLUDE_DIRS "."
                    REQUIRES uart as608 gpio mywifi http_client json http_server app_logic mdns_helper mdns littlefs_logger
)
