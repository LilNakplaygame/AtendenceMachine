idf_component_register(
    SRCS "time_sync.c" "data_sync.c" "sync_service.c" "ds3231_driver.c"
    INCLUDE_DIRS "include"                                  
    REQUIRES esp_timer esp_wifi nvs_flash esp_system driver http_client littlefs_loggers wifi_manager SDcard app 
)