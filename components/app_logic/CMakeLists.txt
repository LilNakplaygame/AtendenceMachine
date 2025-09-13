idf_component_register(
    SRCS "app_logic.c"
    INCLUDE_DIRS "include"
    REQUIRES as608 uart http_client mywifi time_sync gpio http_server littlefs_logger mdns_helper nvs_flash
)
